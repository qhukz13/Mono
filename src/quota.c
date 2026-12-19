/* monodesk — AI agent quota widget (Claude Code, OpenAI Codex, Google Antigravity).
 *
 * Data sources (all read-only, zero model tokens; same sources QUANTA uses):
 *   Claude      — rate_limits object captured by the Claude Code status line command
 *                 (official statusline stdin: five_hour/seven_day used_percentage + resets_at)
 *   Codex       — `codex app-server` JSON-RPC `account/rateLimits/read`
 *   Antigravity — `agy usage --json`
 * The external commands run only on refresh (default every 4 min, staggered), never concurrently,
 * with exponential back-off after failures. Countdowns are recomputed locally once a minute. */
#include "md.h"
#include <json-glib/json-glib.h>
#include <string.h>
#include <math.h>

#define MAXW 8
typedef struct { char label[40]; char group[40]; double remaining; gint64 resets_at; int minutes; } QWin;

enum { ST_NEVER, ST_OK, ST_ERROR };
typedef struct {
  const char *id, *name, *logo;
  QWin win[MAXW]; int nwin;
  gint64 updated;         /* unix s of last successful reading */
  int status;
  char err[200];
  char account[64];
  int fails;
  gint64 next_try;        /* monotonic s */
  gboolean busy;
  cairo_surface_t *mask;
} Provider;

static Provider P[3] = {
  {.id = "claude", .name = "Claude Code", .logo = "claude"},
  {.id = "codex", .name = "OpenAI Codex", .logo = "openai"},
  {.id = "agy", .name = "Google Antigravity", .logo = "antigravity"},
};

static GtkWidget *win, *pop;
static int W, H = 74;
static int hover = -1, pop_for = -1;
static gboolean pinned, active;
static guint tick_src, hover_src;
static GFileMonitor *claude_mon;

GtkWidget *quota_window(void) { return win; }

/* ------------------------------------------------------------------ helpers */
static gint64 now_s(void) { return g_get_real_time() / G_USEC_PER_SEC; }
static gint64 mono_s(void) { return g_get_monotonic_time() / G_USEC_PER_SEC; }

static void fmt_left(gint64 secs, char *buf, size_t n) {
  if (secs <= 0) { g_strlcpy(buf, "now", n); return; }
  gint64 m = (secs + 59) / 60, h = m / 60, d = h / 24;
  if (d >= 1) g_snprintf(buf, n, "%" G_GINT64_FORMAT "d %02" G_GINT64_FORMAT "h", d, h % 24);
  else if (h >= 1) g_snprintf(buf, n, "%" G_GINT64_FORMAT "h %02" G_GINT64_FORMAT "m", h, m % 60);
  else g_snprintf(buf, n, "%" G_GINT64_FORMAT "m", m);
}
static const char *short_label(const QWin *w) {
  if (w->minutes == 300) return "5h";
  if (w->minutes == 10080) return "7d";
  if (w->minutes == 1440) return "1d";
  return "";
}

/* A window is usable when it has a value and its reset has not passed (after reset the old value is void). */
static gboolean win_valid(const QWin *w) {
  return w->remaining >= 0 && !(w->resets_at > 0 && w->resets_at <= now_s());
}

static gboolean stale(const Provider *p) {
  return p->status != ST_NEVER && p->updated > 0 && now_s() - p->updated > cfg.quota_stale_s;
}

/* Selection for the compact view: "tightest" (lowest remaining), "5h" or "weekly". */
static const QWin *primary(const Provider *p) {
  const QWin *best = NULL;
  for (int i = 0; i < p->nwin; i++) {
    const QWin *w = &p->win[i];
    if (!win_valid(w)) continue;
    if (cfg.agy_group[0] && p == &P[2] && !strstr(w->group, cfg.agy_group)) continue;
    if (!strcmp(cfg.quota_window, "5h") && w->minutes == 300) return w;
    if (!strcmp(cfg.quota_window, "weekly") && w->minutes == 10080) return w;
    if (!best || w->remaining < best->remaining) best = w;
  }
  return best;
}

/* ------------------------------------------------------------------ cache */
static char *cache_path(void) { return g_build_filename(g_get_user_cache_dir(), "monodesk", "quota.json", NULL); }

static void cache_save(void) {
  JsonBuilder *b = json_builder_new();
  json_builder_begin_object(b);
  for (int i = 1; i < 3; i++) {  /* claude is re-read from its own capture file */
    Provider *p = &P[i];
    if (p->status != ST_OK && !p->updated) continue;
    json_builder_set_member_name(b, p->id);
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "updated"); json_builder_add_int_value(b, p->updated);
    json_builder_set_member_name(b, "account"); json_builder_add_string_value(b, p->account);
    json_builder_set_member_name(b, "windows");
    json_builder_begin_array(b);
    for (int j = 0; j < p->nwin; j++) {
      json_builder_begin_object(b);
      json_builder_set_member_name(b, "label"); json_builder_add_string_value(b, p->win[j].label);
      json_builder_set_member_name(b, "group"); json_builder_add_string_value(b, p->win[j].group);
      json_builder_set_member_name(b, "remaining"); json_builder_add_double_value(b, p->win[j].remaining);
      json_builder_set_member_name(b, "resets_at"); json_builder_add_int_value(b, p->win[j].resets_at);
      json_builder_set_member_name(b, "minutes"); json_builder_add_int_value(b, p->win[j].minutes);
      json_builder_end_object(b);
    }
    json_builder_end_array(b);
    json_builder_end_object(b);
  }
  json_builder_end_object(b);
  JsonGenerator *g = json_generator_new();
  JsonNode *root = json_builder_get_root(b);
  json_generator_set_root(g, root);
  char *txt = json_generator_to_data(g, NULL);
  char *path = cache_path();
  char *dir = g_path_get_dirname(path);
  g_mkdir_with_parents(dir, 0700);
  g_file_set_contents_full(path, txt, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_free(dir); g_free(path); g_free(txt);
  json_node_unref(root); g_object_unref(g); g_object_unref(b);
}

static void cache_load(void) {
  char *path = cache_path();
  JsonParser *ps = json_parser_new();
  if (json_parser_load_from_file(ps, path, NULL)) {
    JsonObject *o = json_node_get_object(json_parser_get_root(ps));
    for (int i = 1; o && i < 3; i++) {
      if (!json_object_has_member(o, P[i].id)) continue;
      JsonObject *po = json_object_get_object_member(o, P[i].id);
      P[i].updated = json_object_get_int_member_with_default(po, "updated", 0);
      g_strlcpy(P[i].account, json_object_get_string_member_with_default(po, "account", ""), sizeof P[i].account);
      JsonArray *a = json_object_get_array_member(po, "windows");
      P[i].nwin = 0;
      for (guint j = 0; a && j < json_array_get_length(a) && P[i].nwin < MAXW; j++) {
        JsonObject *w = json_array_get_object_element(a, j);
        QWin *q = &P[i].win[P[i].nwin++];
        g_strlcpy(q->label, json_object_get_string_member_with_default(w, "label", ""), sizeof q->label);
        g_strlcpy(q->group, json_object_get_string_member_with_default(w, "group", ""), sizeof q->group);
        q->remaining = json_object_get_double_member_with_default(w, "remaining", -1);
        q->resets_at = json_object_get_int_member_with_default(w, "resets_at", 0);
        q->minutes = json_object_get_int_member_with_default(w, "minutes", 0);
      }
      P[i].status = ST_OK;
      g_strlcpy(P[i].err, "Showing cached values until the next refresh.", sizeof P[i].err);
    }
  }
  g_object_unref(ps);
  g_free(path);
}

/* ------------------------------------------------------------------ result handling */
static void redraw(void) { if (win) gtk_widget_queue_draw(win); if (pop && gtk_widget_get_visible(pop)) gtk_widget_queue_draw(pop); }

static void finish(Provider *p, gboolean ok, const char *err) {
  p->busy = FALSE;
  if (ok) {
    p->status = ST_OK; p->fails = 0; p->updated = now_s(); p->err[0] = 0;
    p->next_try = mono_s() + cfg.quota_refresh_s;
    cache_save();
  } else {
    p->fails++;
    if (p->updated == 0) p->status = ST_ERROR;
    g_strlcpy(p->err, err ? err : "unknown error", sizeof p->err);
    int back = MIN(cfg.quota_refresh_s * (1 << MIN(p->fails, 3)), 1800);
    p->next_try = mono_s() + back;
    md_log("quota %s failed (%d): %s; retry in %ds", p->id, p->fails, p->err, back);
  }
  redraw();
}

/* ---- Antigravity */
static double jnum(JsonObject *o, const char *k, double def) {
  if (!o || !json_object_has_member(o, k)) return def;
  JsonNode *n = json_object_get_member(o, k);
  if (JSON_NODE_HOLDS_VALUE(n) && (json_node_get_value_type(n) == G_TYPE_DOUBLE || json_node_get_value_type(n) == G_TYPE_INT64))
    return json_node_get_double(n);
  return def;
}
static gint64 iso_s(const char *s) {
  if (!s || !*s) return 0;
  GDateTime *d = g_date_time_new_from_iso8601(s, NULL);
  if (!d) return 0;
  gint64 r = g_date_time_to_unix(d);
  g_date_time_unref(d);
  return r;
}

static void agy_done(GObject *src, GAsyncResult *res, gpointer u) {
  (void)u;
  Provider *p = &P[2];
  char *out = NULL;
  GError *e = NULL;
  if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, &out, NULL, &e)) {
    finish(p, FALSE, e->message); g_error_free(e); g_object_unref(src); return;
  }
  JsonParser *ps = json_parser_new();
  gboolean ok = FALSE;
  if (out && json_parser_load_from_data(ps, out, -1, NULL)) {
    JsonObject *root = json_node_get_object(json_parser_get_root(ps));
    JsonObject *cmd = root && json_object_has_member(root, "command") ? json_object_get_object_member(root, "command") : NULL;
    JsonObject *data = cmd && json_object_has_member(cmd, "data") ? json_object_get_object_member(cmd, "data") : NULL;
    JsonArray *groups = data && json_object_has_member(data, "groups") ? json_object_get_array_member(data, "groups") : NULL;
    p->nwin = 0;
    for (guint i = 0; groups && i < json_array_get_length(groups); i++) {
      JsonObject *g = json_array_get_object_element(groups, i);
      const char *gname = json_object_get_string_member_with_default(g, "name", "");
      JsonArray *bk = json_object_get_array_member(g, "buckets");
      for (guint j = 0; bk && j < json_array_get_length(bk) && p->nwin < MAXW; j++) {
        JsonObject *b = json_array_get_object_element(bk, j);
        QWin *q = &p->win[p->nwin++];
        double frac = jnum(b, "remaining_fraction", jnum(b, "remainingFraction", -1));
        double pct = jnum(b, "remaining_percent", jnum(b, "remainingPercent", -1));
        q->remaining = pct >= 0 ? pct : (frac >= 0 ? frac * 100.0 : -1);
        const char *wname = json_object_get_string_member_with_default(b, "window", "");
        q->minutes = strstr(wname, "week") ? 10080 : (!strcmp(wname, "5h") ? 300 : 0);
        g_strlcpy(q->group, gname, sizeof q->group);
        g_snprintf(q->label, sizeof q->label, "%s", q->minutes == 10080 ? "Weekly" : q->minutes == 300 ? "5 hour" : wname);
        const char *rt = json_object_get_string_member_with_default(b, "reset_time",
                          json_object_get_string_member_with_default(b, "resets_at", ""));
        q->resets_at = iso_s(rt);
      }
    }
    ok = p->nwin > 0;
    g_strlcpy(p->account, "Antigravity", sizeof p->account);
  }
  g_object_unref(ps);
  finish(p, ok, ok ? NULL : "agy usage returned no quota groups (signed out?)");
  g_free(out);
  g_object_unref(src);
}

static gboolean cancel_cb(gpointer c) { g_cancellable_cancel(c); return G_SOURCE_REMOVE; }

static void agy_fetch(void) {
  Provider *p = &P[2];
  GError *e = NULL;
  GSubprocess *sp = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &e,
                                     cfg.cmd_agy, "usage", "--json", NULL);
  if (!sp) { finish(p, FALSE, e->message); g_error_free(e); return; }
  p->busy = TRUE;
  GCancellable *c = g_cancellable_new();
  g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 30, cancel_cb, c, g_object_unref);
  g_subprocess_communicate_utf8_async(sp, NULL, c, agy_done, NULL);
}

/* ---- Codex app-server (JSON-RPC over stdio) */
typedef struct { GSubprocess *sp; GDataInputStream *in; GOutputStream *out; guint timeout; gboolean done; } CodexRPC;

static void codex_close(CodexRPC *r) {
  if (r->timeout) g_source_remove(r->timeout);
  r->timeout = 0;
  g_output_stream_close(r->out, NULL, NULL);
  g_subprocess_send_signal(r->sp, SIGTERM);
  g_subprocess_wait_async(r->sp, NULL, NULL, NULL);
  g_object_unref(r->in); g_object_unref(r->sp);
  g_free(r);
}
static gboolean codex_timeout(gpointer u) {
  CodexRPC *r = u;
  r->timeout = 0;
  if (!r->done) { r->done = TRUE; finish(&P[1], FALSE, "codex app-server timed out"); }
  g_subprocess_force_exit(r->sp);
  return G_SOURCE_REMOVE;
}
static void codex_send(CodexRPC *r, const char *json) {
  g_output_stream_write_all(r->out, json, strlen(json), NULL, NULL, NULL);
  g_output_stream_write_all(r->out, "\n", 1, NULL, NULL, NULL);
  g_output_stream_flush(r->out, NULL, NULL);
}
static void parse_codex_window(JsonObject *rl, const char *key, const char *label) {
  Provider *p = &P[1];
  if (!rl || !json_object_has_member(rl, key) || JSON_NODE_HOLDS_NULL(json_object_get_member(rl, key))) return;
  JsonObject *w = json_object_get_object_member(rl, key);
  QWin *q = &p->win[p->nwin++];
  double used = jnum(w, "usedPercent", -1);
  q->remaining = used >= 0 ? MAX(0.0, 100.0 - used) : -1;   /* API reports USED percent */
  q->minutes = (int)jnum(w, "windowDurationMins", 0);
  q->resets_at = (gint64)jnum(w, "resetsAt", 0);
  q->group[0] = 0;
  g_strlcpy(q->label, q->minutes == 300 ? "5 hour" : q->minutes == 10080 ? "Weekly" : label, sizeof q->label);
}
static void codex_line(GObject *src, GAsyncResult *res, gpointer u) {
  CodexRPC *r = u;
  GError *e = NULL;
  gsize n;
  char *line = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(src), res, &n, &e);
  if (!line) {
    if (!r->done) { r->done = TRUE; finish(&P[1], FALSE, e ? e->message : "codex app-server closed the pipe"); }
    if (e) g_error_free(e);
    codex_close(r);
    return;
  }
  JsonParser *ps = json_parser_new();
  if (json_parser_load_from_data(ps, line, -1, NULL) && JSON_NODE_HOLDS_OBJECT(json_parser_get_root(ps))) {
    JsonObject *m = json_node_get_object(json_parser_get_root(ps));
    gint64 id = json_object_has_member(m, "id") ? json_object_get_int_member(m, "id") : -1;
    if (id == 1) {
      codex_send(r, "{\"method\":\"initialized\",\"params\":{}}");
      codex_send(r, "{\"id\":2,\"method\":\"account/rateLimits/read\",\"params\":{}}");
    } else if (id == 2) {
      r->done = TRUE;
      Provider *p = &P[1];
      JsonObject *res2 = json_object_has_member(m, "result") ? json_object_get_object_member(m, "result") : NULL;
      JsonObject *rl = res2 && json_object_has_member(res2, "rateLimits") ? json_object_get_object_member(res2, "rateLimits") : NULL;
      p->nwin = 0;
      parse_codex_window(rl, "primary", "Primary");
      parse_codex_window(rl, "secondary", "Secondary");
      if (rl && json_object_has_member(rl, "planType") && !JSON_NODE_HOLDS_NULL(json_object_get_member(rl, "planType")))
        g_snprintf(p->account, sizeof p->account, "ChatGPT %s", json_object_get_string_member(rl, "planType"));
      if (p->nwin) finish(p, TRUE, NULL);
      else {
        JsonObject *er = json_object_has_member(m, "error") ? json_object_get_object_member(m, "error") : NULL;
        finish(p, FALSE, er ? json_object_get_string_member_with_default(er, "message", "rate limits unavailable") : "rate limits unavailable (signed out?)");
      }
      g_object_unref(ps); g_free(line);
      codex_close(r);
      return;
    }
  }
  g_object_unref(ps);
  g_free(line);
  g_data_input_stream_read_line_async(r->in, G_PRIORITY_DEFAULT, NULL, codex_line, r);
}

static void codex_fetch(void) {
  Provider *p = &P[1];
  GError *e = NULL;
  GSubprocess *sp = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                                     &e, cfg.cmd_codex, "app-server", NULL);
  if (!sp) { finish(p, FALSE, e->message); g_error_free(e); return; }
  p->busy = TRUE;
  CodexRPC *r = g_new0(CodexRPC, 1);
  r->sp = sp;
  r->out = g_subprocess_get_stdin_pipe(sp);
  r->in = g_data_input_stream_new(g_subprocess_get_stdout_pipe(sp));
  g_buffered_input_stream_set_buffer_size(G_BUFFERED_INPUT_STREAM(r->in), 64 * 1024);
  r->timeout = g_timeout_add_seconds(25, codex_timeout, r);
  codex_send(r, "{\"id\":1,\"method\":\"initialize\",\"params\":{\"clientInfo\":{\"name\":\"monodesk\",\"version\":\"1.0\"}}}");
  g_data_input_stream_read_line_async(r->in, G_PRIORITY_DEFAULT, NULL, codex_line, r);
}

/* ---- Claude: passive capture written by the status line hook */
static void claude_read(void) {
  Provider *p = &P[0];
  JsonParser *ps = json_parser_new();
  if (!json_parser_load_from_file(ps, cfg.claude_capture, NULL)) {
    g_object_unref(ps);
    if (!p->updated) {
      p->status = ST_ERROR;
      g_strlcpy(p->err, "no status-line capture yet; open Claude Code once", sizeof p->err);
    }
    redraw();
    return;
  }
  JsonObject *o = json_node_get_object(json_parser_get_root(ps));
  gint64 cap = o ? (gint64)jnum(o, "captured_at", 0) : 0;
  JsonObject *rl = o && json_object_has_member(o, "rate_limits") ? json_object_get_object_member(o, "rate_limits") : NULL;
  static const struct { const char *k, *label; int min; } keys[] = {
    {"five_hour", "5 hour", 300}, {"seven_day", "Weekly", 10080},
    {"seven_day_opus", "Weekly · Opus", 10080}, {"seven_day_sonnet", "Weekly · Sonnet", 10080}};
  p->nwin = 0;
  for (guint i = 0; rl && i < G_N_ELEMENTS(keys); i++) {
    if (!json_object_has_member(rl, keys[i].k) || JSON_NODE_HOLDS_NULL(json_object_get_member(rl, keys[i].k))) continue;
    JsonObject *w = json_object_get_object_member(rl, keys[i].k);
    double used = jnum(w, "used_percentage", -1);
    QWin *q = &p->win[p->nwin++];
    q->remaining = used >= 0 ? MAX(0.0, 100.0 - used) : -1;   /* status line reports USED percent */
    q->resets_at = (gint64)jnum(w, "resets_at", 0);
    if (q->resets_at > 100000000000LL) q->resets_at /= 1000;
    q->minutes = keys[i].min;
    q->group[0] = 0;
    g_strlcpy(q->label, keys[i].label, sizeof q->label);
  }
  if (p->nwin && cap > 0) {
    p->status = ST_OK; p->updated = cap; p->err[0] = 0;
    g_strlcpy(p->account, "Claude subscription", sizeof p->account);
  } else if (!p->updated) {
    p->status = ST_ERROR;
    g_strlcpy(p->err, "capture has no rate_limits (API-key sessions do not report them)", sizeof p->err);
  }
  g_object_unref(ps);
  redraw();
}
static void on_claude_file(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer u) {
  (void)m; (void)f; (void)o; (void)u;
  if (ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || ev == G_FILE_MONITOR_EVENT_CREATED || ev == G_FILE_MONITOR_EVENT_RENAMED || ev == G_FILE_MONITOR_EVENT_MOVED_IN)
    claude_read();
}

/* ------------------------------------------------------------------ scheduler (one external command at a time) */
static gboolean tick(gpointer u) {
  (void)u;
  /* lazy: external commands run only while someone can actually see the widget */
  if (active && !md_obscured && !P[1].busy && !P[2].busy) {
    gint64 t = mono_s();
    if (t >= P[1].next_try) codex_fetch();
    else if (t >= P[2].next_try) agy_fetch();
  }
  redraw();   /* countdowns are minute-granular */
  return G_SOURCE_CONTINUE;
}
/* desktop became visible again: refresh whatever is due right away */
void quota_wake(void) { if (active && !md_obscured) tick(NULL); }

void quota_refresh_now(void) {
  gint64 t = mono_s();
  P[1].next_try = t; P[2].next_try = t + 1; P[1].fails = P[2].fails = 0;
  claude_read();
  tick(NULL);
}

/* ------------------------------------------------------------------ drawing */
static void draw_bar(cairo_t *cr, double x, double y, double w, double rem, MdRGB on) {
  /* segmented, dither-like indicator: 3px cells, 1px gaps, 2px high */
  int cells = (int)((w + 1) / 4);
  int lit = rem < 0 ? 0 : (int)lround(rem / 100.0 * cells);
  for (int i = 0; i < cells; i++) {
    if (i < lit) md_set_rgb(cr, on, 0.95); else md_set_rgb(cr, cfg.active, 1);
    cairo_rectangle(cr, x + i * 4, y, 3, 2);
    cairo_fill(cr);
  }
}

static gboolean draw_widget(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)w; (void)u;
  cairo_save(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(cr, 0, 0, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
  double cw = W / 3.0;
  for (int i = 0; i < 3; i++) {
    Provider *p = &P[i];
    double cx = cw * i + cw / 2;
    gboolean hv = hover == i;
    /* logo */
    if (!p->mask) p->mask = md_logo_mask(p->logo, 15);
    if (p->mask) {
      md_set_rgb(cr, hv ? cfg.emph : cfg.icon, 1);
      cairo_mask_surface(cr, p->mask, cx - 7.5, 2);
    }
    const QWin *q = primary(p);
    gboolean st = stale(p);
    char buf[64];
    /* value */
    PangoLayout *l;
    int tw, th;
    if (q) {
      gboolean low = q->remaining <= 15;
      g_snprintf(buf, sizeof buf, "%d", (int)floor(q->remaining + 0.5));
      l = md_layout(cr, cfg.font_mono, cfg.fs_value, low ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_MEDIUM, buf);
      md_text_size(l, &tw, &th);
      PangoLayout *pl = md_layout(cr, cfg.font_mono, cfg.fs_small, PANGO_WEIGHT_NORMAL, "%");
      int pw, ph; md_text_size(pl, &pw, &ph);
      double x0 = cx - (tw + pw + 1) / 2.0;
      md_set_rgb(cr, st ? cfg.secondary : (low ? cfg.emph : cfg.text), 1);
      cairo_move_to(cr, x0, 24); pango_cairo_show_layout(cr, l);
      PangoLayoutIter *it = pango_layout_get_iter(l);
      int base = pango_layout_iter_get_baseline(it) / PANGO_SCALE; pango_layout_iter_free(it);
      it = pango_layout_get_iter(pl);
      int pbase = pango_layout_iter_get_baseline(it) / PANGO_SCALE; pango_layout_iter_free(it);
      md_set_rgb(cr, cfg.secondary, 1);
      cairo_move_to(cr, x0 + tw + 1, 24 + base - pbase); pango_cairo_show_layout(cr, pl);
      g_object_unref(pl); g_object_unref(l);
    } else {
      l = md_layout(cr, cfg.font_mono, cfg.fs_value, PANGO_WEIGHT_NORMAL, "—");
      md_text_size(l, &tw, &th);
      md_set_rgb(cr, cfg.inactive, 1);
      cairo_move_to(cr, cx - tw / 2.0, 24); pango_cairo_show_layout(cr, l);
      g_object_unref(l);
    }
    /* indicator */
    double bw = 56;
    draw_bar(cr, cx - bw / 2, 48, bw, q ? q->remaining : -1, st ? cfg.secondary : cfg.icon);
    /* countdown */
    if (q && q->resets_at > 0) {
      char left[32]; fmt_left(q->resets_at - now_s(), left, sizeof left);
      g_snprintf(buf, sizeof buf, "%s%s%s", short_label(q), *short_label(q) ? " · " : "", left);
    } else if (q) g_strlcpy(buf, short_label(q), sizeof buf);
    else g_strlcpy(buf, p->busy ? "…" : "", sizeof buf);
    l = md_layout(cr, cfg.font_mono, cfg.fs_small - 0.5, PANGO_WEIGHT_NORMAL, buf);
    md_text_size(l, &tw, &th);
    md_set_rgb(cr, cfg.secondary, 1);
    cairo_move_to(cr, cx - tw / 2.0, 56); pango_cairo_show_layout(cr, l);
    g_object_unref(l);
    if (st) {  /* staleness marker: tiny hollow square after the logo */
      md_set_rgb(cr, cfg.secondary, 1);
      cairo_set_line_width(cr, 1);
      cairo_rectangle(cr, cx + 11.5, 3.5, 3, 3);
      cairo_stroke(cr);
    }
  }
  return TRUE;
}

/* ------------------------------------------------------------------ popover */
static int pop_h = 120;
static const int POP_W = 252;

static void ago(gint64 t, char *b, size_t n) {
  gint64 d = now_s() - t;
  if (d < 60) g_strlcpy(b, "just now", n);
  else if (d < 3600) g_snprintf(b, n, "%" G_GINT64_FORMAT "m ago", d / 60);
  else if (d < 86400) g_snprintf(b, n, "%" G_GINT64_FORMAT "h %02" G_GINT64_FORMAT "m ago", d / 3600, (d % 3600) / 60);
  else g_snprintf(b, n, "%" G_GINT64_FORMAT "d ago", d / 86400);
}

static gboolean draw_pop(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)w; (void)u;
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(cr, 0, 0, 0, 0); cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  if (pop_for < 0) return TRUE;
  Provider *p = &P[pop_for];
  /* surface */
  md_set_rgb(cr, cfg.bg, 0.97);
  cairo_rectangle(cr, 0.5, 0.5, POP_W - 1, pop_h - 1);
  cairo_fill_preserve(cr);
  md_set_rgb(cr, cfg.border, 1); cairo_set_line_width(cr, 1); cairo_stroke(cr);
  int y = 12, tw, th;
  char buf[160];
  PangoLayout *l = md_layout(cr, cfg.font_sans, cfg.fs_title, PANGO_WEIGHT_MEDIUM, p->name);
  md_set_rgb(cr, cfg.text, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
  md_text_size(l, &tw, &th); g_object_unref(l);
  if (p->account[0]) {
    l = md_layout(cr, cfg.font_sans, cfg.fs_small, PANGO_WEIGHT_NORMAL, p->account);
    int aw, ah; md_text_size(l, &aw, &ah);
    md_set_rgb(cr, cfg.secondary, 1); cairo_move_to(cr, POP_W - 14 - aw, y + th - ah - 1); pango_cairo_show_layout(cr, l);
    g_object_unref(l);
  }
  y += th + 10;
  md_set_rgb(cr, cfg.active, 1); cairo_rectangle(cr, 14, y, POP_W - 28, 1); cairo_fill(cr);
  y += 10;
  const char *lastgroup = "";
  for (int i = 0; i < p->nwin; i++) {
    QWin *q = &p->win[i];
    if (q->group[0] && strcmp(q->group, lastgroup)) {
      lastgroup = q->group;
      l = md_layout(cr, cfg.font_sans, cfg.fs_small - 0.5, PANGO_WEIGHT_MEDIUM, q->group);
      md_set_rgb(cr, cfg.inactive, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
      md_text_size(l, &tw, &th); g_object_unref(l);
      y += th + 4;
    }
    l = md_layout(cr, cfg.font_sans, cfg.fs_body, PANGO_WEIGHT_NORMAL, q->label);
    md_set_rgb(cr, cfg.support, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
    md_text_size(l, &tw, &th); g_object_unref(l);
    gboolean v = win_valid(q);
    if (v) g_snprintf(buf, sizeof buf, "%d%% left", (int)floor(q->remaining + 0.5));
    else g_strlcpy(buf, q->remaining < 0 ? "unknown" : "reset passed", sizeof buf);
    l = md_layout(cr, cfg.font_mono, cfg.fs_body - 0.5, PANGO_WEIGHT_MEDIUM, buf);
    int vw, vh; md_text_size(l, &vw, &vh);
    md_set_rgb(cr, v ? cfg.text : cfg.inactive, 1); cairo_move_to(cr, POP_W - 14 - vw, y + (th - vh) / 2); pango_cairo_show_layout(cr, l);
    g_object_unref(l);
    y += th + 4;
    draw_bar(cr, 14, y, POP_W - 28, v ? q->remaining : -1, cfg.icon);
    y += 6;
    if (q->resets_at > 0) {
      char left[32]; fmt_left(q->resets_at - now_s(), left, sizeof left);
      GDateTime *dt = g_date_time_new_from_unix_local(q->resets_at);
      char *at = g_date_time_format(dt, q->resets_at - now_s() > 86400 ? "%a %H:%M" : "%H:%M");
      g_snprintf(buf, sizeof buf, "resets in %s · %s", left, at);
      g_free(at); g_date_time_unref(dt);
      l = md_layout(cr, cfg.font_mono, cfg.fs_small - 0.5, PANGO_WEIGHT_NORMAL, buf);
      md_set_rgb(cr, cfg.secondary, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
      md_text_size(l, &tw, &th); g_object_unref(l);
      y += th;
    }
    y += 9;
  }
  if (!p->nwin) {
    l = md_layout(cr, cfg.font_sans, cfg.fs_body, PANGO_WEIGHT_NORMAL, "No quota information available.");
    md_set_rgb(cr, cfg.support, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
    md_text_size(l, &tw, &th); g_object_unref(l);
    y += th + 9;
  }
  md_set_rgb(cr, cfg.active, 1); cairo_rectangle(cr, 14, y, POP_W - 28, 1); cairo_fill(cr);
  y += 8;
  char when[48] = "never";
  if (p->updated) ago(p->updated, when, sizeof when);
  const char *state = p->busy ? "refreshing" : p->status == ST_OK ? (stale(p) ? "stale" : (p->fails ? "retrying" : (p->err[0] ? "cached" : "connected")))
                     : p->status == ST_ERROR ? "unavailable" : "waiting";
  g_snprintf(buf, sizeof buf, "updated %s  ·  %s", when, state);
  l = md_layout(cr, cfg.font_mono, cfg.fs_small - 0.5, PANGO_WEIGHT_NORMAL, buf);
  md_set_rgb(cr, cfg.secondary, 1); cairo_move_to(cr, 14, y); pango_cairo_show_layout(cr, l);
  md_text_size(l, &tw, &th); g_object_unref(l);
  y += th + 2;
  if (p->err[0]) {
    l = md_layout(cr, cfg.font_sans, cfg.fs_small, PANGO_WEIGHT_NORMAL, p->err);
    pango_layout_set_width(l, (POP_W - 28) * PANGO_SCALE);
    pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    md_set_rgb(cr, cfg.support, 1); cairo_move_to(cr, 14, y + 2); pango_cairo_show_layout(cr, l);
    md_text_size(l, &tw, &th); g_object_unref(l);
    y += th + 4;
  }
  if (pop_for == 0 && p->status == ST_OK) {
    l = md_layout(cr, cfg.font_sans, cfg.fs_small - 0.5, PANGO_WEIGHT_NORMAL, "Passive reading: refreshes while a Claude Code session is open.");
    pango_layout_set_width(l, (POP_W - 28) * PANGO_SCALE);
    pango_layout_set_wrap(l, PANGO_WRAP_WORD);
    md_set_rgb(cr, cfg.inactive, 1); cairo_move_to(cr, 14, y + 2); pango_cairo_show_layout(cr, l);
    md_text_size(l, &tw, &th); g_object_unref(l);
    y += th + 4;
  }
  y += 10;
  if (y != pop_h) { pop_h = y; gtk_widget_set_size_request(pop, POP_W, pop_h); gtk_window_resize(GTK_WINDOW(pop), POP_W, pop_h); }
  return TRUE;
}

static void show_pop(int i) {
  if (!pop) {
    pop = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_widget_set_name(pop, "monodesk-quota-detail");
    GdkVisual *v = gdk_screen_get_rgba_visual(gtk_widget_get_screen(pop));
    if (v) gtk_widget_set_visual(pop, v);
    gtk_widget_set_app_paintable(pop, TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(pop), GDK_WINDOW_TYPE_HINT_TOOLTIP);
    g_signal_connect(pop, "draw", G_CALLBACK(draw_pop), NULL);
  }
  pop_for = i;
  int x, y;
  gtk_window_get_position(GTK_WINDOW(win), &x, &y);
  gtk_window_move(GTK_WINDOW(pop), x + (int)(W / 3.0 * i + W / 6.0 - POP_W / 2.0) < x ? x : x + (int)(W / 3.0 * i + W / 6.0 - POP_W / 2.0), y + H + 6);
  gtk_widget_set_size_request(pop, POP_W, pop_h);
  gtk_widget_show(pop);
  gtk_widget_queue_draw(pop);
}
static void hide_pop(void) { if (pop) gtk_widget_hide(pop); pop_for = -1; pinned = FALSE; }

static gboolean hover_timeout(gpointer u) { (void)u; hover_src = 0; if (hover >= 0 && !pinned) show_pop(hover); return G_SOURCE_REMOVE; }

static int col_at(double x) { int c = (int)(x / (W / 3.0)); return CLAMP(c, 0, 2); }

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u) {
  (void)w; (void)u;
  int c = col_at(e->x);
  if (c != hover) {
    hover = c;
    gtk_widget_queue_draw(win);
    if (!pinned) {
      if (pop && gtk_widget_get_visible(pop)) show_pop(c);
      if (hover_src) g_source_remove(hover_src);
      hover_src = g_timeout_add(550, hover_timeout, NULL);
    }
  }
  return FALSE;
}
static gboolean on_leave(GtkWidget *w, GdkEventCrossing *e, gpointer u) {
  (void)w; (void)e; (void)u;
  hover = -1;
  if (hover_src) { g_source_remove(hover_src); hover_src = 0; }
  if (!pinned) hide_pop();
  gtk_widget_queue_draw(win);
  return FALSE;
}
static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u) {
  (void)w; (void)u;
  if (e->type != GDK_BUTTON_PRESS) return FALSE;
  int c = col_at(e->x);
  if (e->button == 1) {
    hide_pop();
    md_spawn_in_terminal(c == 0 ? cfg.cmd_claude : c == 1 ? cfg.cmd_codex : cfg.cmd_agy);
  } else if (e->button == 3) {
    if (pinned && pop_for == c) hide_pop();
    else { show_pop(c); pinned = TRUE; }
  } else if (e->button == 2) {
    quota_refresh_now();
  }
  return TRUE;
}

/* ------------------------------------------------------------------ lifecycle */
void quota_layout(void) {
  GdkRectangle s = md_screen();
  W = MIN(cfg.quota_w, MAX(180, md_protected().x - s.x - 2 * cfg.margin_x));
  gtk_widget_set_size_request(win, W, H);
  gtk_window_resize(GTK_WINDOW(win), W, H);
  gtk_window_move(GTK_WINDOW(win), s.x + cfg.margin_x, s.y + cfg.panel_height + cfg.margin_top);
  if (P[0].mask) { cairo_surface_destroy(P[0].mask); P[0].mask = NULL; }
  for (int i = 1; i < 3; i++) if (P[i].mask) { cairo_surface_destroy(P[i].mask); P[i].mask = NULL; }
  if (claude_mon) { g_object_unref(claude_mon); claude_mon = NULL; }
  GFile *f = g_file_new_for_path(cfg.claude_capture);
  claude_mon = g_file_monitor_file(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
  if (claude_mon) g_signal_connect(claude_mon, "changed", G_CALLBACK(on_claude_file), NULL);
  g_object_unref(f);
  claude_read();
  gtk_widget_queue_draw(win);
}

void quota_set_active(gboolean on) {
  if (on == active) return;
  active = on;
  if (on) {
    gtk_widget_show(win);
    if (!tick_src) tick_src = g_timeout_add_seconds(30, tick, NULL);
    tick(NULL);
  } else {
    hide_pop();
    gtk_widget_hide(win);
    if (tick_src) { g_source_remove(tick_src); tick_src = 0; }
  }
}

void quota_init(void) {
  win = md_desktop_window("monodesk-quota", FALSE);
  gtk_widget_add_events(win, GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_BUTTON_PRESS_MASK);
  g_signal_connect(win, "draw", G_CALLBACK(draw_widget), NULL);
  g_signal_connect(win, "motion-notify-event", G_CALLBACK(on_motion), NULL);
  g_signal_connect(win, "leave-notify-event", G_CALLBACK(on_leave), NULL);
  g_signal_connect(win, "button-press-event", G_CALLBACK(on_press), NULL);
  cache_load();
  gint64 t = mono_s();
  P[1].next_try = t + 4;    /* stagger first fetches */
  P[2].next_try = t + 40;
}

/* visual QA: show the detail popover for a column without a pointer (monodesk-ctl qa quota:N) */
void quota_debug_pop(int i) { if (i < 0) hide_pop(); else { hover = i; show_pop(i); pinned = TRUE; gtk_widget_queue_draw(win); } }
