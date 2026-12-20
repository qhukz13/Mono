/* monodesk — MONO 2.0 data providers: local git activity, repositories, telemetry.
 *
 *   git activity  local repositories under ~/Projects (depth ≤ 2, dependency folders skipped), de-duplicated by
 *                 git common dir (clones/worktrees) and by commit hash; only commits authored by the configured
 *                 identities. Each repository is cached with a fingerprint of all ref tips, so unchanged
 *                 repositories are never traversed again. Worker thread, every git.refresh_minutes while visible.
 *   repositories  `git --no-optional-locks status --porcelain=v2 --branch` + `git log -1` per row, worker thread,
 *                 every repos.refresh_seconds while visible. Never fetches.
 *   telemetry     /proc/stat, /proc/meminfo, /proc/net/dev, hwmon/thermal, cpufreq, power_supply — no processes
 *                 spawned. Per-process details only while the details popover is open. */
#include "data.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <unistd.h>
#include <dirent.h>

#define FOR_LINES(x, text) \
  for (char **x##_all = g_strsplit((text) ? (text) : "", "\n", -1), **x = x##_all; x##_all; g_strfreev(x##_all), x##_all = NULL) \
    for (; *x; x++)

Model M;
gint64 now_s(void) { return g_get_real_time() / G_USEC_PER_SEC; }

static char *run(const char *dir, char **argv) {
  char *out = NULL; int st = 0;
  if (!g_spawn_sync(dir, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL)) return NULL;
  if (!g_spawn_check_wait_status(st, NULL)) { g_free(out); return NULL; }
  return out;
}
static char *slurp(const char *path) { char *t = NULL; return g_file_get_contents(path, &t, NULL, NULL) ? t : NULL; }
static long slurp_long(const char *path, long def) { char *t = slurp(path); long v = t ? atol(t) : def; g_free(t); return v; }

void fmt_ago(gint64 t, char *b, size_t n) {
  gint64 d = now_s() - t;
  if (t <= 0) g_strlcpy(b, "—", n);
  else if (d < 60) g_strlcpy(b, "now", n);
  else if (d < 3600) g_snprintf(b, n, "%dm", (int)(d / 60));
  else if (d < 86400) g_snprintf(b, n, "%dh", (int)(d / 3600));
  else if (d < 86400 * 60) g_snprintf(b, n, "%dd", (int)(d / 86400));
  else g_snprintf(b, n, "%dmo", (int)(d / (86400 * 30)));
}
void fmt_dur(gint64 s, char *b, size_t n) {
  if (s < 0) s = 0;
  if (s < 3600) g_snprintf(b, n, "%dm", (int)(s / 60));
  else if (s < 86400) g_snprintf(b, n, "%dh%02dm", (int)(s / 3600), (int)(s % 3600 / 60));
  else g_snprintf(b, n, "%dd%02dh", (int)(s / 86400), (int)(s % 86400 / 3600));
}
void fmt_left(gint64 s, char *b, size_t n) {
  if (s <= 0) { g_strlcpy(b, "now", n); return; }
  gint64 m = (s + 59) / 60, h = m / 60, d = h / 24;
  if (d >= 1) g_snprintf(b, n, "%dd%02dh", (int)d, (int)(h % 24));
  else if (h >= 1) g_snprintf(b, n, "%dh%02dm", (int)h, (int)(m % 60));
  else g_snprintf(b, n, "%dm", (int)m);
}
char *path_home(const char *p) {
  const char *h = g_get_home_dir();
  if (g_str_has_prefix(p, h) && (p[strlen(h)] == '/' || !p[strlen(h)])) return g_strconcat("~", p + strlen(h), NULL);
  return g_strdup(p);
}

/* ================================================================== git activity */
static GDate grid_start_for_now(int *today_idx) {
  GDateTime *now = g_date_time_new_now_local();
  GDate today; g_date_clear(&today, 1);
  g_date_set_dmy(&today, g_date_time_get_day_of_month(now), g_date_time_get_month(now), g_date_time_get_year(now));
  int wd = g_date_get_weekday(&today) - 1;            /* Mon = 0 */
  GDate gs = today;
  g_date_subtract_days(&gs, (GIT_WEEKS - 1) * 7 + wd);
  *today_idx = (GIT_WEEKS - 1) * 7 + wd;
  g_date_time_unref(now);
  return gs;
}
void day_date(int idx, char *buf, size_t n, gboolean longfmt) {
  GDate d; g_date_clear(&d, 1);
  int y, m, dd;
  if (sscanf((cfg.commits_github ? &M.gh : &M.git)->grid_start, "%d-%d-%d", &y, &m, &dd) != 3) { g_strlcpy(buf, "?", n); return; }
  g_date_set_dmy(&d, dd, m, y); g_date_add_days(&d, idx);
  g_date_strftime(buf, n, longfmt ? "%a %d %b %Y" : "%d %b", &d);
}

typedef struct { char common[512], fp[48], name[40], wt[256]; GPtrArray *commits; } RepoScan;   /* commits: "hash12 ts" */

static const char *SKIP[] = {"node_modules", "vendor", "venv", "build", "dist", "target", "third_party", "deps", "site-packages", NULL};
static void add_candidates(GPtrArray *dirs, const char *base, int depth) {
  GDir *d = g_dir_open(base, 0, NULL);
  if (!d) return;
  const char *e;
  while ((e = g_dir_read_name(d))) {
    if (e[0] == '.' || g_strv_contains(SKIP, e)) continue;
    char *p = g_build_filename(base, e, NULL);
    if (!g_file_test(p, G_FILE_TEST_IS_DIR) || g_file_test(p, G_FILE_TEST_IS_SYMLINK)) { g_free(p); continue; }
    char *g = g_build_filename(p, ".git", NULL);
    gboolean is_repo = g_file_test(g, G_FILE_TEST_EXISTS);
    g_free(g);
    if (is_repo) g_ptr_array_add(dirs, p);
    else if (depth > 0) { add_candidates(dirs, p, depth - 1); g_free(p); }
    else g_free(p);
  }
  g_dir_close(d);
}
static char *repo_name(const char *common, const char *wt) {
  const char *proj = cfg.projects_dir;
  if (g_str_has_prefix(common, proj) && common[strlen(proj)] == '/') {
    const char *rest = common + strlen(proj) + 1, *sl = strchr(rest, '/');
    return sl ? g_strndup(rest, sl - rest) : g_strdup(rest);
  }
  return g_path_get_basename(wt);
}
static char *git_cache_file(void) {
  char *dir = g_build_filename(g_get_user_cache_dir(), "monodesk", NULL);
  g_mkdir_with_parents(dir, 0700);
  char *p = g_build_filename(dir, "git-activity.tsv", NULL);
  g_free(dir);
  return p;
}

void git_grid_init(GitActivity *G) {
  GDate gs = grid_start_for_now(&G->today_idx);
  g_date_strftime(G->grid_start, sizeof G->grid_start, "%Y-%m-%d", &gs);
}
int git_day_index(const GitActivity *G, const char *iso) {
  int y, m, d, y0, m0, d0;
  if (sscanf(iso, "%d-%d-%d", &y, &m, &d) != 3 || sscanf(G->grid_start, "%d-%d-%d", &y0, &m0, &d0) != 3) return -1;
  if (!g_date_valid_dmy(d, m, y)) return -1;
  GDate a, b; g_date_clear(&a, 1); g_date_clear(&b, 1);
  g_date_set_dmy(&a, d0, m0, y0); g_date_set_dmy(&b, d, m, y);
  int i = g_date_days_between(&a, &b);
  return i >= 0 && i < GIT_DAYS ? i : -1;
}
void git_metrics(GitActivity *G) {
  /* metrics (documented in the popover):
   *   TOTAL/1Y  commits in the last 365 days · STREAK consecutive days with ≥1 commit ending today (or yesterday)
   *   LONGEST   longest such run in the grid · ACTIVE days with ≥1 commit in the grid · 7D commits in the last 7 days */
  for (int d = 0; d <= G->today_idx; d++) {
    if (d > G->today_idx - 365) G->total_year += G->count[d];
    if (d > G->today_idx - 7) G->week_total += G->count[d];
    if (G->count[d]) G->active_days++;
    if (G->count[d] > G->max) G->max = G->count[d];
  }
  int s = 0, d = G->today_idx;
  if (!G->count[d]) d--;
  for (; d >= 0 && G->count[d]; d--) s++;
  G->streak = s;
  int r = 0;
  for (d = 0; d <= G->today_idx; d++) { r = G->count[d] ? r + 1 : 0; if (r > G->longest) G->longest = r; }
  /* heat thresholds: quartiles of the non-zero days */
  int v[GIT_DAYS], n = 0;
  for (d = 0; d <= G->today_idx; d++) if (G->count[d]) v[n++] = G->count[d];
  for (int i = 1; i < n; i++) for (int j = i; j > 0 && v[j - 1] > v[j]; j--) { int t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
  G->q[0] = n ? v[n / 4] : 1; G->q[1] = n ? v[n / 2] : 2; G->q[2] = n ? v[n * 3 / 4] : 3;
}

static void git_scan_thread(GTask *task, gpointer src, gpointer data, GCancellable *c) {
  (void)src; (void)data; (void)c;
  gint64 t0 = g_get_monotonic_time();
  GitActivity *G = g_new0(GitActivity, 1);
  GDate gstart = grid_start_for_now(&G->today_idx);
  g_date_strftime(G->grid_start, sizeof G->grid_start, "%Y-%m-%d", &gstart);
  /* identities: global user.email + git.identities */
  GPtrArray *ids = g_ptr_array_new_with_free_func(g_free);
  char *argv_em[] = {"git", "config", "--global", "user.email", NULL};
  char *em = run(NULL, argv_em);
  if (em && *g_strstrip(em)) g_ptr_array_add(ids, g_strdup(em));
  g_free(em);
  char **extra = g_strsplit(cfg.git_identities, ",", -1);
  for (char **x = extra; *x; x++) if (*g_strstrip(*x)) g_ptr_array_add(ids, g_strdup(*x));
  g_strfreev(extra);

  GPtrArray *dirs = g_ptr_array_new_with_free_func(g_free);
  add_candidates(dirs, cfg.projects_dir, 2);

  GHashTable *cache = g_hash_table_new(g_str_hash, g_str_equal);
  char *cf = git_cache_file(), *ct = slurp(cf);
  if (ct) {
    RepoScan *cur = NULL;
    FOR_LINES(l, ct) {
      if ((*l)[0] == 'R') {
        char **f = g_strsplit(*l, "\t", 5);
        if (g_strv_length(f) >= 4) {
          cur = g_new0(RepoScan, 1);
          g_strlcpy(cur->common, f[1], sizeof cur->common); g_strlcpy(cur->fp, f[2], sizeof cur->fp);
          g_strlcpy(cur->name, f[3], sizeof cur->name);
          cur->commits = g_ptr_array_new_with_free_func(g_free);
          g_hash_table_insert(cache, cur->common, cur);
        }
        g_strfreev(f);
      } else if ((*l)[0] == 'C' && cur) g_ptr_array_add(cur->commits, g_strdup(*l + 2));
    }
    g_free(ct);
  }

  GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  GPtrArray *scans = g_ptr_array_new();
  gint64 since = now_s() - (gint64)(GIT_DAYS + 2) * 86400;
  char since_s[32]; g_snprintf(since_s, sizeof since_s, "--since=@%" G_GINT64_FORMAT, since);
  for (guint i = 0; i < dirs->len; i++) {
    char *argv_c[] = {"git", "-C", dirs->pdata[i], "rev-parse", "--path-format=absolute", "--git-common-dir", NULL};
    char *c = run(NULL, argv_c);
    if (!c) continue;
    g_strstrip(c);
    if (g_hash_table_contains(seen, c)) { g_free(c); continue; }
    g_hash_table_add(seen, g_strdup(c));
    char gd_arg[600]; g_snprintf(gd_arg, sizeof gd_arg, "--git-dir=%s", c);
    char *argv_f[] = {"git", gd_arg, "for-each-ref", "--format=%(objectname)", NULL};
    char *refs = run(NULL, argv_f);
    char *fp = g_compute_checksum_for_string(G_CHECKSUM_SHA1, refs ? refs : "", -1);
    g_free(refs);
    RepoScan *rs = g_hash_table_lookup(cache, c);
    if (rs && !strcmp(rs->fp, fp)) { g_hash_table_remove(cache, c); }
    else {
      rs = g_new0(RepoScan, 1);
      g_strlcpy(rs->common, c, sizeof rs->common); g_strlcpy(rs->fp, fp, sizeof rs->fp);
      char *nm = repo_name(c, dirs->pdata[i]); g_strlcpy(rs->name, nm, sizeof rs->name); g_free(nm);
      rs->commits = g_ptr_array_new_with_free_func(g_free);
      char *argv_l[] = {"git", gd_arg, "log", "--all", since_s, "--format=%H %at %ae", NULL};
      char *log = run(NULL, argv_l);
      FOR_LINES(p, log) {
        char h[48], mail[256]; long long ts;
        if (sscanf(*p, "%47s %lld %255s", h, &ts, mail) != 3) continue;
        gboolean mine = FALSE;
        for (guint k = 0; k < ids->len && !mine; k++) mine = !g_ascii_strcasecmp(mail, ids->pdata[k]);
        if (mine) { h[12] = 0; g_ptr_array_add(rs->commits, g_strdup_printf("%s %lld", h, ts)); }
      }
      g_free(log);
    }
    g_strlcpy(rs->wt, dirs->pdata[i], sizeof rs->wt);
    g_ptr_array_add(scans, rs);
    g_free(fp); g_free(c);
  }

  /* merge with hash de-duplication: the same commit in a clone, fork or second checkout counts once */
  GHashTable *hashes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  GString *out = g_string_new(NULL);
  for (guint i = 0; i < scans->len; i++) {
    RepoScan *rs = scans->pdata[i];
    g_string_append_printf(out, "R\t%s\t%s\t%s\n", rs->common, rs->fp, rs->name);
    int ri = -1;
    for (int k = 0; k < G->nrepo; k++) if (!strcmp(G->repo[k], rs->name)) ri = k;
    for (guint j = 0; j < rs->commits->len; j++) {
      char *cs = rs->commits->pdata[j];
      g_string_append_printf(out, "C %s\n", cs);
      char h[16]; long long ts;
      if (sscanf(cs, "%15s %lld", h, &ts) != 2) continue;
      if (g_hash_table_contains(hashes, h)) continue;
      g_hash_table_add(hashes, g_strdup(h));
      GDateTime *dt = g_date_time_new_from_unix_local(ts);
      GDate d; g_date_clear(&d, 1);
      g_date_set_dmy(&d, g_date_time_get_day_of_month(dt), g_date_time_get_month(dt), g_date_time_get_year(dt));
      g_date_time_unref(dt);
      int di = g_date_days_between(&gstart, &d);
      if (di < 0 || di > G->today_idx) continue;
      if (ri < 0 && G->nrepo < MAXREPO) {
        ri = G->nrepo++;
        g_strlcpy(G->repo[ri], rs->name, sizeof G->repo[ri]);
        g_strlcpy(G->repo_path[ri], rs->wt, sizeof G->repo_path[ri]);
      }
      if (ri < 0) continue;
      G->count[di]++;
      G->repos[di] |= 1u << ri;
      if (di > G->today_idx - 365) G->repo_year[ri]++;
      if (di > G->today_idx - 30) G->repo_30d[ri]++;
      if (ts > G->repo_last[ri]) G->repo_last[ri] = ts;
    }
  }
  g_file_set_contents_full(cf, out->str, out->len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_string_free(out, TRUE); g_free(cf);

  git_metrics(G);
  G->nrepos_scanned = scans->len;
  G->scanned_at = now_s();
  G->scan_ms = (g_get_monotonic_time() - t0) / 1000.0;
  G->ready = TRUE;

  for (guint i = 0; i < scans->len; i++) { RepoScan *rs = scans->pdata[i]; g_ptr_array_free(rs->commits, TRUE); g_free(rs); }
  GHashTableIter it; gpointer k, val;
  g_hash_table_iter_init(&it, cache);
  while (g_hash_table_iter_next(&it, &k, &val)) { RepoScan *rs = val; g_ptr_array_free(rs->commits, TRUE); g_free(rs); }
  g_hash_table_destroy(cache); g_hash_table_destroy(hashes); g_hash_table_destroy(seen);
  g_ptr_array_free(scans, TRUE); g_ptr_array_free(dirs, TRUE); g_ptr_array_free(ids, TRUE);
  g_task_return_pointer(task, G, g_free);
}

int heat_level(const GitActivity *g, int c) {
  if (c <= 0) return 0;
  if (c <= g->q[0]) return 1;
  if (c <= g->q[1]) return 2;
  if (c <= g->q[2]) return 3;
  return 4;
}

static gboolean visible, repos_busy;
static guint git_src, tel_src;
static gint64 git_due, repos_due;   /* monotonic s */

static void repos_fill(void);
static void git_done(GObject *src, GAsyncResult *res, gpointer u) {
  (void)src; (void)u;
  GitActivity *G = g_task_propagate_pointer(G_TASK(res), NULL);
  M.git.scanning = FALSE;
  if (!G) return;
  M.git = *G;
  g_free(G);
  md_log("git: %d repos, %d commits/yr, streak %d, %.0f ms", M.git.nrepos_scanned, M.git.total_year, M.git.streak, M.git.scan_ms);
  board_data_changed(DATA_GIT);
  repos_fill();   /* auto-filled rows come from recent activity */
}
void git_refresh(void) {
  if (M.git.scanning) return;
  M.git.scanning = TRUE;
  git_due = g_get_monotonic_time() / G_USEC_PER_SEC + cfg.git_refresh_min * 60;
  GTask *t = g_task_new(NULL, NULL, git_done, NULL);
  g_task_run_in_thread(t, git_scan_thread);
  g_object_unref(t);
}

/* ================================================================== repositories */
static void project_status(Project *p) {
  char *argv_s[] = {"git", "-C", p->path, "--no-optional-locks", "status", "--porcelain=v2", "--branch", NULL};
  char *o = run(NULL, argv_s);
  p->ok = o != NULL;
  p->modified = p->untracked = p->staged = p->ahead = p->behind = 0; p->has_upstream = p->detached = FALSE;
  FOR_LINES(x, o) {
    char *s = *x;
    if (g_str_has_prefix(s, "# branch.head ")) { g_strlcpy(p->branch, s + 14, sizeof p->branch); p->detached = !strcmp(s + 14, "(detached)"); }
    else if (g_str_has_prefix(s, "# branch.upstream ")) p->has_upstream = TRUE;
    else if (g_str_has_prefix(s, "# branch.ab ")) sscanf(s + 12, "+%d -%d", &p->ahead, &p->behind);
    else if ((s[0] == '1' || s[0] == '2' || s[0] == 'u') && s[1] == ' ') {
      if (s[2] != '.') p->staged++;
      if (s[3] != '.') p->modified++;
    } else if (s[0] == '?') p->untracked++;
  }
  g_free(o);
  char *argv_l[] = {"git", "-C", p->path, "log", "-1", "--format=%ct%x09%s", NULL};
  o = run(NULL, argv_l);
  if (o) {
    char *tab = strchr(o, '\t');
    p->last_commit = atoll(o);
    if (tab) { g_strstrip(tab + 1); g_strlcpy(p->last_subject, tab + 1, sizeof p->last_subject); }
    g_free(o);
  }
  char *argv_r[] = {"git", "-C", p->path, "config", "--get", "remote.origin.url", NULL};
  o = run(NULL, argv_r);
  g_strlcpy(p->remote_url, o ? g_strstrip(o) : "", sizeof p->remote_url);
  g_free(o);
}

/* rows: pinned (config order) first, then the most recently active discovered repositories */
static int build_rows(Project *rows) {
  int n = 0;
  char **items = g_strsplit(cfg.repos_pinned, ";", -1);
  for (char **it = items; *it && n < MAXPROJ && n < cfg.repos_rows; it++) {
    char *e = strchr(*it, '=');
    if (!e) continue;
    *e = 0;
    Project *p = &rows[n];
    memset(p, 0, sizeof *p);
    g_strlcpy(p->name, g_strstrip(*it), sizeof p->name);
    char *pp = md_expand(g_strstrip(e + 1)); g_strlcpy(p->path, pp, sizeof p->path); g_free(pp);
    p->pinned = TRUE;
    if (g_file_test(p->path, G_FILE_TEST_IS_DIR)) n++;
  }
  g_strfreev(items);
  GitActivity *G = &M.git;
  int order[MAXREPO], no = 0;
  for (int i = 0; i < G->nrepo; i++) order[no++] = i;
  for (int i = 1; i < no; i++) for (int j = i; j > 0 && G->repo_last[order[j - 1]] < G->repo_last[order[j]]; j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
  for (int k = 0; k < no && n < cfg.repos_rows && n < MAXPROJ; k++) {
    int i = order[k];
    gboolean dup = FALSE;
    for (int j = 0; j < n && !dup; j++) dup = !g_ascii_strcasecmp(rows[j].name, G->repo[i]) || g_str_has_prefix(G->repo_path[i], rows[j].path);
    if (dup || now_s() - G->repo_last[i] > 30 * 86400) continue;
    Project *p = &rows[n++];
    memset(p, 0, sizeof *p);
    g_strlcpy(p->name, G->repo[i], sizeof p->name);
    g_strlcpy(p->path, G->repo_path[i], sizeof p->path);
  }
  return n;
}
typedef struct { Project rows[MAXPROJ]; int n; } RepoJob;
static void repos_thread(GTask *task, gpointer s, gpointer data, GCancellable *c) {
  (void)s; (void)c;
  RepoJob *j = data;
  for (int i = 0; i < j->n; i++) project_status(&j->rows[i]);
  g_task_return_boolean(task, TRUE);
}
static void repos_done(GObject *src, GAsyncResult *res, gpointer u) {
  (void)src;
  RepoJob *j = u;
  repos_busy = FALSE;
  if (g_task_propagate_boolean(G_TASK(res), NULL)) {
    memcpy(M.proj, j->rows, sizeof M.proj); M.nproj = j->n;
    board_data_changed(DATA_REPOS);
    static char known[MAXPROJ * 128];   /* row set changed: ask for PR/issue counts of the new rows once */
    char now[MAXPROJ * 128] = "", sl[128];
    for (int i = 0; i < M.nproj; i++) if (github_slug(&M.proj[i], sl, sizeof sl)) { g_strlcat(now, sl, sizeof now); g_strlcat(now, " ", sizeof now); }
    if (visible && strcmp(now, known)) { g_strlcpy(known, now, sizeof known); github_refresh(); }
  }
  g_free(j);
}
void repos_refresh(void) {
  if (repos_busy) return;
  repos_busy = TRUE;
  repos_due = g_get_monotonic_time() / G_USEC_PER_SEC + cfg.repos_refresh_s;
  RepoJob *j = g_new0(RepoJob, 1);
  j->n = build_rows(j->rows);
  GTask *t = g_task_new(NULL, NULL, repos_done, j);
  g_task_set_task_data(t, j, NULL);
  g_task_run_in_thread(t, repos_thread);
  g_object_unref(t);
}
/* row set changed (pin, activity): rebuild names immediately, then refresh status */
static void repos_fill(void) {
  Project rows[MAXPROJ]; int n = build_rows(rows);
  gboolean same = n == M.nproj;
  for (int i = 0; same && i < n; i++) same = !strcmp(rows[i].path, M.proj[i].path);
  if (!same) repos_refresh();
}

void repo_pin(const char *name, const char *path, gboolean pin) {
  GString *s = g_string_new(NULL);
  char **items = g_strsplit(cfg.repos_pinned, ";", -1);
  char *hp = path_home(path);
  for (char **it = items; *it; it++) {
    char *t = g_strstrip(*it);
    if (!*t) continue;
    char *e = strchr(t, '=');
    if (e && !strcmp(g_strstrip(e + 1), hp)) continue;   /* remove existing entry for this path */
    if (e && !g_ascii_strncasecmp(t, name, e - t) && (size_t)(e - t) == strlen(name)) continue;
    g_string_append_printf(s, "%s%s", s->len ? "; " : "", t);
  }
  if (pin) g_string_append_printf(s, "%s%s=%s", s->len ? "; " : "", name, hp);
  g_strfreev(items);
  g_free(hp);
  md_config_set("repos", "pinned", s->str, TRUE);
  g_strlcpy(cfg.repos_pinned, s->str, sizeof cfg.repos_pinned);
  g_string_free(s, TRUE);
  repos_refresh();
}
char *repo_github_url(const Project *p) {
  const char *u = p->remote_url;
  if (!strstr(u, "github.com")) return NULL;
  char *r;
  if (g_str_has_prefix(u, "git@github.com:")) r = g_strconcat("https://github.com/", u + 15, NULL);
  else if (g_str_has_prefix(u, "ssh://git@github.com/")) r = g_strconcat("https://github.com/", u + 21, NULL);
  else if (g_str_has_prefix(u, "https://")) {
    const char *at = strchr(u + 8, '@'), *gh = strstr(u, "github.com");
    r = (at && at < gh) ? g_strconcat("https://", at + 1, NULL) : g_strdup(u);   /* never show embedded credentials */
  } else return NULL;
  if (g_str_has_suffix(r, ".git")) r[strlen(r) - 4] = 0;
  return r;
}

/* ================================================================== telemetry */
static char temp_path[256], bat_dir[128];
static void find_sensors(void) {
  for (int i = 0; i < 16 && !temp_path[0]; i++) {          /* coretemp package sensor first */
    char p[128]; g_snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", i);
    char *n = slurp(p);
    if (n && g_str_has_prefix(n, "coretemp")) g_snprintf(temp_path, sizeof temp_path, "/sys/class/hwmon/hwmon%d/temp1_input", i);
    g_free(n);
  }
  for (int i = 0; i < 16 && !temp_path[0]; i++) {
    char p[128]; g_snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
    char *n = slurp(p);
    if (n && (g_str_has_prefix(n, "x86_pkg_temp") || g_str_has_prefix(n, "acpitz"))) g_snprintf(temp_path, sizeof temp_path, "/sys/class/thermal/thermal_zone%d/temp", i);
    g_free(n);
  }
  if (!temp_path[0]) g_strlcpy(temp_path, "-", sizeof temp_path);
  GDir *d = g_dir_open("/sys/class/power_supply", 0, NULL);
  const char *e;
  while (d && (e = g_dir_read_name(d)) && !bat_dir[0]) {
    char p[160]; g_snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e);
    char *t = slurp(p);
    g_snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e);
    char *sc = slurp(p);   /* scope "Device" = battery of a wireless mouse/headset, not the laptop's */
    if (t && g_str_has_prefix(t, "Battery") && !(sc && g_str_has_prefix(sc, "Device"))) g_snprintf(bat_dir, sizeof bat_dir, "/sys/class/power_supply/%s", e);
    g_free(t); g_free(sc);
  }
  if (d) g_dir_close(d);
}
static void push(double *h, double v) { memmove(h, h + 1, (HIST - 1) * sizeof *h); h[HIST - 1] = v; }

void telemetry_sample(void) {
  Telemetry *t = &M.tel;
  static unsigned long long pt[17], pi[17]; static gboolean first = TRUE;
  if (!temp_path[0]) find_sensors();
  char *s = slurp("/proc/stat");
  int core = 0;
  FOR_LINES(x, s) {
    if (strncmp(*x, "cpu", 3)) continue;
    unsigned long long u, n, sy, id, io, irq, sirq, st;
    char name[16];
    if (sscanf(*x, "%15s %llu %llu %llu %llu %llu %llu %llu %llu", name, &u, &n, &sy, &id, &io, &irq, &sirq, &st) < 9) continue;
    int idx = name[3] ? atoi(name + 3) + 1 : 0;
    if (idx > 16) continue;
    unsigned long long tot = u + n + sy + id + io + irq + sirq + st, idle = id + io;
    double pct = (!first && tot > pt[idx]) ? 100.0 * (1.0 - (double)(idle - pi[idx]) / (tot - pt[idx])) : 0;
    pt[idx] = tot; pi[idx] = idle;
    if (idx == 0) t->cpu = CLAMP(pct, 0, 100); else { t->core[idx - 1] = CLAMP(pct, 0, 100); core = MAX(core, idx); }
  }
  g_free(s);
  t->ncores = core;
  s = slurp("/proc/meminfo");
  double mt = 0, ma = 0, stt = 0, sf = 0;
  FOR_LINES(x, s) {
    long v; char k[64];
    if (sscanf(*x, "%63[^:]: %ld", k, &v) == 2) {
      if (!strcmp(k, "MemTotal")) mt = v; else if (!strcmp(k, "MemAvailable")) ma = v;
      else if (!strcmp(k, "SwapTotal")) stt = v; else if (!strcmp(k, "SwapFree")) sf = v;
    }
  }
  g_free(s);
  t->mem_total = mt / 1048576.0; t->mem_avail = ma / 1048576.0;
  t->swap_total = stt / 1048576.0; t->swap_used = (stt - sf) / 1048576.0;
  t->mem = mt > 0 ? 100.0 * (mt - ma) / mt : 0;
  long tv = temp_path[0] != '-' ? slurp_long(temp_path, -1) : -1;
  t->temp_ok = tv > 0; t->temp = tv > 0 ? tv / 1000.0 : 0;
  double f = 0; int nf = 0;
  for (int i = 0; i < 16; i++) {
    char p[96]; g_snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
    long v = slurp_long(p, -1); if (v <= 0) break; f += v; nf++;
  }
  t->freq = nf ? f / nf / 1e6 : 0;
  static unsigned long long prx, ptx; static gint64 pts;
  s = slurp("/proc/net/dev");
  unsigned long long rx = 0, tx = 0;
  FOR_LINES(x, s) {
    char *c = strchr(*x, ':');
    if (!c || strstr(*x, "lo:")) continue;
    unsigned long long a, b, d1, d2, d3, d4, d5, d6, e;
    if (sscanf(c + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &a, &d1, &d2, &d3, &d4, &d5, &d6, &b, &e) >= 9) { rx += a; tx += e; }
  }
  g_free(s);
  gint64 nt = g_get_monotonic_time();
  if (pts && rx >= prx && tx >= ptx) { double dt = (nt - pts) / 1e6; t->rx = (rx - prx) / 1024.0 / dt; t->tx = (tx - ptx) / 1024.0 / dt; }
  prx = rx; ptx = tx; pts = nt;
  if (bat_dir[0]) {
    char p[192];
    g_snprintf(p, sizeof p, "%s/capacity", bat_dir); t->bat = slurp_long(p, -1); t->bat_ok = t->bat >= 0;
    g_snprintf(p, sizeof p, "%s/status", bat_dir); char *st = slurp(p);
    g_strlcpy(t->bat_state, st ? g_strstrip(st) : "", sizeof t->bat_state); g_free(st);
    g_snprintf(p, sizeof p, "%s/power_now", bat_dir); long pw = slurp_long(p, -1);
    if (pw < 0) {
      char q[192]; g_snprintf(p, sizeof p, "%s/current_now", bat_dir); g_snprintf(q, sizeof q, "%s/voltage_now", bat_dir);
      long cu = slurp_long(p, -1), vo = slurp_long(q, -1);
      pw = (cu >= 0 && vo >= 0) ? (long)((double)cu * vo / 1e6) : 0;
    }
    t->bat_w = pw / 1e6;
  }
  if (!first) { push(t->cpu_h, t->cpu); if (t->nh < HIST) t->nh++; }
  first = FALSE;
}

/* Top processes by CPU over the last interval and by resident memory — only while the details view is open. */
void top_processes(double interval) {
  static GHashTable *prev; static gint64 prev_t;
  if (!prev) prev = g_hash_table_new(g_direct_hash, g_direct_equal);
  gint64 now = g_get_monotonic_time();
  /* measured interval since the previous sample; 0 = baseline only (or a stale baseline older than 10 s) */
  interval = prev_t && now - prev_t < 10 * G_USEC_PER_SEC ? (now - prev_t) / 1e6 : 0;
  (void)0;
  long hz = sysconf(_SC_CLK_TCK), page = sysconf(_SC_PAGESIZE);
  Telemetry *t = &M.tel;
  struct { char n[24]; double c, m; } bc[5], bm[5]; memset(bc, 0, sizeof bc); memset(bm, 0, sizeof bm);
  GHashTable *cur = g_hash_table_new(g_direct_hash, g_direct_equal);
  DIR *d = opendir("/proc"); struct dirent *e;
  while (d && (e = readdir(d))) {
    int pid = atoi(e->d_name); if (pid <= 0) continue;
    char p[64]; g_snprintf(p, sizeof p, "/proc/%d/stat", pid);
    char *s = slurp(p); if (!s) continue;
    char *rp = strrchr(s, ')'), *lp = strchr(s, '(');
    if (!rp || !lp) { g_free(s); continue; }
    char name[24]; g_strlcpy(name, lp + 1, MIN((size_t)(rp - lp), sizeof name));
    unsigned long ut, stt; long rss;
    if (sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu %*d %*d %*d %*d %*d %*d %*u %*u %ld", &ut, &stt, &rss) != 3) { g_free(s); continue; }
    g_free(s);
    unsigned long tk = ut + stt;
    g_hash_table_insert(cur, GINT_TO_POINTER(pid), GSIZE_TO_POINTER(tk));
    gpointer pv;
    double cpu = interval > 0 && g_hash_table_lookup_extended(prev, GINT_TO_POINTER(pid), NULL, &pv) ? 100.0 * (tk - GPOINTER_TO_SIZE(pv)) / hz / interval : 0;
    double mem = rss * (double)page / 1048576.0;
    for (int i = 0; i < 5; i++) if (!bc[i].n[0] || cpu > bc[i].c) {
      memmove(&bc[i + 1], &bc[i], (4 - i) * sizeof bc[0]);
      g_strlcpy(bc[i].n, name, sizeof bc[i].n); bc[i].c = cpu; bc[i].m = mem; break;
    }
    for (int i = 0; i < 5; i++) if (!bm[i].n[0] || mem > bm[i].m) {
      memmove(&bm[i + 1], &bm[i], (4 - i) * sizeof bm[0]);
      g_strlcpy(bm[i].n, name, sizeof bm[i].n); bm[i].c = cpu; bm[i].m = mem; break;
    }
  }
  if (d) closedir(d);
  g_hash_table_destroy(prev); prev = cur; prev_t = now;
  t->top_ok = interval > 0;
  t->ntop = t->ntopm = 0;
  for (int i = 0; i < 3 && bc[i].n[0]; i++) { g_strlcpy(t->top[i].name, bc[i].n, 24); t->top[i].cpu = bc[i].c; t->top[i].mem = bc[i].m; t->ntop++; }
  for (int i = 0; i < 3 && bm[i].n[0]; i++) { g_strlcpy(t->topm[i].name, bm[i].n, 24); t->topm[i].cpu = bm[i].c; t->topm[i].mem = bm[i].m; t->ntopm++; }
}

/* ================================================================== scheduling (only while the board is visible) */
static gboolean tel_tick(gpointer u) { (void)u; telemetry_sample(); board_data_changed(DATA_TELEM); return G_SOURCE_CONTINUE; }
static gboolean slow_tick(gpointer u) {
  (void)u;
  gint64 t = g_get_monotonic_time() / G_USEC_PER_SEC;
  if (cfg.commits_on || cfg.repos_on) { if (t >= git_due) git_refresh(); }
  if (cfg.repos_on && t >= repos_due) repos_refresh();
  if (cfg.commits_on || cfg.repos_on) github_tick(t);
  return G_SOURCE_CONTINUE;
}
void data_set_visible(gboolean on) {
  visible = on;
  if (tel_src) { g_source_remove(tel_src); tel_src = 0; }
  if (on && cfg.system_on) { telemetry_sample(); tel_src = g_timeout_add_seconds(MAX(1, cfg.system_refresh_s), tel_tick, NULL); }
  if (on && !git_src) { git_src = g_timeout_add_seconds(15, slow_tick, NULL); slow_tick(NULL); }
  else if (!on && git_src) { g_source_remove(git_src); git_src = 0; }
}
void data_init(void) {
  git_due = repos_due = 0;
  github_init();
  repos_fill();
}
