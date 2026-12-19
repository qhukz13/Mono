/* monodesk — main: config, shared drawing helpers, window plumbing, visibility tracking, actions. */
#include "md.h"
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <glib-unix.h>

MdConfig cfg;
GtkApplication *md_app;
gboolean md_focus_mode = FALSE;
gboolean md_obscured = FALSE;
static gboolean locked = FALSE, covered = FALSE;
static char *config_path;
static GFileMonitor *config_mon;
static guint reload_src, cover_src;

/* ---------------------------------------------------------------- logging (bounded) */
void md_log(const char *fmt, ...) {
  static char *path;
  if (!path) {
    char *dir = g_build_filename(g_get_user_state_dir(), "monodesk", NULL);
    g_mkdir_with_parents(dir, 0700);
    path = g_build_filename(dir, "monodesk.log", NULL);
    g_free(dir);
    GStatBuf st;
    if (g_stat(path, &st) == 0 && st.st_size > 256 * 1024) {  /* rotate: keep one old file */
      char *old = g_strconcat(path, ".1", NULL);
      g_rename(path, old);
      g_free(old);
    }
  }
  FILE *f = fopen(path, "a");
  if (!f) return;
  GDateTime *now = g_date_time_new_now_local();
  char *ts = g_date_time_format(now, "%F %T");
  fprintf(f, "%s ", ts);
  va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
  fputc('\n', f);
  fclose(f);
  g_free(ts); g_date_time_unref(now);
}

/* ---------------------------------------------------------------- tiny TOML-subset reader */
static GHashTable *kv;

static void parse_toml(const char *text) {
  char section[64] = "";
  char **lines = g_strsplit(text, "\n", -1);
  for (char **l = lines; *l; l++) {
    char *s = g_strstrip(*l);
    if (!*s || *s == '#') continue;
    if (*s == '[') {
      char *e = strchr(s, ']');
      if (e) { *e = 0; g_strlcpy(section, s + 1, sizeof section); }
      continue;
    }
    char *eq = strchr(s, '=');
    if (!eq) continue;
    *eq = 0;
    char *key = g_strstrip(s), *val = g_strstrip(eq + 1);
    if (*val == '"') {               /* quoted string; no escapes needed for our values */
      char *e = strchr(val + 1, '"');
      if (e) *e = 0;
      val++;
    } else {                          /* strip trailing comment */
      char *c = strchr(val, '#');
      if (c) { *c = 0; g_strstrip(val); }
    }
    g_hash_table_insert(kv, g_strdup_printf("%s.%s", section, key), g_strdup(val));
  }
  g_strfreev(lines);
}

static const char *gs(const char *k, const char *def) { const char *v = g_hash_table_lookup(kv, k); return v ? v : def; }
static double gd(const char *k, double def) { const char *v = g_hash_table_lookup(kv, k); return v ? g_ascii_strtod(v, NULL) : def; }
static gboolean gb(const char *k, gboolean def) { const char *v = g_hash_table_lookup(kv, k); return v ? !g_ascii_strcasecmp(v, "true") : def; }
static MdRGB gc(const char *k, const char *def) {
  const char *v = gs(k, def);
  unsigned int x = 0;
  if (*v == '#') v++;
  sscanf(v, "%6x", &x);
  return (MdRGB){ ((x >> 16) & 255) / 255.0, ((x >> 8) & 255) / 255.0, (x & 255) / 255.0 };
}
static void gstr(char *dst, size_t n, const char *k, const char *def) {
  const char *v = gs(k, def);
  if (v[0] == '~' && v[1] == '/') { char *p = g_build_filename(g_get_home_dir(), v + 2, NULL); g_strlcpy(dst, p, n); g_free(p); }
  else g_strlcpy(dst, v, n);
}

void md_config_load(void) {
  if (kv) g_hash_table_destroy(kv);
  kv = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  char *text = NULL;
  if (g_file_get_contents(config_path, &text, NULL, NULL)) parse_toml(text);
  else md_log("config %s not readable, using defaults", config_path);
  g_free(text);

  cfg.bg = gc("colors.background", "#080808");
  cfg.surface = gc("colors.surface", "#101010");
  cfg.surface2 = gc("colors.interactive", "#181818");
  cfg.active = gc("colors.active", "#242424");
  cfg.border = gc("colors.border", "#303030");
  cfg.inactive = gc("colors.inactive", "#555555");
  cfg.secondary = gc("colors.secondary", "#777777");
  cfg.support = gc("colors.supporting", "#AAAAAA");
  cfg.icon = gc("colors.icon", "#C8C8C8");
  cfg.text = gc("colors.text", "#E8E8E8");
  cfg.emph = gc("colors.emphasis", "#FFFFFF");
  gstr(cfg.font_sans, sizeof cfg.font_sans, "fonts.sans", "Inter");
  gstr(cfg.font_mono, sizeof cfg.font_mono, "fonts.mono", "IBM Plex Mono");
  cfg.fs_small = gd("fonts.small", 8.0);
  cfg.fs_body = gd("fonts.body", 9.5);
  cfg.fs_title = gd("fonts.title", 10.5);
  cfg.fs_value = gd("fonts.value", 12.0);

  cfg.margin_x = gd("layout.margin_x", 36);
  cfg.margin_top = gd("layout.margin_top", 28);
  cfg.margin_bottom = gd("layout.margin_bottom", 44);
  cfg.panel_height = gd("layout.panel_height", 28);
  cfg.protect_x0 = gd("layout.protect_x0", 0.28);
  cfg.protect_x1 = gd("layout.protect_x1", 0.72);
  cfg.protect_y0 = gd("layout.protect_y0", 0.30);
  cfg.protect_y1 = gd("layout.protect_y1", 0.67);
  cfg.protect_pad = gd("layout.protect_padding", 40);
  gstr(cfg.wallpaper, sizeof cfg.wallpaper, "layout.wallpaper", "~/Downloads/eyesneverlie.png");

  cfg.quota_on = gb("quota.enabled", TRUE);
  cfg.quota_w = gd("quota.width", 264);
  cfg.quota_refresh_s = MAX(60, gd("quota.refresh_seconds", 300));
  gstr(cfg.quota_window, sizeof cfg.quota_window, "quota.window", "tightest");
  gstr(cfg.agy_group, sizeof cfg.agy_group, "quota.antigravity_group", "");
  gstr(cfg.terminal, sizeof cfg.terminal, "quota.terminal", "kitty --directory ~");
  gstr(cfg.cmd_claude, sizeof cfg.cmd_claude, "quota.claude_command", "claude");
  gstr(cfg.cmd_codex, sizeof cfg.cmd_codex, "quota.codex_command", "codex");
  gstr(cfg.cmd_agy, sizeof cfg.cmd_agy, "quota.antigravity_command", "agy");
  gstr(cfg.claude_capture, sizeof cfg.claude_capture, "quota.claude_capture", "~/.cache/monodesk/claude-rate-limits.json");
  cfg.quota_stale_s = gd("quota.stale_after_seconds", 1800);

  cfg.notes_on = gb("notes.enabled", TRUE);
  cfg.notes_w = gd("notes.width", 264);
  cfg.notes_h = gd("notes.max_height", 300);
  gstr(cfg.notes_path, sizeof cfg.notes_path, "notes.path", "~/Notes/inbox.md");

  cfg.clip_on = gb("clipboard.enabled", TRUE);
  cfg.clip_max = gd("clipboard.max_entries", 40);
  cfg.clip_skip_secrets = gb("clipboard.skip_secret_like", TRUE);

  cfg.music_on = gb("music.enabled", TRUE);
  cfg.music_w_pct = gd("music.width_percent", 34);
  cfg.bars = CLAMP((int)gd("music.bars", 64), 16, 128);
  cfg.spec_h = CLAMP((int)gd("music.spectrum_height", 40), 16, 96);
  cfg.fps = CLAMP((int)gd("music.fps", 20), 10, 30);
  cfg.hide_after_s = gd("music.hide_after_seconds", 6);
  cfg.gain = gd("music.gain", 1.0);
  gstr(cfg.preferred_player, sizeof cfg.preferred_player, "music.preferred_player", "auris");
}

/* ---------------------------------------------------------------- drawing helpers */
char *md_hex(MdRGB c) { return g_strdup_printf("#%02x%02x%02x", (int)(c.r * 255 + .5), (int)(c.g * 255 + .5), (int)(c.b * 255 + .5)); }
void md_set_rgb(cairo_t *cr, MdRGB c, double a) { cairo_set_source_rgba(cr, c.r, c.g, c.b, a); }

PangoLayout *md_layout(cairo_t *cr, const char *family, double size, int weight, const char *text) {
  PangoLayout *l = pango_cairo_create_layout(cr);
  static cairo_font_options_t *fo;
  if (!fo) { fo = cairo_font_options_create(); cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY); cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_SLIGHT); }
  pango_cairo_context_set_font_options(pango_layout_get_context(l), fo);
  pango_layout_context_changed(l);
  PangoFontDescription *d = pango_font_description_new();
  pango_font_description_set_family(d, family);
  pango_font_description_set_size(d, (int)(size * PANGO_SCALE));
  pango_font_description_set_weight(d, weight);
  pango_layout_set_font_description(l, d);
  pango_font_description_free(d);
  pango_layout_set_text(l, text, -1);
  return l;
}
void md_text_size(PangoLayout *l, int *w, int *h) { pango_layout_get_pixel_size(l, w, h); }

GdkRectangle md_screen(void) {
  GdkDisplay *d = gdk_display_get_default();
  GdkMonitor *m = gdk_display_get_primary_monitor(d);
  if (!m) m = gdk_display_get_monitor(d, 0);
  GdkRectangle r = {0, 0, 1920, 1080};
  if (m) gdk_monitor_get_geometry(m, &r);
  return r;
}

/* Wallpaper is shown "zoomed" (cover): map the artwork fractions through the same transform. */
GdkRectangle md_protected(void) {
  static int iw, ih; static char cached[512];
  if (strcmp(cached, cfg.wallpaper)) {
    g_strlcpy(cached, cfg.wallpaper, sizeof cached);
    if (!gdk_pixbuf_get_file_info(cfg.wallpaper, &iw, &ih)) iw = ih = 0;
  }
  GdkRectangle s = md_screen();
  double sc = 1, ox = 0, oy = 0;
  if (iw > 0 && ih > 0) {
    sc = MAX((double)s.width / iw, (double)s.height / ih);
    ox = (s.width - iw * sc) / 2; oy = (s.height - ih * sc) / 2;
  } else { iw = s.width; ih = s.height; }
  GdkRectangle p;
  p.x = s.x + ox + cfg.protect_x0 * iw * sc - cfg.protect_pad;
  p.y = s.y + oy + cfg.protect_y0 * ih * sc - cfg.protect_pad;
  p.width = (cfg.protect_x1 - cfg.protect_x0) * iw * sc + 2 * cfg.protect_pad;
  p.height = (cfg.protect_y1 - cfg.protect_y0) * ih * sc + 2 * cfg.protect_pad;
  return p;
}

cairo_surface_t *md_logo_mask(const char *name, int px) {
  char *file = g_strdup_printf("%s.svg", name);
  char *path = g_build_filename(g_get_user_data_dir(), "monodesk", "logos", file, NULL);
  GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_size(path, px, px, NULL);
  g_free(file); g_free(path);
  if (!pb) return NULL;
  /* black SVG with alpha → use alpha channel as mask */
  cairo_surface_t *s = gdk_cairo_surface_create_from_pixbuf(pb, 1, NULL);
  g_object_unref(pb);
  return s;
}

void md_spawn_in_terminal(const char *cmd) {
  char *line = g_strdup_printf("%s %s", cfg.terminal, cmd);
  char *exp = line;
  if (strstr(line, "~")) {  /* expand ~ for --directory */
    char **parts = g_strsplit(line, "~", -1);
    exp = g_strjoinv(g_get_home_dir(), parts);
    g_strfreev(parts);
  }
  GError *e = NULL;
  if (!g_spawn_command_line_async(exp, &e)) { md_log("spawn failed: %s", e->message); g_error_free(e); }
  if (exp != line) g_free(exp);
  g_free(line);
}

/* ---------------------------------------------------------------- desktop windows */
GtkWidget *md_desktop_window(const char *name, gboolean focusable) {
  GtkWidget *w = gtk_application_window_new(md_app);
  gtk_window_set_title(GTK_WINDOW(w), name);
  gtk_widget_set_name(w, name);
  gtk_window_set_decorated(GTK_WINDOW(w), FALSE);
  gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
  gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_DESKTOP);
  gtk_window_set_skip_taskbar_hint(GTK_WINDOW(w), TRUE);
  gtk_window_set_skip_pager_hint(GTK_WINDOW(w), TRUE);
  gtk_window_set_keep_below(GTK_WINDOW(w), TRUE);
  gtk_window_set_accept_focus(GTK_WINDOW(w), focusable);
  gtk_window_set_focus_on_map(GTK_WINDOW(w), FALSE);
  gtk_window_stick(GTK_WINDOW(w));
  GdkVisual *v = gdk_screen_get_rgba_visual(gtk_widget_get_screen(w));
  if (v) gtk_widget_set_visual(w, v);
  gtk_widget_set_app_paintable(w, TRUE);
  return w;
}

/* ---------------------------------------------------------------- activity state */
static void apply_activity(void) {
  gboolean active = !md_focus_mode && !md_obscured;
  quota_set_active(!md_focus_mode && cfg.quota_on);
  notes_set_active(!md_focus_mode && cfg.notes_on);
  music_set_active(active && cfg.music_on);
  if (active && cfg.quota_on) quota_wake();
}

static void set_obscured(void) {
  gboolean o = locked || covered;
  if (o == md_obscured) return;
  md_obscured = o;
  apply_activity();
}

/* A desktop is "covered" when a maximized-both or fullscreen, non-hidden window is on the current desktop. */
static Atom A(Display *d, const char *n) { return XInternAtom(d, n, False); }
static unsigned char *prop(Display *d, Window w, Atom a, Atom type, unsigned long *n) {
  Atom rt; int rf; unsigned long after; unsigned char *data = NULL;
  if (XGetWindowProperty(d, w, a, 0, 4096, False, type, &rt, &rf, n, &after, &data) != Success) { *n = 0; return NULL; }
  return data;
}

static gboolean compute_covered(gpointer u) {
  (void)u;
  cover_src = 0;
  Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
  Window root = DefaultRootWindow(d);
  unsigned long n = 0, nc = 0;
  long cur = 0;
  unsigned char *c = prop(d, root, A(d, "_NET_CURRENT_DESKTOP"), XA_CARDINAL, &n);
  if (c && n) cur = ((long *)c)[0];
  if (c) XFree(c);
  Window *list = (Window *)prop(d, root, A(d, "_NET_CLIENT_LIST"), XA_WINDOW, &nc);
  gboolean cov = FALSE;
  gdk_x11_display_error_trap_push(gdk_display_get_default());
  for (unsigned long i = 0; i < nc && !cov; i++) {
    unsigned long k;
    XSelectInput(d, list[i], PropertyChangeMask);
    long desk = -2;
    unsigned char *dp = prop(d, list[i], A(d, "_NET_WM_DESKTOP"), XA_CARDINAL, &k);
    if (dp && k) desk = ((long *)dp)[0];
    if (dp) XFree(dp);
    if (desk != cur && desk != 0xFFFFFFFF && desk != -1) continue;
    Atom *st = (Atom *)prop(d, list[i], A(d, "_NET_WM_STATE"), XA_ATOM, &k);
    gboolean mv = FALSE, mh = FALSE, fs = FALSE, hid = FALSE;
    for (unsigned long j = 0; st && j < k; j++) {
      if (st[j] == A(d, "_NET_WM_STATE_MAXIMIZED_VERT")) mv = TRUE;
      else if (st[j] == A(d, "_NET_WM_STATE_MAXIMIZED_HORZ")) mh = TRUE;
      else if (st[j] == A(d, "_NET_WM_STATE_FULLSCREEN")) fs = TRUE;
      else if (st[j] == A(d, "_NET_WM_STATE_HIDDEN")) hid = TRUE;
    }
    if (st) XFree(st);
    if (!hid && ((mv && mh) || fs)) cov = TRUE;
  }
  gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
  if (list) XFree(list);
  if (g_getenv("MONODESK_IGNORE_COVER")) cov = FALSE;   /* testing / screenshots */
  if (cov != covered) { covered = cov; md_log("desktop %s", cov ? "covered" : "visible"); set_obscured(); }
  return G_SOURCE_REMOVE;
}

static GdkFilterReturn xfilter(GdkXEvent *xe, GdkEvent *ev, gpointer u) {
  (void)ev; (void)u;
  XEvent *e = xe;
  if (e->type == PropertyNotify) {
    Display *d = e->xproperty.display;
    Atom a = e->xproperty.atom;
    if (a == A(d, "_NET_WM_STATE") || a == A(d, "_NET_CLIENT_LIST") || a == A(d, "_NET_CURRENT_DESKTOP") || a == A(d, "_NET_WM_DESKTOP")) {
      if (!cover_src) cover_src = g_timeout_add(200, compute_covered, NULL);
    }
  }
  return GDK_FILTER_CONTINUE;
}

static void on_saver(GDBusConnection *c, const char *s, const char *p, const char *i, const char *sig, GVariant *par, gpointer u) {
  (void)c; (void)s; (void)p; (void)i; (void)sig; (void)u;
  gboolean on = FALSE;
  g_variant_get(par, "(b)", &on);
  locked = on && !g_getenv("MONODESK_IGNORE_COVER");
  md_log("screensaver %s", on ? "active" : "inactive");
  set_obscured();
}

/* ---------------------------------------------------------------- layout / reload */
static void relayout(void) {
  if (cfg.quota_on) quota_layout();
  if (cfg.notes_on) notes_layout();
  if (cfg.music_on) music_layout();
  apply_activity();
}

static gboolean do_reload(gpointer u) {
  (void)u;
  reload_src = 0;
  md_config_load();
  notes_restyle();
  clip_restyle();
  relayout();
  md_log("config reloaded");
  return G_SOURCE_REMOVE;
}
static void on_config_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer u) {
  (void)m; (void)f; (void)o; (void)u;
  if (ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || ev == G_FILE_MONITOR_EVENT_CREATED ||
      ev == G_FILE_MONITOR_EVENT_RENAMED || ev == G_FILE_MONITOR_EVENT_MOVED_IN)   /* editors save by rename */
    if (!reload_src) reload_src = g_timeout_add(300, do_reload, NULL);
}
static gboolean on_sighup(gpointer u) { (void)u; do_reload(NULL); return G_SOURCE_CONTINUE; }
static gboolean on_sigterm(gpointer u) { (void)u; g_application_quit(G_APPLICATION(md_app)); return G_SOURCE_REMOVE; }

/* ---------------------------------------------------------------- snapshot (visual QA) */
static void snap_window(cairo_t *cr, GtkWidget *w) {
  if (!w || !gtk_widget_get_visible(w)) return;
  int x, y;
  gtk_window_get_position(GTK_WINDOW(w), &x, &y);
  cairo_save(cr);
  cairo_translate(cr, x, y);
  gtk_widget_draw(w, cr);
  cairo_restore(cr);
}
static void act_snapshot(GSimpleAction *a, GVariant *p, gpointer u) {
  (void)a; (void)u;
  const char *out = p ? g_variant_get_string(p, NULL) : "/tmp/monodesk-snapshot.png";
  GdkRectangle s = md_screen();
  cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, s.width, s.height);
  cairo_t *cr = cairo_create(surf);
  cairo_set_source_rgb(cr, 0, 0, 0);
  cairo_paint(cr);
  int iw, ih;
  if (gdk_pixbuf_get_file_info(cfg.wallpaper, &iw, &ih)) {
    double sc = MAX((double)s.width / iw, (double)s.height / ih);
    GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(cfg.wallpaper, iw * sc + 0.5, ih * sc + 0.5, TRUE, NULL);
    if (pb) {
      gdk_cairo_set_source_pixbuf(cr, pb, (s.width - gdk_pixbuf_get_width(pb)) / 2.0, (s.height - gdk_pixbuf_get_height(pb)) / 2.0);
      cairo_paint(cr);
      g_object_unref(pb);
    }
  }
  snap_window(cr, quota_window());
  snap_window(cr, notes_window());
  snap_window(cr, music_window());
  cairo_destroy(cr);
  cairo_surface_write_to_png(surf, out);
  cairo_surface_destroy(surf);
  md_log("snapshot written to %s", out);
}

static void act_clip(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; clip_toggle(); }
static void act_qa(GSimpleAction *a, GVariant *p, gpointer u) {
  (void)a; (void)u;
  const char *s = g_variant_get_string(p, NULL);
  if (g_str_has_prefix(s, "quota:")) quota_debug_pop(atoi(s + 6));
  else if (!strcmp(s, "music")) music_debug_hover(TRUE);
  else { quota_debug_pop(-1); music_debug_hover(FALSE); }
}
static void act_notes(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; if (cfg.notes_on) notes_toggle_popup(); }
static void act_focus(GSimpleAction *a, GVariant *p, gpointer u) {
  (void)a; (void)p; (void)u;
  md_focus_mode = !md_focus_mode;
  md_log("focus mode %s", md_focus_mode ? "on" : "off");
  apply_activity();
}
static void act_reload(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; do_reload(NULL); }
static void act_refresh(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; quota_refresh_now(); }
static void act_quit(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; g_application_quit(G_APPLICATION(md_app)); }

static void on_monitors_changed(GdkScreen *s, gpointer u) { (void)s; (void)u; md_log("screen changed"); relayout(); }

static void activate(GtkApplication *app, gpointer u) {
  (void)u;
  static gboolean started;
  if (started) return;
  started = TRUE;
  g_application_hold(G_APPLICATION(app));

  GtkSettings *gs = gtk_settings_get_default();
  g_object_set(gs, "gtk-enable-animations", FALSE, NULL);
  /* grayscale antialiasing: subpixel (RGB) AA on transparent ARGB windows produces colour fringes */
  cairo_font_options_t *fo = cairo_font_options_create();
  cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);
  cairo_font_options_set_subpixel_order(fo, CAIRO_SUBPIXEL_ORDER_DEFAULT);
  cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_SLIGHT);
  cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_ON);
  gdk_screen_set_font_options(gdk_screen_get_default(), fo);
  cairo_font_options_destroy(fo);

  clip_init();
  if (cfg.quota_on) quota_init();
  if (cfg.notes_on) notes_init();
  if (cfg.music_on) music_init();
  relayout();

  GFile *f = g_file_new_for_path(config_path);
  config_mon = g_file_monitor_file(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
  if (config_mon) g_signal_connect(config_mon, "changed", G_CALLBACK(on_config_changed), NULL);
  g_object_unref(f);

  GdkScreen *scr = gdk_screen_get_default();
  g_signal_connect(scr, "monitors-changed", G_CALLBACK(on_monitors_changed), NULL);
  g_signal_connect(scr, "size-changed", G_CALLBACK(on_monitors_changed), NULL);

  Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
  XSelectInput(d, DefaultRootWindow(d), PropertyChangeMask);
  gdk_window_add_filter(NULL, xfilter, NULL);
  compute_covered(NULL);

  GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(app));
  if (bus) g_dbus_connection_signal_subscribe(bus, NULL, "org.xfce.ScreenSaver", "ActiveChanged", NULL, NULL,
                                              G_DBUS_SIGNAL_FLAGS_NONE, on_saver, NULL, NULL);
  if (bus) {   /* initial state */
    GVariant *r = g_dbus_connection_call_sync(bus, "org.xfce.ScreenSaver", "/org/xfce/ScreenSaver", "org.xfce.ScreenSaver",
                                              "GetActive", NULL, G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 500, NULL, NULL);
    if (r) { on_saver(bus, NULL, NULL, NULL, NULL, r, NULL); g_variant_unref(r); }
  }
  md_log("started (pid %d)", getpid());
}

int main(int argc, char **argv) {
  config_path = g_build_filename(g_get_user_config_dir(), "monodesk", "monodesk.toml", NULL);
  md_config_load();
  gdk_set_allowed_backends("x11");
  md_app = gtk_application_new("dev.monodesk.Desktop", G_APPLICATION_DEFAULT_FLAGS);
  static const GActionEntry acts[] = {
    {"notes", act_notes, NULL, NULL, NULL, {0}}, {"clipboard", act_clip, NULL, NULL, NULL, {0}}, {"focus", act_focus, NULL, NULL, NULL, {0}},
    {"reload", act_reload, NULL, NULL, NULL, {0}}, {"refresh", act_refresh, NULL, NULL, NULL, {0}},
    {"snapshot", act_snapshot, "s", NULL, NULL, {0}}, {"qa", act_qa, "s", NULL, NULL, {0}}, {"quit", act_quit, NULL, NULL, NULL, {0}},
  };
  g_action_map_add_action_entries(G_ACTION_MAP(md_app), acts, G_N_ELEMENTS(acts), NULL);
  g_signal_connect(md_app, "activate", G_CALLBACK(activate), NULL);
  g_unix_signal_add(SIGHUP, on_sighup, NULL);
  g_unix_signal_add(SIGTERM, on_sigterm, NULL);
  g_unix_signal_add(SIGINT, on_sigterm, NULL);
  int r = g_application_run(G_APPLICATION(md_app), argc, argv);
  md_log("exit");
  return r;
}
