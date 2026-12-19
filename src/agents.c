/* monodesk — agent session monitoring (no model tokens, never reads prompts or code).
 *
 *   Claude Code  ~/.claude/sessions/<pid>.json, written by Claude Code itself: pid, cwd, sessionId, status busy|idle,
 *                tmux pane. Detailed states come from the optional monodesk-hook (official Claude Code hooks), which
 *                writes only {state, ts} per session to ~/.cache/monodesk/agents/. Both watched with inotify.
 *   Codex        rollout files ~/.codex/sessions/YYYY/MM/DD/rollout-*.jsonl (written by Codex): only the event *types* of
 *                the last lines are inspected (task started/complete, reasoning, tool call, approval request, error).
 *   Antigravity  process + working directory only → honest RUNNING.
 * Notifications fire on state transitions only (one per session and state), replacing the previous one. */
#include "ui.h"
#include <json-glib/json-glib.h>
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

static char *sess_dir, *hook_dir;
static GFileMonitor *mon_sess, *mon_hook;
static guint scan_src, debounce_src;
static GHashTable *notified;     /* session id -> last notified state */
static gboolean first_scan = TRUE;

const char *agent_name(AgentKind k) { return k == AG_CLAUDE ? "Claude Code" : k == AG_CODEX ? "Codex" : "Antigravity"; }
const char *agent_short(AgentKind k) { return k == AG_CLAUDE ? "CLAUDE" : k == AG_CODEX ? "CODEX" : "AGY"; }
const char *agent_logo(AgentKind k) { return k == AG_CLAUDE ? "claude" : k == AG_CODEX ? "openai" : "antigravity"; }
const char *state_name(AState s) {
  static const char *n[] = {"offline", "idle", "running", "thinking", "reading", "editing", "building", "testing",
                            "needs approval", "completed", "error", "unknown"};
  return n[s];
}
gboolean state_active(AState s) { return s >= S_RUNNING && s <= S_TESTING; }
int agents_waiting(void) { int n = 0; for (int i = 0; i < M.nsess; i++) if (M.sess[i].st == S_WAITING) n++; return n; }

static char *slurp(const char *p) { char *t = NULL; return g_file_get_contents(p, &t, NULL, NULL) ? t : NULL; }

static void proj_of(const char *cwd, char *out, size_t n) {
  const char *home = g_get_home_dir();
  if (!cwd || !*cwd) { g_strlcpy(out, "?", n); return; }
  if (!strcmp(cwd, home)) { g_strlcpy(out, "~", n); return; }
  for (int i = 0; i < M.nproj; i++)
    if (g_str_has_prefix(cwd, M.proj[i].path) && (cwd[strlen(M.proj[i].path)] == '/' || !cwd[strlen(M.proj[i].path)])) { g_strlcpy(out, M.proj[i].name, n); return; }
  const char *pd = cfg.projects_dir;
  if (g_str_has_prefix(cwd, pd) && cwd[strlen(pd)] == '/') {
    const char *rest = cwd + strlen(pd) + 1, *sl = strchr(rest, '/');
    g_strlcpy(out, rest, sl ? MIN(n, (size_t)(sl - rest + 1)) : n);
    return;
  }
  char *b = g_path_get_basename(cwd); g_strlcpy(out, b, n); g_free(b);
}

static gint64 proc_start(int pid) {
  static long long btime;
  long hz = sysconf(_SC_CLK_TCK);
  if (!btime) { char *s = slurp("/proc/stat"); char *b = s ? strstr(s, "btime ") : NULL; btime = b ? atoll(b + 6) : 0; g_free(s); }
  char p[64]; g_snprintf(p, sizeof p, "/proc/%d/stat", pid);
  char *s = slurp(p); if (!s) return 0;
  char *rp = strrchr(s, ')'); unsigned long long st = 0;
  if (rp) sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &st);
  g_free(s);
  return btime + st / hz;
}
static int ppid_of(int pid) {
  char p[64]; g_snprintf(p, sizeof p, "/proc/%d/stat", pid);
  char *s = slurp(p); if (!s) return 0;
  char *rp = strrchr(s, ')'); int pp = 0;
  if (rp) sscanf(rp + 2, "%*c %d", &pp);
  g_free(s);
  return pp;
}

/* ------------------------------------------------------------------ Claude Code */
static AState hook_state(const char *s) {
  static const struct { const char *k; AState v; } m[] = {
    {"thinking", S_THINKING}, {"reading", S_READING}, {"editing", S_EDITING}, {"building", S_BUILDING},
    {"testing", S_TESTING}, {"running", S_RUNNING}, {"waiting", S_WAITING}, {"completed", S_DONE},
    {"error", S_ERROR}, {"idle", S_IDLE}};
  for (guint i = 0; i < G_N_ELEMENTS(m); i++) if (!strcmp(s, m[i].k)) return m[i].v;
  return S_UNKNOWN;
}
static void scan_claude(void) {
  GDir *d = g_dir_open(sess_dir, 0, NULL);
  const char *e;
  while (d && (e = g_dir_read_name(d)) && M.nsess < MAXSESS) {
    if (!g_str_has_suffix(e, ".json")) continue;
    char *p = g_build_filename(sess_dir, e, NULL);
    JsonParser *ps = json_parser_new();
    if (json_parser_load_from_file(ps, p, NULL) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(ps))) {
      JsonObject *o = json_node_get_object(json_parser_get_root(ps));
      int pid = json_object_get_int_member_with_default(o, "pid", 0);
      char pp[32]; g_snprintf(pp, sizeof pp, "/proc/%d", pid);
      if (pid > 0 && g_file_test(pp, G_FILE_TEST_IS_DIR)) {       /* files of exited sessions are ignored */
        Session *s = &M.sess[M.nsess++];
        memset(s, 0, sizeof *s);
        s->kind = AG_CLAUDE; s->pid = pid;
        g_strlcpy(s->id, json_object_get_string_member_with_default(o, "sessionId", ""), sizeof s->id);
        g_strlcpy(s->cwd, json_object_get_string_member_with_default(o, "cwd", ""), sizeof s->cwd);
        g_strlcpy(s->tmux, json_object_get_string_member_with_default(o, "tmux", ""), sizeof s->tmux);
        proj_of(s->cwd, s->project, sizeof s->project);
        s->started = json_object_get_int_member_with_default(o, "startedAt", 0) / 1000;
        const char *st = json_object_get_string_member_with_default(o, "status", "");
        gint64 bts = json_object_get_int_member_with_default(o, "statusUpdatedAt", 0) / 1000;
        AState bs = !strcmp(st, "busy") ? S_RUNNING : !strcmp(st, "idle") ? S_IDLE :
                    (strstr(st, "wait") || strstr(st, "permission")) ? S_WAITING : S_UNKNOWN;
        s->st = bs; s->state_at = bts;
        g_strlcpy(s->source, "session file", sizeof s->source);
        /* detailed state from the hook, when installed */
        char hf[160]; g_snprintf(hf, sizeof hf, "claude-%s.json", s->id);
        char *hp = g_build_filename(hook_dir, hf, NULL), *ht = s->id[0] ? slurp(hp) : NULL;
        g_free(hp);
        char hs[24] = ""; long long hts = 0;
        if (ht) {
          char *a = strstr(ht, "\"state\":\""), *b = strstr(ht, "\"ts\":");
          if (a) sscanf(a + 9, "%23[a-z]", hs);
          if (b) hts = atoll(b + 5);
          g_free(ht);
        }
        if (hs[0] && hts) {
          AState h = hook_state(hs);
          g_strlcpy(s->source, "hooks", sizeof s->source);
          if (h == S_DONE && now_s() - hts > 600) h = S_IDLE;           /* "completed" fades after 10 min */
          if (hts + 1 >= bts) { s->st = h; s->state_at = hts; }       /* hook is the newer signal */
          else if (bs == S_IDLE) s->st = (h == S_DONE || h == S_ERROR) ? h : S_IDLE;
          else if (bs == S_RUNNING) s->st = (state_active(h) || h == S_WAITING) ? h : S_RUNNING;
          if (s->st == h) s->state_at = hts;
        }
      }
    }
    g_object_unref(ps); g_free(p);
  }
  if (d) g_dir_close(d);
}

/* ------------------------------------------------------------------ Codex (rollout event types only) */
typedef struct { char cwd[256]; gint64 started; } RollMeta;
static GHashTable *roll_meta;   /* path -> RollMeta */

static AState codex_tail_state(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return S_UNKNOWN;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f), off = MAX(0, sz - 48 * 1024);
  fseek(f, off, SEEK_SET);
  char *buf = g_malloc(sz - off + 1);
  size_t n = fread(buf, 1, sz - off, f); buf[n] = 0;
  fclose(f);
  AState st = S_UNKNOWN;
  /* walk lines from the end; only the "type" fields are compared */
  char *end = buf + n;
  while (end > buf && st == S_UNKNOWN) {
    char *ls = end - 1;
    while (ls > buf && ls[-1] != '\n') ls--;
    char *pt = strstr(ls, "\"payload\":{\"type\":\"");
    if (pt && pt < end) {
      char t[48] = ""; sscanf(pt + 19, "%47[a-z_]", t);
      if (!strcmp(t, "task_complete")) st = S_DONE;
      else if (!strcmp(t, "turn_aborted")) st = S_IDLE;
      else if (!strcmp(t, "error") || !strcmp(t, "stream_error")) st = S_ERROR;
      else if (strstr(t, "approval_request") || !strcmp(t, "request_permissions")) st = S_WAITING;
      else if (!strcmp(t, "patch_apply_begin")) st = S_EDITING;
      else if (!strcmp(t, "reasoning") || !strcmp(t, "task_started") || !strcmp(t, "agent_reasoning")) st = S_THINKING;
      else if (!strcmp(t, "custom_tool_call") || !strcmp(t, "function_call") || !strcmp(t, "exec_command_begin")) st = S_RUNNING;
      else if (!strcmp(t, "custom_tool_call_output") || !strcmp(t, "function_call_output")) st = S_THINKING;
    }
    end = ls > buf ? ls - 1 : buf;
  }
  g_free(buf);
  return st;
}
static void codex_meta(const char *path, RollMeta *m) {
  FILE *f = fopen(path, "r");
  if (!f) return;
  char *buf = g_malloc(96 * 1024);
  size_t n = fread(buf, 1, 96 * 1024 - 1, f); buf[n] = 0;
  fclose(f);
  char *nl = strchr(buf, '\n'); if (nl) *nl = 0;
  char *c = strstr(buf, "\"cwd\":\"");
  if (c) { c += 7; char *q = strchr(c, '"'); if (q) g_strlcpy(m->cwd, c, MIN(sizeof m->cwd, (size_t)(q - c + 1))); }
  g_free(buf);
  if (!m->started) { struct stat st; if (!stat(path, &st)) m->started = st.st_ctime; }
}
static void scan_codex_dir(const char *dir) {
  GDir *d = g_dir_open(dir, 0, NULL);
  const char *e;
  gint64 now = now_s();
  while (d && (e = g_dir_read_name(d)) && M.nsess < MAXSESS) {
    if (!g_str_has_prefix(e, "rollout-") || !g_str_has_suffix(e, ".jsonl")) continue;
    char *p = g_build_filename(dir, e, NULL);
    struct stat st;
    if (stat(p, &st) || now - st.st_mtime > 20 * 60) { g_free(p); continue; }
    AState s0 = codex_tail_state(p);
    /* an idle/finished thread stays listed for 5 minutes; an open turn for up to 20 */
    if ((s0 == S_DONE || s0 == S_IDLE || s0 == S_UNKNOWN) && now - st.st_mtime > 5 * 60) { g_free(p); continue; }
    RollMeta *m = g_hash_table_lookup(roll_meta, p);
    if (!m) {
      m = g_new0(RollMeta, 1);
      int y, mo, da, h, mi, se;   /* rollout-YYYY-MM-DDTHH-MM-SS-… (local time) */
      if (sscanf(e, "rollout-%d-%d-%dT%d-%d-%d", &y, &mo, &da, &h, &mi, &se) == 6) {
        GDateTime *dt = g_date_time_new_local(y, mo, da, h, mi, se);
        if (dt) { m->started = g_date_time_to_unix(dt); g_date_time_unref(dt); }
      }
      codex_meta(p, m);
      g_hash_table_insert(roll_meta, g_strdup(p), m);
    }
    Session *s = &M.sess[M.nsess++];
    memset(s, 0, sizeof *s);
    s->kind = AG_CODEX; s->st = s0 == S_UNKNOWN ? S_RUNNING : s0;
    g_strlcpy(s->id, e + 8, sizeof s->id);
    g_strlcpy(s->cwd, m->cwd, sizeof s->cwd);
    proj_of(m->cwd, s->project, sizeof s->project);
    s->started = m->started; s->state_at = st.st_mtime;
    g_strlcpy(s->source, "rollout events", sizeof s->source);
    g_free(p);
  }
  if (d) g_dir_close(d);
}
static void scan_codex(void) {
  GDateTime *now = g_date_time_new_now_local();
  for (int back = 1; back >= 0; back--) {
    GDateTime *dt = g_date_time_add_days(now, -back);
    char *sub = g_date_time_format(dt, "%Y/%m/%d");
    char *dir = g_build_filename(g_get_home_dir(), ".codex", "sessions", sub, NULL);
    scan_codex_dir(dir);
    g_free(dir); g_free(sub); g_date_time_unref(dt);
  }
  g_date_time_unref(now);
}

/* ------------------------------------------------------------------ Codex TUI pids + Antigravity processes */
static void scan_procs(void) {
  DIR *pd = opendir("/proc"); struct dirent *de;
  while (pd && (de = readdir(pd)) && M.nsess < MAXSESS) {
    int pid = atoi(de->d_name); if (pid <= 0) continue;
    char p[64]; g_snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    gsize n; char *cl = NULL;
    if (!g_file_get_contents(p, &cl, &n, NULL) || !n) { g_free(cl); continue; }
    char *base = g_path_get_basename(cl);
    const char *arg1 = strlen(cl) + 1 < n ? cl + strlen(cl) + 1 : "";
    int kind = -1;
    if ((!strcmp(base, "agy") || !strcmp(base, "antigravity")) && strcmp(arg1, "usage") && arg1[0] != '-') kind = AG_AGY;
    else if (!strcmp(base, "codex") && !arg1[0]) kind = AG_CODEX;   /* interactive TUI without a rollout yet */
    g_free(base); g_free(cl);
    if (kind < 0) continue;
    g_snprintf(p, sizeof p, "/proc/%d/cwd", pid);
    char *cwd = g_file_read_link(p, NULL);
    if (kind == AG_CODEX) {   /* already represented by an active rollout in the same directory */
      gboolean dup = FALSE;
      for (int i = 0; i < M.nsess && !dup; i++) if (M.sess[i].kind == AG_CODEX && cwd && !strcmp(M.sess[i].cwd, cwd)) { M.sess[i].pid = pid; dup = TRUE; }
      if (dup) { g_free(cwd); continue; }
    }
    int pp = ppid_of(pid);   /* child processes of the same agent are one session */
    gboolean child = FALSE;
    for (int i = 0; i < M.nsess && !child; i++) if (M.sess[i].pid == pp && M.sess[i].kind == (AgentKind)kind) child = TRUE;
    if (child) { g_free(cwd); continue; }
    Session *s = &M.sess[M.nsess++];
    memset(s, 0, sizeof *s);
    s->kind = kind; s->pid = pid; s->st = S_RUNNING;
    g_snprintf(s->id, sizeof s->id, "pid-%d", pid);
    g_strlcpy(s->cwd, cwd ? cwd : "", sizeof s->cwd);
    proj_of(s->cwd, s->project, sizeof s->project);
    s->started = proc_start(pid); s->state_at = s->started;
    g_strlcpy(s->source, "process only", sizeof s->source);
    g_free(cwd);
  }
  if (pd) closedir(pd);
}

/* ------------------------------------------------------------------ notifications (org.freedesktop.Notifications) */
void md_notify(const char *key, const char *title, const char *body) {
  static GHashTable *ids;
  if (!ids) ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(md_app));
  if (!bus) return;
  guint32 rid = GPOINTER_TO_UINT(g_hash_table_lookup(ids, key));
  GVariantBuilder hints; g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("monodesk"));
  GVariant *r = g_dbus_connection_call_sync(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
      "org.freedesktop.Notifications", "Notify",
      g_variant_new("(susssasa{sv}i)", "MONO", rid, "", title, body, NULL, &hints, 8000),
      G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 1000, NULL, NULL);
  if (r) { guint32 id; g_variant_get(r, "(u)", &id); g_hash_table_insert(ids, g_strdup(key), GUINT_TO_POINTER(id)); g_variant_unref(r); }
}
static void notify_transitions(void) {
  GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
  for (int i = 0; i < M.nsess; i++) {
    Session *s = &M.sess[i];
    char key[96]; g_snprintf(key, sizeof key, "%d:%s", s->kind, s->id);
    g_hash_table_add(seen, g_strdup(key));
    int prev = GPOINTER_TO_INT(g_hash_table_lookup(notified, key)) - 1;
    if (prev == (int)s->st) continue;
    g_hash_table_insert(notified, g_strdup(key), GINT_TO_POINTER(s->st + 1));
    if (first_scan || !cfg.notify_on || prev < 0) continue;
    char body[160]; g_snprintf(body, sizeof body, "%s · %s", agent_name(s->kind), s->project);
    if (s->st == S_WAITING && cfg.notify_approval) md_notify(key, "Agent needs approval", body);
    else if (s->st == S_DONE && cfg.notify_done && (state_active(prev) || prev == S_WAITING)) md_notify(key, "Agent task completed", body);
    else if (s->st == S_ERROR && cfg.notify_error) md_notify(key, "Agent error", body);
  }
  /* forget ended sessions */
  GHashTableIter it; gpointer k;
  g_hash_table_iter_init(&it, notified);
  while (g_hash_table_iter_next(&it, &k, NULL)) if (!g_hash_table_contains(seen, k)) g_hash_table_iter_remove(&it);
  GHashTableIter i2; g_hash_table_iter_init(&i2, seen);
  while (g_hash_table_iter_next(&i2, &k, NULL)) g_free(k);
  g_hash_table_destroy(seen);
  first_scan = FALSE;
}

/* ------------------------------------------------------------------ scan */
static int cmp_sess(const void *a, const void *b) {
  const Session *x = a, *y = b;
  int px = x->st == S_WAITING ? 0 : state_active(x->st) ? 1 : 2, py = y->st == S_WAITING ? 0 : state_active(y->st) ? 1 : 2;
  if (px != py) return px - py;
  if (x->kind != y->kind) return x->kind - y->kind;
  return (x->started > y->started) - (x->started < y->started);
}
void agents_scan(void) {
  Session old[MAXSESS]; int nold = M.nsess;
  memcpy(old, M.sess, sizeof old);
  M.nsess = 0;
  scan_claude();
  scan_codex();
  scan_procs();
  qsort(M.sess, M.nsess, sizeof M.sess[0], cmp_sess);
  notify_transitions();
  gboolean changed = nold != M.nsess;
  for (int i = 0; !changed && i < M.nsess; i++)
    changed = old[i].st != M.sess[i].st || strcmp(old[i].id, M.sess[i].id) || strcmp(old[i].project, M.sess[i].project);
  if (changed) { board_data_changed(DATA_AGENTS); agents_panel_update(); }
}
static gboolean debounce_cb(gpointer u) { (void)u; debounce_src = 0; agents_scan(); return G_SOURCE_REMOVE; }
static void on_dir(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer u) {
  (void)m; (void)f; (void)o; (void)ev; (void)u;
  if (!debounce_src) debounce_src = g_timeout_add(250, debounce_cb, NULL);
}
static gboolean scan_tick(gpointer u) { (void)u; agents_scan(); return G_SOURCE_CONTINUE; }

/* ------------------------------------------------------------------ launch + focus */
void agent_launch(AgentKind k, const char *dir) {
  md_spawn_in_dir(dir && *dir ? dir : g_get_home_dir(), k == AG_CLAUDE ? cfg.cmd_claude : k == AG_CODEX ? cfg.cmd_codex : cfg.cmd_agy);
}
static Atom A(Display *d, const char *n) { return XInternAtom(d, n, False); }
static Window window_for_pid_chain(int pid) {
  Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
  Atom rt; int rf; unsigned long n = 0, after; unsigned char *data = NULL;
  if (XGetWindowProperty(d, DefaultRootWindow(d), A(d, "_NET_CLIENT_LIST"), 0, 4096, False, XA_WINDOW, &rt, &rf, &n, &after, &data) != Success) return 0;
  Window *list = (Window *)data, found = 0;
  gdk_x11_display_error_trap_push(gdk_display_get_default());
  for (int depth = 0; pid > 1 && depth < 12 && !found; depth++, pid = ppid_of(pid)) {
    for (unsigned long i = 0; i < n && !found; i++) {
      unsigned char *pp = NULL; unsigned long k;
      if (XGetWindowProperty(d, list[i], A(d, "_NET_WM_PID"), 0, 1, False, XA_CARDINAL, &rt, &rf, &k, &after, &pp) == Success && pp && k) {
        if ((int)((long *)pp)[0] == pid) found = list[i];
      }
      if (pp) XFree(pp);
    }
  }
  gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
  if (data) XFree(data);
  return found;
}
static void activate_window(Window w) {
  Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
  XEvent e = {0};
  e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.message_type = A(d, "_NET_ACTIVE_WINDOW");
  e.xclient.format = 32; e.xclient.data.l[0] = 2; e.xclient.data.l[1] = CurrentTime;
  XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
  XFlush(d);
}
gboolean agent_focus(const Session *s) {
  int pid = s->pid;
  if (s->tmux[0]) {   /* "session:@window.%pane" → select the pane, then raise the terminal of an attached client */
    char sess[32] = "", winp[32] = "", pane[32] = "";
    sscanf(s->tmux, "%31[^:]:%31[^.].%31s", sess, winp, pane);
    if (winp[0]) { const char *a1[] = {"tmux", "select-window", "-t", winp, NULL}; md_spawn_argv(NULL, a1); }
    if (pane[0]) { const char *a2[] = {"tmux", "select-pane", "-t", pane, NULL}; md_spawn_argv(NULL, a2); }
    char *out = NULL;
    char *argv[] = {"tmux", "list-clients", "-F", "#{client_pid} #{client_session}", NULL};
    if (g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL) && out) {
      int cp; char cs[64];
      for (char *l = out; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (sscanf(l, "%d %63s", &cp, cs) == 2) { pid = cp; if (!strcmp(cs, sess)) break; }
    }
    g_free(out);
  }
  if (pid <= 0) return FALSE;
  Window w = window_for_pid_chain(pid);
  if (!w) return FALSE;
  activate_window(w);
  return TRUE;
}

/* ------------------------------------------------------------------ panel approval indicator (only while needed) */
static Surf *ind;
static void ind_draw(Surf *s, cairo_t *cr) {
  int n = agents_waiting();
  char b[48]; g_snprintf(b, sizeof b, "%d APPROVAL", n);
  gboolean hv = hot(1, 0);
  fill(cr, 0, 0, s->w, s->h - 1, cfg.bg, 1);
  box(cr, 0, -1, s->w, s->h, hv ? cfg.sec : gray(0x1e), 1);
  state_glyph(cr, 12, s->h / 2.0, 3.5, S_WAITING, 1);
  text_sp(cr, 22, 7, MONO, 7.5, W_M, cfg.emph, 1, b, AL_L, 0.6);
  hit(0, 0, s->w, s->h, 1, 0);
}
static void ind_act(Surf *s, int kind, int idx, int button, guint32 t) {
  (void)s; (void)kind; (void)idx; (void)button; (void)t;
  for (int i = 0; i < M.nsess; i++) if (M.sess[i].st == S_WAITING) { agent_focus(&M.sess[i]); break; }
}
void agents_panel_update(void) {
  int n = agents_waiting();
  if (!n || !cfg.panel_indicator) { if (ind) surf_show(ind, FALSE); return; }
  if (!ind) ind = surf_popup("monodesk-approval", ind_draw, ind_act);
  GdkRectangle sc = md_screen();
  int w = 104;
  surf_place(ind, sc.x + sc.width - cfg.panel_indicator_right - (int)(w * cfg.scale), sc.y, w, cfg.panel_height);
  surf_show(ind, TRUE);
  surf_redraw(ind);
}

void agents_init(void) {
  notified = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  roll_meta = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  sess_dir = g_build_filename(g_get_home_dir(), ".claude", "sessions", NULL);
  hook_dir = g_build_filename(g_get_user_cache_dir(), "monodesk", "agents", NULL);
  g_mkdir_with_parents(hook_dir, 0700);
  GFile *f = g_file_new_for_path(sess_dir);
  mon_sess = g_file_monitor_directory(f, G_FILE_MONITOR_NONE, NULL, NULL);
  if (mon_sess) g_signal_connect(mon_sess, "changed", G_CALLBACK(on_dir), NULL);
  g_object_unref(f);
  f = g_file_new_for_path(hook_dir);
  mon_hook = g_file_monitor_directory(f, G_FILE_MONITOR_NONE, NULL, NULL);
  if (mon_hook) g_signal_connect(mon_hook, "changed", G_CALLBACK(on_dir), NULL);
  g_object_unref(f);
  agents_scan();
  /* Codex rollouts and agent processes have no event source: a cheap 5 s scan (~2 ms), also while hidden,
   * so approval and completion notifications still arrive */
  scan_src = g_timeout_add_seconds(5, scan_tick, NULL);
}
