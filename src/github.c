/* monodesk — optional GitHub data for modules 02/03: the contribution calendar and open PR / issue counts.
 * One GraphQL request through the already authenticated `gh` CLI (no token is read or stored here), only while the
 * desktop is visible, every commits.github_refresh_minutes. Last good answer: ~/.cache/monodesk/github.json (0600). */
#include "data.h"
#include <json-glib/json-glib.h>
#include <string.h>

typedef struct { GitActivity g; GhRepo r[MAXPROJ]; int nr; char err[24]; } Result;
static gint64 due;

/* owner/name of a github.com remote; only characters GitHub allows, so it is safe inside the query */
gboolean github_slug(const Project *p, char *out, size_t n) {
  char *u = repo_github_url(p);
  const char *s = u ? strstr(u, "github.com/") : NULL;
  gboolean ok = FALSE;
  if (s) {
    s += 11;
    const char *sl = strchr(s, '/');
    ok = sl && sl > s && sl[1] && !strchr(sl + 1, '/') && strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/") == strlen(s) && strlen(s) < n;
    if (ok) g_strlcpy(out, s, n);
  }
  g_free(u);
  return ok;
}
const GhRepo *github_repo(const Project *p) {
  char s[128];
  if (!cfg.github_on || !github_slug(p, s, sizeof s)) return NULL;
  for (int i = 0; i < M.nghr; i++) if (!g_ascii_strcasecmp(M.ghr[i].slug, s)) return &M.ghr[i];
  return NULL;
}

static JsonObject *obj(JsonObject *o, const char *k) {
  JsonNode *n = o ? json_object_get_member(o, k) : NULL;
  return n && JSON_NODE_HOLDS_OBJECT(n) ? json_node_get_object(n) : NULL;
}
static JsonArray *arr(JsonObject *o, const char *k) {
  JsonNode *n = o ? json_object_get_member(o, k) : NULL;
  return n && JSON_NODE_HOLDS_ARRAY(n) ? json_node_get_array(n) : NULL;
}
static JsonObject *el(JsonArray *a, guint i) { JsonNode *n = json_array_get_element(a, i); return n && JSON_NODE_HOLDS_OBJECT(n) ? json_node_get_object(n) : NULL; }
#define EACH(i, a) for (guint i = 0; a && i < json_array_get_length(a); i++)

static gboolean parse(const char *txt, Result *R) {
  JsonParser *p = json_parser_new();
  gboolean ok = FALSE;
  if (json_parser_load_from_data(p, txt, -1, NULL) && json_parser_get_root(p) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(p))) {
    JsonObject *d = obj(json_node_get_object(json_parser_get_root(p)), "data");
    JsonObject *cc = obj(obj(d, "viewer"), "contributionsCollection"), *cal = obj(cc, "contributionCalendar");
    GitActivity *G = &R->g;
    git_grid_init(G);
    JsonArray *weeks = arr(cal, "weeks");
    EACH(w, weeks) {
      JsonArray *days = arr(el(weeks, w), "contributionDays");
      EACH(i, days) {
        JsonObject *o = el(days, i);
        int di = o ? git_day_index(G, json_object_get_string_member_with_default(o, "date", "")) : -1;
        if (di >= 0 && di <= G->today_idx) G->count[di] = json_object_get_int_member_with_default(o, "contributionCount", 0);
      }
    }
    JsonArray *reps = arr(cc, "commitContributionsByRepository");
    EACH(i, reps) {
      JsonObject *o = el(reps, i), *rp = obj(o, "repository"), *c = obj(o, "contributions");
      if (!rp || !c || G->nrepo >= MAXREPO) continue;
      int ri = G->nrepo++;
      g_strlcpy(G->repo[ri], json_object_get_string_member_with_default(rp, "name", "?"), sizeof G->repo[0]);
      g_strlcpy(G->repo_path[ri], json_object_get_string_member_with_default(rp, "url", ""), sizeof G->repo_path[0]);
      G->repo_year[ri] = json_object_get_int_member_with_default(c, "totalCount", 0);
      JsonArray *nodes = arr(c, "nodes");
      EACH(k, nodes) {
        JsonObject *n = el(nodes, k);
        int di = n ? git_day_index(G, json_object_get_string_member_with_default(n, "occurredAt", "")) : -1;
        if (di < 0 || di > G->today_idx) continue;
        G->repos[di] |= 1u << ri;
        if (di > G->today_idx - 30) G->repo_30d[ri] += json_object_get_int_member_with_default(n, "commitCount", 0);
      }
    }
    if (cal) {
      git_metrics(G);
      G->total_year = json_object_get_int_member_with_default(cal, "totalContributions", G->total_year);   /* the number on the profile */
      G->nrepos_scanned = G->nrepo; G->ready = ok = TRUE;
    }
    for (int i = 0; d && i < MAXPROJ; i++) {
      char k[8]; g_snprintf(k, sizeof k, "r%d", i);
      JsonObject *o = obj(d, k);
      if (!o) continue;
      GhRepo *r = &R->r[R->nr++];
      g_strlcpy(r->slug, json_object_get_string_member_with_default(o, "nameWithOwner", ""), sizeof r->slug);
      JsonObject *a = obj(o, "pullRequests"), *b = obj(o, "issues");
      r->prs = a ? json_object_get_int_member_with_default(a, "totalCount", 0) : 0;
      r->issues = b ? json_object_get_int_member_with_default(b, "totalCount", 0) : 0;
    }
  }
  g_object_unref(p);
  return ok;
}
static char *cache_file(void) { return g_build_filename(g_get_user_cache_dir(), "monodesk", "github.json", NULL); }

static void fetch(GTask *t, gpointer s, gpointer query, GCancellable *c) {
  (void)s; (void)c;
  Result *R = g_new0(Result, 1);
  char *q = g_strconcat("query=", (char *)query, NULL), *out = NULL;
  char *argv[] = {"timeout", "25", "gh", "api", "graphql", "-f", q, NULL};
  char *gh = g_find_program_in_path("gh");
  if (!gh) g_strlcpy(R->err, "NO GH CLI", sizeof R->err);
  else {
    int st = 0;
    /* a repository the account cannot see makes gh exit non-zero, but the rest of the answer is still valid */
    g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL);
    if (out && parse(out, R)) {
      char *f = cache_file();
      g_file_set_contents_full(f, out, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
      g_free(f);
      R->g.scanned_at = now_s();
    } else g_strlcpy(R->err, g_spawn_check_wait_status(st, NULL) || (out && *out) ? "ERROR" : "OFFLINE", sizeof R->err);
  }
  g_free(gh); g_free(q); g_free(out);
  g_task_return_pointer(t, R, g_free);
}
static void apply(const Result *R) {
  M.gh = R->g;
  memcpy(M.ghr, R->r, sizeof M.ghr); M.nghr = R->nr;
}
static void done(GObject *s, GAsyncResult *r, gpointer u) {
  (void)s; (void)u;
  Result *R = g_task_propagate_pointer(G_TASK(r), NULL);
  M.gh.scanning = FALSE;
  if (!R) return;
  g_strlcpy(M.gh_err, R->err, sizeof M.gh_err);
  if (R->g.ready) { apply(R); md_log("github: %d contributions/yr, %d repos with commits, %d PR/issue rows", M.gh.total_year, M.gh.nrepo, M.nghr); }
  else { due = g_get_monotonic_time() / G_USEC_PER_SEC + 300; md_log("github: %s (cached data kept)", R->err); }
  g_free(R);
  board_data_changed(DATA_GIT | DATA_REPOS);
}
void github_refresh(void) {
  if (!cfg.github_on || M.gh.scanning) return;
  M.gh.scanning = TRUE;
  due = g_get_monotonic_time() / G_USEC_PER_SEC + cfg.github_refresh_min * 60;
  GString *q = g_string_new("{viewer{contributionsCollection{contributionCalendar{totalContributions weeks{contributionDays{date contributionCount}}}"
                            " commitContributionsByRepository(maxRepositories:32){repository{name url} contributions(first:100){totalCount nodes{occurredAt commitCount}}}}}");
  for (int i = 0; i < M.nproj; i++) {
    char s[128];
    if (!github_slug(&M.proj[i], s, sizeof s)) continue;
    char *sl = strchr(s, '/'); *sl = 0;
    g_string_append_printf(q, " r%d:repository(owner:\"%s\",name:\"%s\"){nameWithOwner pullRequests(states:OPEN){totalCount} issues(states:OPEN){totalCount}}", i, s, sl + 1);
  }
  g_string_append_c(q, '}');
  GTask *t = g_task_new(NULL, NULL, done, NULL);
  g_task_set_task_data(t, g_string_free(q, FALSE), g_free);
  g_task_run_in_thread(t, fetch);
  g_object_unref(t);
}
/* called from the 15 s tick that only runs while the desktop is visible */
void github_tick(gint64 now) { if (cfg.github_on && now >= due && (M.nproj || !cfg.repos_on)) github_refresh(); }
void github_init(void) {
  git_grid_init(&M.gh);
  char *f = cache_file(), *txt = NULL;
  if (g_file_get_contents(f, &txt, NULL, NULL)) {
    Result *R = g_new0(Result, 1);
    if (parse(txt, R)) apply(R);
    g_free(R);
  }
  g_free(txt); g_free(f);
}
