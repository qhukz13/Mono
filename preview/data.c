/* MONO 2.0 preview — data providers.
 *
 * Real (read-only, cheap):
 *   git activity  local repositories under ~/Projects, de-duplicated by git common dir (clones/worktrees)
 *                 and by commit hash; only commits authored by the configured identities; cached per
 *                 repository with a ref fingerprint so unchanged repositories are never traversed again.
 *   projects      `git status --porcelain=v2 --branch` + `git log -1` per pinned project (worker thread).
 *   telemetry     /proc/stat, /proc/meminfo, /proc/net/dev, /sys/class/hwmon|thermal, cpufreq, /proc/<pid>/stat.
 *   agents        Claude Code: ~/.claude/sessions/<pid>.json (pid, cwd, status busy|idle) — written by
 *                 Claude Code itself; Codex / Antigravity: process presence + cwd only ("Running").
 *   quota         the production monodesk caches in ~/.cache/monodesk, read-only.
 *   system        battery/backlight from /sys; volume, Wi-Fi, Bluetooth via pactl/nmcli/bluetoothctl (read-only,
 *                 only when the Command Center opens).
 * Simulated (deterministic, for design review only): music track and spectrum, notes text, busy agent sessions,
 * high-load telemetry history, Wi-Fi network names. See design-review/README.md. */
#include "m2.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <json-glib/json-glib.h>

#define FOR_LINES(x, text) \
  for (char **x##_all = g_strsplit((text) ? (text) : "", "\n", -1), **x = x##_all; x##_all; g_strfreev(x##_all), x##_all = NULL) \
    for (; *x; x++)

Tokens T;
Model M;

gint64 now_s(void) { return g_get_real_time() / G_USEC_PER_SEC; }

/* ------------------------------------------------------------------ tokens: same TOML subset as monodesk */
static GHashTable *kv;
static void parse_toml(const char *text) {
  char section[64] = "";
  char **lines = g_strsplit(text, "\n", -1);
  for (char **l = lines; *l; l++) {
    char *s = g_strstrip(*l);
    if (!*s || *s == '#') continue;
    if (*s == '[') { char *e = strchr(s, ']'); if (e) { *e = 0; g_strlcpy(section, s + 1, sizeof section); } continue; }
    char *eq = strchr(s, '=');
    if (!eq) continue;
    *eq = 0;
    char *key = g_strstrip(s), *val = g_strstrip(eq + 1);
    if (*val == '"') { char *e = strchr(val + 1, '"'); if (e) *e = 0; val++; }
    else { char *c = strchr(val, '#'); if (c) { *c = 0; g_strstrip(val); } }
    g_hash_table_insert(kv, g_strdup_printf("%s.%s", section, key), g_strdup(val));
  }
  g_strfreev(lines);
}
static const char *gs(const char *k, const char *d) { const char *v = kv ? g_hash_table_lookup(kv, k) : NULL; return v ? v : d; }
static double gd(const char *k, double d) { const char *v = kv ? g_hash_table_lookup(kv, k) : NULL; return v ? g_ascii_strtod(v, NULL) : d; }
static RGB gc(const char *k, const char *d) {
  const char *v = gs(k, d); unsigned x = 0; if (*v == '#') v++; sscanf(v, "%6x", &x);
  return (RGB){ ((x >> 16) & 255) / 255.0, ((x >> 8) & 255) / 255.0, (x & 255) / 255.0 };
}
static char *expand(const char *p) {
  if (p[0] == '~' && p[1] == '/') return g_build_filename(g_get_home_dir(), p + 2, NULL);
  return g_strdup(p);
}
static char *preview_dir;   /* directory of the preview sources (for mono2.toml) */

void tokens_load(void) {
  kv = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  char *path = g_build_filename(g_get_user_config_dir(), "monodesk", "monodesk.toml", NULL), *txt = NULL;
  if (g_file_get_contents(path, &txt, NULL, NULL)) parse_toml(txt);   /* read-only */
  g_free(txt); g_free(path);
  const char *pd = g_getenv("MONO2_DIR");
  preview_dir = g_strdup(pd ? pd : ".");
  char *p2 = g_build_filename(preview_dir, "mono2.toml", NULL);
  if (g_file_get_contents(p2, &txt, NULL, NULL)) parse_toml(txt);
  g_free(txt); g_free(p2);
  p2 = g_build_filename(preview_dir, "mono2.local.toml", NULL);       /* git-ignored: identities */
  if (g_file_get_contents(p2, &txt, NULL, NULL)) parse_toml(txt);
  g_free(txt); g_free(p2);

  T.bg = gc("colors.background", "#080808"); T.surface = gc("colors.surface", "#101010");
  T.surface2 = gc("colors.interactive", "#181818"); T.active = gc("colors.active", "#242424");
  T.border = gc("colors.border", "#303030"); T.inactive = gc("colors.inactive", "#555555");
  T.secondary = gc("colors.secondary", "#777777"); T.support = gc("colors.supporting", "#AAAAAA");
  T.icon = gc("colors.icon", "#C8C8C8"); T.text = gc("colors.text", "#E8E8E8"); T.emph = gc("colors.emphasis", "#FFFFFF");
  g_strlcpy(T.sans, gs("fonts.sans", "Inter"), sizeof T.sans);
  g_strlcpy(T.mono, gs("fonts.mono", "IBM Plex Mono"), sizeof T.mono);
  char *wp = expand(gs("layout.wallpaper", "~/Downloads/eyesneverlie.png"));
  g_strlcpy(T.wallpaper, wp, sizeof T.wallpaper); g_free(wp);
  T.px0 = gd("layout.protect_x0", 0.283); T.px1 = gd("layout.protect_x1", 0.717);
  T.py0 = gd("layout.protect_y0", 0.300); T.py1 = gd("layout.protect_y1", 0.664);
  T.ppad = gd("layout.protect_padding", 40);
}

/* ------------------------------------------------------------------ small helpers */
static char *run(const char *dir, char **argv, int timeout_ms) {
  (void)timeout_ms;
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
  else g_snprintf(b, n, "%dh %02dm", (int)(s / 3600), (int)(s % 3600 / 60));
}
void fmt_left(gint64 s, char *b, size_t n) {
  if (s <= 0) { g_strlcpy(b, "now", n); return; }
  gint64 m = (s + 59) / 60, h = m / 60, d = h / 24;
  if (d >= 1) g_snprintf(b, n, "%dd %02dh", (int)d, (int)(h % 24));
  else if (h >= 1) g_snprintf(b, n, "%dh %02dm", (int)h, (int)(m % 60));
  else g_snprintf(b, n, "%dm", (int)m);
}

const char *agent_name(AgentKind k) { return k == AG_CLAUDE ? "Claude Code" : k == AG_CODEX ? "Codex" : "Antigravity"; }
const char *agent_logo(AgentKind k) { return k == AG_CLAUDE ? "claude" : k == AG_CODEX ? "openai" : "antigravity"; }
const char *state_name(AState s) {
  static const char *n[] = {"Offline", "Idle", "Working", "Thinking", "Reading", "Editing", "Building", "Testing",
                            "Needs approval", "Completed", "Error", "Running"};
  return n[s];
}
gboolean state_active(AState s) { return s >= S_RUNNING && s <= S_TESTING; }

/* ------------------------------------------------------------------ git activity */
static GDate grid_start;   /* Monday of the first column */
static void grid_init(void) {
  GDateTime *now = g_date_time_new_now_local();
  GDate today; g_date_clear(&today, 1);
  g_date_set_dmy(&today, g_date_time_get_day_of_month(now), g_date_time_get_month(now), g_date_time_get_year(now));
  int wd = g_date_get_weekday(&today) - 1;            /* Mon = 0 */
  grid_start = today;
  g_date_subtract_days(&grid_start, (GIT_WEEKS - 1) * 7 + wd);
  M.git.today_idx = (GIT_WEEKS - 1) * 7 + wd;
  g_date_time_unref(now);
}
void day_date(int idx, char *buf, size_t n, gboolean longfmt) {
  GDate d = grid_start; g_date_add_days(&d, idx);
  g_date_strftime(buf, n, longfmt ? "%a %d %b %Y" : "%d %b", &d);
}
static int ts_day(gint64 ts) {
  GDateTime *dt = g_date_time_new_from_unix_local(ts);
  GDate d; g_date_clear(&d, 1);
  g_date_set_dmy(&d, g_date_time_get_day_of_month(dt), g_date_time_get_month(dt), g_date_time_get_year(dt));
  g_date_time_unref(dt);
  return g_date_days_between(&grid_start, &d);
}

typedef struct { char common[512], fp[48], name[40]; GPtrArray *commits; } RepoScan;   /* commits: "hash12 ts" */

static char *cache_file(void) {
  char *dir = g_build_filename(g_get_user_cache_dir(), "monodesk-preview", NULL);
  g_mkdir_with_parents(dir, 0700);
  char *p = g_build_filename(dir, "git-activity.tsv", NULL);
  g_free(dir);
  return p;
}

static char *repo_name(const char *common) {
  /* first path component below ~/Projects, else the parent directory of .git */
  char *proj = g_build_filename(g_get_home_dir(), "Projects", NULL);
  char *r;
  if (g_str_has_prefix(common, proj) && common[strlen(proj)] == '/') {
    const char *rest = common + strlen(proj) + 1;
    const char *sl = strchr(rest, '/');
    r = sl ? g_strndup(rest, sl - rest) : g_strdup(rest);
  } else {
    char *p = g_path_get_dirname(common); r = g_path_get_basename(p); g_free(p);
  }
  g_free(proj);
  if (!g_ascii_strcasecmp(r, "auris")) { g_free(r); r = g_strdup("Auris"); }
  return r;
}

static void add_candidates(GPtrArray *dirs, const char *base, int depth) {
  GDir *d = g_dir_open(base, 0, NULL);
  if (!d) return;
  const char *e;
  while ((e = g_dir_read_name(d))) {
    if (e[0] == '.') continue;
    char *p = g_build_filename(base, e, NULL);
    if (!g_file_test(p, G_FILE_TEST_IS_DIR)) { g_free(p); continue; }
    char *g = g_build_filename(p, ".git", NULL);
    gboolean is_repo = g_file_test(g, G_FILE_TEST_EXISTS);
    g_free(g);
    if (is_repo) g_ptr_array_add(dirs, p);
    else if (depth > 0) { add_candidates(dirs, p, depth - 1); g_free(p); }
    else g_free(p);
  }
  g_dir_close(d);
}

void git_scan_blocking(void) {
  gint64 t0 = g_get_monotonic_time();
  GitActivity *G = &M.git;
  grid_init();
  /* identities: global user.email + configured extra identities (mono2.local.toml) */
  GPtrArray *ids = g_ptr_array_new_with_free_func(g_free);
  char *argv_em[] = {"git", "config", "--global", "user.email", NULL};
  char *em = run(NULL, argv_em, 2000);
  if (em) { g_ptr_array_add(ids, g_strdup(g_strstrip(em))); g_free(em); }
  char **extra = g_strsplit(gs("git.identities", ""), ",", -1);
  for (char **x = extra; *x; x++) if (*g_strstrip(*x)) g_ptr_array_add(ids, g_strdup(*x));
  g_strfreev(extra);

  /* candidate working trees */
  GPtrArray *dirs = g_ptr_array_new_with_free_func(g_free);
  char *proj = g_build_filename(g_get_home_dir(), "Projects", NULL);
  add_candidates(dirs, proj, 2);   /* ~/Projects/X, ~/Projects/X/Y (QUANTA/repo, worktree folders) */
  g_free(proj);

  /* previous cache */
  GHashTable *cache = g_hash_table_new(g_str_hash, g_str_equal);   /* common -> RepoScan* */
  char *cf = cache_file(), *ct = slurp(cf);
  if (ct) {
    RepoScan *cur = NULL;
    char **lines = g_strsplit(ct, "\n", -1);
    for (char **l = lines; *l; l++) {
      if ((*l)[0] == 'R') {
        char **f = g_strsplit(*l, "\t", 4);
        if (g_strv_length(f) == 4) {
          cur = g_new0(RepoScan, 1);
          g_strlcpy(cur->common, f[1], sizeof cur->common); g_strlcpy(cur->fp, f[2], sizeof cur->fp);
          g_strlcpy(cur->name, f[3], sizeof cur->name);
          cur->commits = g_ptr_array_new_with_free_func(g_free);
          g_hash_table_insert(cache, cur->common, cur);
        }
        g_strfreev(f);
      } else if ((*l)[0] == 'C' && cur) g_ptr_array_add(cur->commits, g_strdup(*l + 2));
    }
    g_strfreev(lines); g_free(ct);
  }

  GHashTable *seen_common = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  GPtrArray *scans = g_ptr_array_new();
  gint64 since = now_s() - (gint64)(GIT_DAYS + 2) * 86400;
  char since_s[32]; g_snprintf(since_s, sizeof since_s, "--since=@%" G_GINT64_FORMAT, since);
  int reused = 0;
  for (guint i = 0; i < dirs->len; i++) {
    char *argv_c[] = {"git", "-C", dirs->pdata[i], "rev-parse", "--path-format=absolute", "--git-common-dir", NULL};
    char *c = run(NULL, argv_c, 2000);
    if (!c) continue;
    g_strstrip(c);
    if (g_hash_table_contains(seen_common, c)) { g_free(c); continue; }
    g_hash_table_add(seen_common, g_strdup(c));
    /* fingerprint of every ref tip: unchanged refs => unchanged history => reuse the cache */
    char gd_arg[600]; g_snprintf(gd_arg, sizeof gd_arg, "--git-dir=%s", c);
    char *argv_f[] = {"git", gd_arg, "for-each-ref", "--format=%(objectname)", NULL};
    char *refs = run(NULL, argv_f, 4000);
    char *fp = g_compute_checksum_for_string(G_CHECKSUM_SHA1, refs ? refs : "", -1);
    g_free(refs);
    RepoScan *rs = g_hash_table_lookup(cache, c);
    if (rs && !strcmp(rs->fp, fp)) { reused++; g_ptr_array_add(scans, rs); g_hash_table_remove(cache, c); }
    else {
      RepoScan *n = g_new0(RepoScan, 1);
      g_strlcpy(n->common, c, sizeof n->common); g_strlcpy(n->fp, fp, sizeof n->fp);
      char *nm = repo_name(c); g_strlcpy(n->name, nm, sizeof n->name); g_free(nm);
      n->commits = g_ptr_array_new_with_free_func(g_free);
      char *argv_l[] = {"git", gd_arg, "log", "--all", since_s, "--format=%H %at %ae", NULL};
      char *log = run(NULL, argv_l, 20000);
      FOR_LINES(p, log) {
        char h[48], mail[256]; long long ts;
        if (sscanf(*p, "%47s %lld %255s", h, &ts, mail) != 3) continue;
        gboolean mine = FALSE;
        for (guint k = 0; k < ids->len && !mine; k++) mine = !g_ascii_strcasecmp(mail, ids->pdata[k]);
        if (mine) { h[12] = 0; g_ptr_array_add(n->commits, g_strdup_printf("%s %lld", h, ts)); }
      }
      g_free(log);
      g_ptr_array_add(scans, n);
    }
    g_free(fp); g_free(c);
  }

  /* merge with hash de-duplication (same commit in a clone, fork or second checkout counts once) */
  memset(G->count, 0, sizeof G->count); memset(G->repos, 0, sizeof G->repos);
  G->nrepo = 0; G->ncommits_dedup_dropped = 0;
  GHashTable *hashes = g_hash_table_new(g_str_hash, g_str_equal);
  GString *out = g_string_new(NULL);
  for (guint i = 0; i < scans->len; i++) {
    RepoScan *rs = scans->pdata[i];
    g_string_append_printf(out, "R\t%s\t%s\t%s\n", rs->common, rs->fp, rs->name);
    int ri = -1;
    for (int k = 0; k < G->nrepo; k++) if (!strcmp(G->repo[k], rs->name)) ri = k;
    for (guint j = 0; j < rs->commits->len; j++) {
      char *cstr = rs->commits->pdata[j];
      g_string_append_printf(out, "C %s\n", cstr);
      char h[16]; long long ts;
      if (sscanf(cstr, "%15s %lld", h, &ts) != 2) continue;
      if (g_hash_table_contains(hashes, h)) { G->ncommits_dedup_dropped++; continue; }
      g_hash_table_add(hashes, g_strdup(h));
      int d = ts_day(ts);
      if (d < 0 || d > G->today_idx) continue;
      if (ri < 0 && G->nrepo < MAXREPO) { ri = G->nrepo++; g_strlcpy(G->repo[ri], rs->name, sizeof G->repo[ri]); }
      G->count[d]++;
      if (ri >= 0) G->repos[d] |= 1u << ri;
    }
  }
  g_file_set_contents_full(cf, out->str, out->len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_string_free(out, TRUE); g_free(cf);

  /* statistics */
  G->total_year = G->total_26w = G->active_days = G->max = G->week_total = 0;
  for (int d = 0; d <= G->today_idx; d++) {
    if (d > G->today_idx - 365) G->total_year += G->count[d];
    if (d > G->today_idx - 182) G->total_26w += G->count[d];
    if (d > G->today_idx - 7) G->week_total += G->count[d];
    if (G->count[d]) G->active_days++;
    if (G->count[d] > G->max) G->max = G->count[d];
  }
  int s = 0, d = G->today_idx;
  if (!G->count[d]) d--;                       /* today without commits does not break the streak yet */
  for (; d >= 0 && G->count[d]; d--) s++;
  G->streak = s;
  int run_ = 0; G->longest = 0;
  for (d = 0; d <= G->today_idx; d++) { run_ = G->count[d] ? run_ + 1 : 0; if (run_ > G->longest) G->longest = run_; }
  G->nrepos_scanned = scans->len;
  G->from_cache = reused == (int)scans->len;
  G->scanned_at = now_s();
  G->scan_ms = (g_get_monotonic_time() - t0) / 1000.0;
  G->ready = TRUE;
  g_hash_table_destroy(hashes); g_hash_table_destroy(seen_common);
  g_ptr_array_free(dirs, TRUE); g_ptr_array_free(ids, TRUE);
  g_message("git: %d repos (%d from cache), %d commits/yr, streak %d, %.0f ms", G->nrepos_scanned, reused, G->total_year, G->streak, G->scan_ms);
}

/* deterministic heat levels: quantiles of the non-zero days, 4 levels + empty */
int heat_level(int c) {
  static int q[3] = {0, 0, 0}; static gint64 at;
  if (at != M.git.scanned_at) {
    at = M.git.scanned_at;
    int v[GIT_DAYS], n = 0;
    for (int d = 0; d <= M.git.today_idx; d++) if (M.git.count[d]) v[n++] = M.git.count[d];
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && v[j - 1] > v[j]; j--) { int t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
    q[0] = n ? v[n / 4] : 1; q[1] = n ? v[n / 2] : 2; q[2] = n ? v[n * 3 / 4] : 3;
  }
  if (c <= 0) return 0;
  if (c <= q[0]) return 1;
  if (c <= q[1]) return 2;
  if (c <= q[2]) return 3;
  return 4;
}

/* ------------------------------------------------------------------ projects */
static void project_status(Project *p) {
  char *argv_s[] = {"git", "-C", p->path, "--no-optional-locks", "status", "--porcelain=v2", "--branch", NULL};
  char *o = run(NULL, argv_s, 5000);
  p->ok = o != NULL;
  p->modified = p->untracked = p->staged = p->ahead = p->behind = 0; p->has_upstream = FALSE;
  FOR_LINES(x, o) {
    char *s = *x;
    if (g_str_has_prefix(s, "# branch.head ")) g_strlcpy(p->branch, s + 14, sizeof p->branch);
    else if (g_str_has_prefix(s, "# branch.upstream ")) p->has_upstream = TRUE;
    else if (g_str_has_prefix(s, "# branch.ab ")) sscanf(s + 12, "+%d -%d", &p->ahead, &p->behind);
    else if ((s[0] == '1' || s[0] == '2' || s[0] == 'u') && s[1] == ' ') {
      if (s[2] != '.') p->staged++;
      if (s[3] != '.') p->modified++;
    } else if (s[0] == '?') p->untracked++;
  }
  g_free(o);
  char *argv_l[] = {"git", "-C", p->path, "log", "-1", "--format=%ct%x09%s", NULL};
  o = run(NULL, argv_l, 3000);
  if (o) {
    char *tab = strchr(o, '\t');
    p->last_commit = atoll(o);
    if (tab) { g_strstrip(tab + 1); g_strlcpy(p->last_subject, tab + 1, sizeof p->last_subject); }
    g_free(o);
  }
}

void projects_refresh_blocking(void) {
  /* pinned = "Name=path; Name=path" in mono2.toml (ordering = display order) */
  const char *pin = gs("projects.pinned",
    "QUANTA=~/Projects/QUANTA/worktrees/integration;Noesis=~/Projects/Noesis;Synapse=~/Projects/Synapse;"
    "Auris=~/Projects/auris;monochrome-desktop=~/Projects/monochrome-desktop;InferenceLab=~/Projects/InferenceLab");
  char **items = g_strsplit(pin, ";", -1);
  M.nproj = 0;
  for (char **it = items; *it && M.nproj < MAXPROJ; it++) {
    char *e = strchr(*it, '=');
    if (!e) continue;
    *e = 0;
    Project *p = &M.proj[M.nproj];
    memset(p, 0, sizeof *p);
    g_strlcpy(p->name, g_strstrip(*it), sizeof p->name);
    char *pp = expand(g_strstrip(e + 1)); g_strlcpy(p->path, pp, sizeof p->path); g_free(pp);
    p->pinned = TRUE;
    if (!g_file_test(p->path, G_FILE_TEST_IS_DIR)) continue;
    project_status(p);
    M.nproj++;
  }
  g_strfreev(items);
}

/* ------------------------------------------------------------------ telemetry */
static char temp_path[256];
static void find_temp(void) {
  for (int i = 0; i < 16 && !temp_path[0]; i++) {          /* coretemp package sensor first */
    char p[128]; g_snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", i);
    char *n = slurp(p);
    if (n && g_str_has_prefix(n, "coretemp")) g_snprintf(temp_path, sizeof temp_path, "/sys/class/hwmon/hwmon%d/temp1_input", i);
    g_free(n);
  }
  for (int i = 0; i < 16 && !temp_path[0]; i++) {
    char p[128]; g_snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
    char *n = slurp(p);
    if (n && g_str_has_prefix(n, "x86_pkg_temp")) g_snprintf(temp_path, sizeof temp_path, "/sys/class/thermal/thermal_zone%d/temp", i);
    g_free(n);
  }
}

static void push(double *h, double v) { memmove(h, h + 1, (HIST - 1) * sizeof *h); h[HIST - 1] = v; }

void telemetry_sample(void) {
  Telemetry *t = &M.tel;
  static unsigned long long pt[17], pi[17]; static gboolean first = TRUE;
  char *s = slurp("/proc/stat");
  int core = 0;
  FOR_LINES(x, s) {
    if (strncmp(*x, "cpu", 3)) continue;
    unsigned long long u, n, sy, id, io, irq, sirq, st;
    int idx;
    char name[16];
    if (sscanf(*x, "%15s %llu %llu %llu %llu %llu %llu %llu %llu", name, &u, &n, &sy, &id, &io, &irq, &sirq, &st) < 9) continue;
    idx = name[3] ? atoi(name + 3) + 1 : 0;
    if (idx > 16) continue;
    unsigned long long tot = u + n + sy + id + io + irq + sirq + st, idle = id + io;
    double pct = (!first && tot > pt[idx]) ? 100.0 * (1.0 - (double)(idle - pi[idx]) / (tot - pt[idx])) : 0;
    pt[idx] = tot; pi[idx] = idle;
    if (idx == 0) t->cpu = pct; else { t->core[idx - 1] = pct; core = MAX(core, idx); }
  }
  g_free(s);
  t->ncores = core;
  first = FALSE;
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
  if (!temp_path[0]) find_temp();
  long tv = temp_path[0] ? slurp_long(temp_path, -1) : -1;
  t->temp_ok = tv > 0; t->temp = tv > 0 ? tv / 1000.0 : 0;
  double f = 0; int nf = 0;
  for (int i = 0; i < 16; i++) {
    char p[96]; g_snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
    long v = slurp_long(p, -1); if (v <= 0) break; f += v; nf++;
  }
  t->freq = nf ? f / nf / 1e6 : 0;
  /* network throughput (all interfaces except lo) */
  static unsigned long long prx, ptx; static gint64 pts;
  s = slurp("/proc/net/dev");
  unsigned long long rx = 0, tx = 0;
  FOR_LINES(x, s) {
    char *c = strchr(*x, ':');
    if (c && !strstr(*x, "lo:")) { unsigned long long a, b, d1, d2, d3, d4, d5, d6, e; if (sscanf(c + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &a, &d1, &d2, &d3, &d4, &d5, &d6, &b, &e) >= 9) { rx += a; tx += e; } }
  }
  g_free(s);
  gint64 nt = g_get_monotonic_time();
  if (pts) { double dt = (nt - pts) / 1e6; t->rx = (rx - prx) / 1024.0 / dt; t->tx = (tx - ptx) / 1024.0 / dt; }
  prx = rx; ptx = tx; pts = nt;
  push(t->cpu_h, t->cpu); push(t->mem_h, t->mem); push(t->temp_h, t->temp);
  if (t->nh < HIST) t->nh++;
}

/* Top processes by CPU over the last interval — only computed for the detail view. */
static void top_processes(double interval) {
  static GHashTable *prev; if (!prev) prev = g_hash_table_new(g_direct_hash, g_direct_equal);
  long hz = sysconf(_SC_CLK_TCK);
  long page = sysconf(_SC_PAGESIZE);
  Telemetry *t = &M.tel;
  t->ntop = 0;
  DIR *d = opendir("/proc"); struct dirent *e;
  struct { char n[24]; double c, m; } best[5] = {{{0}}};
  GHashTable *cur = g_hash_table_new(g_direct_hash, g_direct_equal);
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
    double cpu = g_hash_table_lookup_extended(prev, GINT_TO_POINTER(pid), NULL, &pv) ? 100.0 * (tk - GPOINTER_TO_SIZE(pv)) / hz / interval : 0;
    double mem = rss * (double)page / 1048576.0;
    for (int i = 0; i < 5; i++) if (cpu > best[i].c || (!best[i].n[0])) {
      memmove(&best[i + 1], &best[i], (4 - i) * sizeof best[0]);
      g_strlcpy(best[i].n, name, sizeof best[i].n); best[i].c = cpu; best[i].m = mem; break;
    }
  }
  if (d) closedir(d);
  g_hash_table_destroy(prev); prev = cur;
  for (int i = 0; i < 5 && best[i].n[0]; i++) { g_strlcpy(t->top[i].name, best[i].n, sizeof t->top[i].name); t->top[i].cpu = best[i].c; t->top[i].mem = best[i].m; t->ntop++; }
}

/* ------------------------------------------------------------------ system state (Command Center) */
void sys_refresh(void) {
  SysState *s = &M.sys;
  s->bat = slurp_long("/sys/class/power_supply/BAT0/capacity", -1);
  s->bat_ok = s->bat >= 0;
  char *st = slurp("/sys/class/power_supply/BAT0/status");
  g_strlcpy(s->bat_state, st ? g_strstrip(st) : "", sizeof s->bat_state); g_free(st);
  s->bat_w = slurp_long("/sys/class/power_supply/BAT0/power_now", 0) / 1e6;
  long b = slurp_long("/sys/class/backlight/intel_backlight/brightness", -1), bm = slurp_long("/sys/class/backlight/intel_backlight/max_brightness", -1);
  s->bright_ok = b >= 0 && bm > 0; s->bright = s->bright_ok ? (int)lround(100.0 * b / bm) : 0;
  char *a1[] = {"pactl", "get-sink-volume", "@DEFAULT_SINK@", NULL};
  char *o = run(NULL, a1, 1500);
  char *pc = o ? strchr(o, '%') : NULL;
  if (pc) { while (pc > o && g_ascii_isdigit(pc[-1])) pc--; s->vol = atoi(pc); }
  g_free(o);
  char *a2[] = {"pactl", "get-sink-mute", "@DEFAULT_SINK@", NULL};
  o = run(NULL, a2, 1500); s->muted = o && strstr(o, "yes"); g_free(o);
  char *a3[] = {"pactl", "get-source-mute", "@DEFAULT_SOURCE@", NULL};
  o = run(NULL, a3, 1500); s->mic_muted = o && strstr(o, "yes"); g_free(o);
  /* output list: descriptions of sinks */
  char *a4[] = {"pactl", "list", "sinks", NULL};
  o = run(NULL, a4, 2000);
  s->noutputs = 0;
  FOR_LINES(x, o) {
    char *ds = strstr(*x, "Description: ");
    if (ds && s->noutputs < 4) g_strlcpy(s->outputs[s->noutputs++], ds + 13, sizeof s->outputs[0]);
  }
  g_free(o);
  if (s->noutputs) g_strlcpy(s->sink, s->outputs[0], sizeof s->sink);
  char *a5[] = {"bluetoothctl", "show", NULL};
  o = run(NULL, a5, 1500); s->bt_on = o && strstr(o, "Powered: yes"); g_free(o);
  char *a6[] = {"nmcli", "-t", "-f", "WIFI", "radio", NULL};
  o = run(NULL, a6, 1500); s->wifi_on = o && strstr(o, "enabled"); g_free(o);
  /* network names are private: the preview always shows sanitized names */
  g_strlcpy(s->wifi, s->wifi_on ? "home-5G" : "", sizeof s->wifi); s->wifi_signal = 78;
  const char *nets[] = {"home-5G", "home-2.4G", "neighbour", "guest"}; int sig[] = {78, 64, 31, 22};
  s->nwifi = 4; for (int i = 0; i < 4; i++) { g_strlcpy(s->wifi_list[i], nets[i], sizeof s->wifi_list[i]); s->wifi_sig[i] = sig[i]; }
  g_strlcpy(s->profile, "balanced", sizeof s->profile);
  if (!s->noutputs) { g_strlcpy(s->outputs[0], "Built-in Audio Analog Stereo", 48); s->noutputs = 1; }
}

/* ------------------------------------------------------------------ agents (real, honest states only) */
static char *proj_of(const char *cwd) {
  const char *home = g_get_home_dir();
  if (!strcmp(cwd, home)) return g_strdup("home");
  for (int i = 0; i < M.nproj; i++) if (g_str_has_prefix(cwd, M.proj[i].path)) return g_strdup(M.proj[i].name);
  char *proj = g_build_filename(home, "Projects", NULL);
  char *r;
  if (g_str_has_prefix(cwd, proj) && cwd[strlen(proj)] == '/') {
    const char *rest = cwd + strlen(proj) + 1, *sl = strchr(rest, '/');
    r = sl ? g_strndup(rest, sl - rest) : g_strdup(rest);
  } else r = g_path_get_basename(cwd);
  g_free(proj);
  return r;
}
static gint64 proc_start(int pid) {
  static long long btime; long hz = sysconf(_SC_CLK_TCK);
  if (!btime) { char *s = slurp("/proc/stat"); char *b = s ? strstr(s, "btime ") : NULL; btime = b ? atoll(b + 6) : 0; g_free(s); }
  char p[64]; g_snprintf(p, sizeof p, "/proc/%d/stat", pid);
  char *s = slurp(p); if (!s) return 0;
  char *rp = strrchr(s, ')'); unsigned long long st = 0;
  if (rp) sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &st);
  g_free(s);
  return btime + st / hz;
}

void agents_scan_real(void) {
  M.nsess = 0;
  /* Claude Code writes ~/.claude/sessions/<pid>.json itself (pid, cwd, startedAt, status busy|idle). */
  char *dir = g_build_filename(g_get_home_dir(), ".claude", "sessions", NULL);
  GDir *d = g_dir_open(dir, 0, NULL);
  const char *e;
  while (d && (e = g_dir_read_name(d)) && M.nsess < MAXSESS) {
    if (!g_str_has_suffix(e, ".json")) continue;
    char *p = g_build_filename(dir, e, NULL);
    JsonParser *ps = json_parser_new();
    if (json_parser_load_from_file(ps, p, NULL) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(ps))) {
      JsonObject *o = json_node_get_object(json_parser_get_root(ps));
      int pid = json_object_get_int_member_with_default(o, "pid", 0);
      char pp[32]; g_snprintf(pp, sizeof pp, "/proc/%d", pid);
      if (pid > 0 && g_file_test(pp, G_FILE_TEST_IS_DIR)) {      /* stale files of exited sessions are ignored */
        Session *s = &M.sess[M.nsess++];
        memset(s, 0, sizeof *s);
        s->kind = AG_CLAUDE; s->pid = pid; s->real = TRUE;
        const char *st = json_object_get_string_member_with_default(o, "status", "");
        s->st = !strcmp(st, "busy") ? S_RUNNING : !strcmp(st, "idle") ? S_IDLE :
                (strstr(st, "wait") || strstr(st, "permission")) ? S_WAITING : S_UNKNOWN;
        char *pj = proj_of(json_object_get_string_member_with_default(o, "cwd", "")); g_strlcpy(s->project, pj, sizeof s->project); g_free(pj);
        s->started = json_object_get_int_member_with_default(o, "startedAt", 0) / 1000;
        g_strlcpy(s->source, "session file (status)", sizeof s->source);
      }
    }
    g_object_unref(ps); g_free(p);
  }
  if (d) g_dir_close(d);
  g_free(dir);
  /* Codex / Antigravity: only process presence + working directory => honest "Running" */
  DIR *pd = opendir("/proc"); struct dirent *de;
  while (pd && (de = readdir(pd)) && M.nsess < MAXSESS) {
    int pid = atoi(de->d_name); if (pid <= 0) continue;
    char p[64]; g_snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    gsize n; char *cl = NULL;
    if (!g_file_get_contents(p, &cl, &n, NULL) || !n) { g_free(cl); continue; }
    char *base = g_path_get_basename(cl);
    const char *arg1 = strlen(cl) + 1 < n ? cl + strlen(cl) + 1 : "";
    int kind = -1;
    if (!strcmp(base, "codex") && strcmp(arg1, "app-server") && strcmp(arg1, "exec")) kind = AG_CODEX;
    else if ((!strcmp(base, "agy") || !strcmp(base, "antigravity")) && strcmp(arg1, "usage")) kind = AG_AGY;
    g_free(base); g_free(cl);
    if (kind < 0) continue;
    g_snprintf(p, sizeof p, "/proc/%d/cwd", pid);
    char *cwd = g_file_read_link(p, NULL);
    Session *s = &M.sess[M.nsess++];
    memset(s, 0, sizeof *s);
    s->kind = kind; s->pid = pid; s->real = TRUE; s->st = S_UNKNOWN;
    char *pj = proj_of(cwd ? cwd : "?"); g_strlcpy(s->project, pj, sizeof s->project); g_free(pj); g_free(cwd);
    s->started = proc_start(pid);
    g_strlcpy(s->source, "process only (no activity source)", sizeof s->source);
  }
  if (pd) closedir(pd);
}

/* ------------------------------------------------------------------ quota (production caches, read-only) */
static void quota_load(void) {
  for (int i = 0; i < 3; i++) memset(&M.quota[i], 0, sizeof M.quota[i]);
  /* claude: status-line capture */
  char *p = g_build_filename(g_get_user_cache_dir(), "monodesk", "claude-rate-limits.json", NULL);
  JsonParser *ps = json_parser_new();
  if (json_parser_load_from_file(ps, p, NULL) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(ps))) {
    JsonObject *o = json_node_get_object(json_parser_get_root(ps));
    JsonObject *rl = json_object_has_member(o, "rate_limits") ? json_object_get_object_member(o, "rate_limits") : NULL;
    const char *k[] = {"five_hour", "seven_day"}; const char *lb[] = {"5h", "7d"};
    double best = 1e9;
    for (int i = 0; rl && i < 2; i++) {
      if (!json_object_has_member(rl, k[i]) || JSON_NODE_HOLDS_NULL(json_object_get_member(rl, k[i]))) continue;
      JsonObject *w = json_object_get_object_member(rl, k[i]);
      double rem = 100 - json_object_get_double_member_with_default(w, "used_percentage", 100);
      gint64 r = json_object_get_int_member_with_default(w, "resets_at", 0);
      if (r > 100000000000LL) r /= 1000;
      if (r > 0 && r <= now_s()) continue;
      if (rem < best) { best = rem; M.quota[0] = (Quota){rem, "", r, TRUE, FALSE}; g_strlcpy(M.quota[0].win, lb[i], 8); }
    }
    gint64 cap = json_object_get_int_member_with_default(o, "captured_at", 0);
    M.quota[0].stale = cap && now_s() - cap > 1800;
  }
  g_object_unref(ps); g_free(p);
  p = g_build_filename(g_get_user_cache_dir(), "monodesk", "quota.json", NULL);
  ps = json_parser_new();
  if (json_parser_load_from_file(ps, p, NULL) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(ps))) {
    JsonObject *o = json_node_get_object(json_parser_get_root(ps));
    const char *ids[] = {NULL, "codex", "agy"};
    for (int i = 1; i < 3; i++) {
      if (!json_object_has_member(o, ids[i])) continue;
      JsonObject *po = json_object_get_object_member(o, ids[i]);
      JsonArray *a = json_object_get_array_member(po, "windows");
      double best = 1e9;
      for (guint j = 0; a && j < json_array_get_length(a); j++) {
        JsonObject *w = json_array_get_object_element(a, j);
        double rem = json_object_get_double_member_with_default(w, "remaining", -1);
        gint64 r = json_object_get_int_member_with_default(w, "resets_at", 0);
        int mins = json_object_get_int_member_with_default(w, "minutes", 0);
        if (rem < 0 || (r > 0 && r <= now_s())) continue;
        if (rem < best) { best = rem; M.quota[i] = (Quota){rem, "", r, TRUE, FALSE}; g_strlcpy(M.quota[i].win, mins == 300 ? "5h" : mins == 10080 ? "7d" : "", 8); }
      }
      M.quota[i].stale = now_s() - json_object_get_int_member_with_default(po, "updated", 0) > 1800;
    }
  }
  g_object_unref(ps); g_free(p);
  /* preview fallback (clearly simulated) where a provider has no valid cached value */
  static const Quota fb[3] = {{67, "5h", 0, TRUE, FALSE}, {32, "5h", 0, TRUE, FALSE}, {52, "7d", 0, TRUE, FALSE}};
  static const int fbl[3] = {3 * 3600 + 35 * 60, 3 * 3600 + 19 * 60, 39 * 3600};
  for (int i = 0; i < 3; i++) if (!M.quota[i].ok || U.shot) { M.quota[i] = fb[i]; M.quota[i].resets = now_s() + fbl[i]; }
}

/* ------------------------------------------------------------------ simulated content */
static void mock_bars(guint32 seed, double energy) {
  M.nbars = 64;
  GRand *r = g_rand_new_with_seed(seed);
  for (int i = 0; i < M.nbars; i++) {
    double x = (double)i / M.nbars;
    double env = 0.62 * exp(-x * 1.6) + 0.22 + 0.16 * sin(x * 9.0 + 1.2);
    M.bars[i] = CLAMP(energy * env * (0.55 + 0.45 * g_rand_double(r)), 0, 1);
  }
  g_rand_free(r);
}

static const char *DEMO_NOTES =
  "# research\n- [ ] проверить FFT окно 4096\n- [x] quota widget\n- [ ] 目は嘘をつきません — font check\nидея: связать inbox с Synapse";

static void synth_history(double *h, double base, double amp, guint32 seed) {
  GRand *r = g_rand_new_with_seed(seed);
  double v = base;
  for (int i = 0; i < HIST; i++) { v += (g_rand_double(r) - 0.5) * amp; v = v * 0.7 + base * 0.3; h[i] = MAX(0, v); }
  g_rand_free(r);
}

void data_mock_paused(void) { M.music.playing = FALSE; mock_bars(7, 0.0); }

void data_mock_idle(void) {
  M.nsess = 0;
  M.music.playing = FALSE; M.music.present = FALSE;
  M.notes[0] = 0;
}

void data_mock_busy(void) {
  gint64 n = now_s();
  static const struct { AgentKind k; AState s; const char *p; int min; const char *src; } S[] = {
    {AG_CLAUDE, S_EDITING, "QUANTA", 47, "hook: PreToolUse Edit"},
    {AG_CLAUDE, S_TESTING, "monochrome-desktop", 12, "hook: PreToolUse Bash (make test)"},
    {AG_CLAUDE, S_WAITING, "Noesis", 23, "hook: Notification permission_prompt"},
    {AG_CODEX, S_READING, "Synapse", 31, "notify + rollout events"},
    {AG_AGY, S_UNKNOWN, "Auris", 8, "process only"},
  };
  M.nsess = G_N_ELEMENTS(S);
  for (int i = 0; i < M.nsess; i++) {
    Session *s = &M.sess[i];
    memset(s, 0, sizeof *s);
    s->kind = S[i].k; s->st = S[i].s; s->started = n - S[i].min * 60; s->pid = 0; s->real = FALSE;
    g_strlcpy(s->project, S[i].p, sizeof s->project); g_strlcpy(s->source, S[i].src, sizeof s->source);
  }
  Telemetry *t = &M.tel;
  synth_history(t->cpu_h, 78, 40, 11); synth_history(t->mem_h, 71, 4, 12); synth_history(t->temp_h, 81, 5, 13);
  t->cpu_h[HIST - 1] = 87; t->mem_h[HIST - 1] = 72; t->temp_h[HIST - 1] = 84;
  t->cpu = 87; t->mem = 72; t->temp = 84; t->temp_ok = TRUE; t->nh = HIST; t->freq = 3.12;
  for (int i = 0; i < t->ncores; i++) t->core[i] = 70 + 7 * i % 29;
  t->mem_avail = t->mem_total * 0.28; t->swap_used = 0.6;
  static const struct { const char *n; double c, m; } tp[] = {{"cc1plus", 96, 412}, {"cc1plus", 91, 380}, {"claude", 18, 310}, {"pytest", 14, 210}, {"Xorg", 6, 96}};
  t->ntop = 5; for (int i = 0; i < 5; i++) { g_strlcpy(t->top[i].name, tp[i].n, 24); t->top[i].cpu = tp[i].c; t->top[i].mem = tp[i].m; }
  t->rx = 1840; t->tx = 312;
  /* a project with a very long branch name and real-looking change counts */
  for (int i = 0; i < M.nproj; i++) if (!strcmp(M.proj[i].name, "Noesis")) {
    g_strlcpy(M.proj[i].branch, "feature/orchestrator-checkpoint-recovery-and-resume-hardening", sizeof M.proj[i].branch);
    M.proj[i].modified = 14; M.proj[i].untracked = 3; M.proj[i].ahead = 2;
  }
  for (int i = 0; i < M.nproj; i++) if (!strcmp(M.proj[i].name, "QUANTA")) { M.proj[i].modified = 6; M.proj[i].staged = 2; }
  mock_bars(3, 1.0);
}

void data_init(gboolean shot) {
  U.shot = shot;
  projects_refresh_blocking();
  git_scan_blocking();
  quota_load();
  telemetry_sample();
  g_usleep(600000);
  telemetry_sample();
  top_processes(0.6);
  g_usleep(400000);
  top_processes(0.4);
  sys_refresh();
  agents_scan_real();
  Telemetry *t = &M.tel;
  if (shot) {   /* deterministic 60 s history around the real current values */
    synth_history(t->cpu_h, MAX(t->cpu, 6), 10, 21); synth_history(t->mem_h, t->mem, 1.5, 22); synth_history(t->temp_h, t->temp, 2, 23);
    t->cpu_h[HIST - 1] = t->cpu; t->mem_h[HIST - 1] = t->mem; t->temp_h[HIST - 1] = t->temp; t->nh = HIST;
  }
  M.music.present = TRUE; M.music.playing = TRUE;
  g_strlcpy(M.music.title, "Fife Eternal", sizeof M.music.title);
  g_strlcpy(M.music.artist, "Gloryhammer", sizeof M.music.artist);
  M.music.len = 245; M.music.pos = 96;
  mock_bars(5, 0.9);
  g_strlcpy(M.notes, DEMO_NOTES, sizeof M.notes);
}

void data_tick(void) {
  telemetry_sample();
  static int n; if (++n % 2 == 0) top_processes(4.0);
}
/* preview animation only: smooth random walk of the simulated spectrum (no audio capture in the preview) */
void data_bars_step(void) {
  static guint32 seed = 100; static double target[96];
  if (seed % 3 == 0) { GRand *r = g_rand_new_with_seed(seed); for (int i = 0; i < M.nbars; i++) { double x = (double)i / M.nbars;
    target[i] = CLAMP((0.62 * exp(-x * 1.6) + 0.22 + 0.16 * sin(x * 9.0 + seed * 0.07)) * (0.5 + 0.5 * g_rand_double(r)), 0, 1); } g_rand_free(r); }
  seed++;
  for (int i = 0; i < M.nbars; i++) M.bars[i] += (target[i] - M.bars[i]) * 0.35;
}

void data_mock_light(void) {
  gint64 n = now_s();
  static const struct { AgentKind k; AState s; const char *p; int min; const char *src; } S[] = {
    {AG_CLAUDE, S_EDITING, "monochrome-desktop", 34, "hook: PreToolUse Edit"},
    {AG_CODEX, S_IDLE, "QUANTA", 72, "notify: agent-turn-complete"},
  };
  M.nsess = G_N_ELEMENTS(S);
  for (int i = 0; i < M.nsess; i++) {
    Session *s = &M.sess[i]; memset(s, 0, sizeof *s);
    s->kind = S[i].k; s->st = S[i].s; s->started = n - S[i].min * 60; s->real = FALSE;
    g_strlcpy(s->project, S[i].p, sizeof s->project); g_strlcpy(s->source, S[i].src, sizeof s->source);
  }
}
