/* MONO 2.0 preview — isolated preview window, interaction and screenshot renderer.
 *
 *   mono2-preview A|B|C                 isolated fullscreen preview window (normal window, not a desktop window;
 *                                        the installed monodesk keeps running untouched underneath)
 *   mono2-preview --shots DIR           render every concept × state to DIR/<concept>-<state>.png and exit
 *   mono2-preview --live A              same window, but project/agent actions really launch zed/kitty/agents
 *   mono2-preview --window 1280 A       scaled window instead of fullscreen
 *
 * Window keys: F1/F2/F3 concept · Super+A or A Command Center · M music · B busy · I idle · R real data
 *              Esc close (menu → popover → secondary page → Command Center) · Q quit */
#include "m2.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

const char *WIDGET_NAMES[6] = {"AI quota", "Agent activity", "Projects", "Git activity", "Telemetry", "Notes"};
static Model base;                   /* snapshot of the real data after init; states are applied on a copy */
static GtkWidget *win, *area;
static int win_w;   /* --window N: scaled window of width N instead of fullscreen */

/* ------------------------------------------------------------------ scene */
void scene_draw(cairo_t *cr) {
  hits_reset();
  draw_wallpaper(cr);
  draw_panel(cr);
  if (U.concept == 'A') concept_a(cr);
  else if (U.concept == 'C') concept_c(cr);
  else concept_b(cr);
  toast_draw(cr);
}

static void redraw(void) { if (area) gtk_widget_queue_draw(area); }

static void toast(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void toast(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt); g_vsnprintf(U.toast, sizeof U.toast, fmt, ap); va_end(ap);
  U.toast_until = g_get_monotonic_time() + 3200000;
  g_timeout_add(3300, (GSourceFunc)(void (*)(void))redraw, NULL);
}

static void launch(const char *cmd) {
  if (!U.live_actions) { toast("preview · would run: %s", cmd); return; }
  GError *e = NULL;
  if (!g_spawn_command_line_async(cmd, &e)) { toast("failed: %s", e->message); g_error_free(e); }
  else toast("launched: %s", cmd);
}

/* ------------------------------------------------------------------ actions */
static void cc_activate(int id, double fx) {
  SysState *s = &M.sys;
  switch (id) {
    case CC_WIFI: s->wifi_on = !s->wifi_on; toast("simulated · Wi-Fi %s (nmcli radio wifi …)", s->wifi_on ? "on" : "off"); break;
    case CC_BT: s->bt_on = !s->bt_on; toast("simulated · Bluetooth %s (bluetoothctl power …)", s->bt_on ? "on" : "off"); break;
    case CC_MIC: s->mic_muted = !s->mic_muted; toast("simulated · microphone %s", s->mic_muted ? "muted" : "live"); break;
    case CC_DND: U.dnd = !U.dnd; toast("simulated · do not disturb %s", U.dnd ? "on" : "off"); break;
    case CC_FOCUS: U.focus_mode = !U.focus_mode; toast("focus mode %s (preview only)", U.focus_mode ? "on" : "off"); break;
    case CC_VOL: if (fx >= 0) s->vol = (int)lround(fx * 100); else s->muted = !s->muted; toast("simulated · volume %d%%%s", s->vol, s->muted ? " (muted)" : ""); break;
    case CC_BRIGHT: if (fx >= 0) s->bright = MAX(1, (int)lround(fx * 100)); toast("simulated · brightness %d%%", s->bright); break;
    case CC_OUTPUT: U.cc_page = CCP_AUDIO; U.cc_focus = CC_BACK; break;
    case CC_WIDGETS: U.cc_page = CCP_WIDGETS; U.cc_focus = CC_BACK; break;
    case CC_NETWORK: U.cc_page = CCP_NETWORK; U.cc_focus = CC_BACK; break;
    case CC_BACK: U.cc_page = CCP_MAIN; U.cc_focus = CC_NONE; break;
    case CC_PREV: case CC_NEXT: toast("MPRIS %s (preview)", id == CC_PREV ? "Previous" : "Next"); break;
    case CC_PLAY: M.music.playing = !M.music.playing; break;
    case CC_SETTINGS: launch("zed ~/.config/monodesk/monodesk.toml"); break;
    case CC_PROFILE: {
      const char *p[] = {"power-saver", "balanced", "performance"}; int i = 0;
      for (int k = 0; k < 3; k++) if (!strcmp(s->profile, p[k])) i = (k + 1) % 3;
      g_strlcpy(s->profile, p[i], sizeof s->profile);
      toast("simulated · power profile %s (power-profiles-daemon not installed)", s->profile); break;
    }
    case CC_POWER: launch("xfce4-session-logout"); break;
    case CC_AGENTS: U.cc_open = FALSE; U.detail_k = HK_AGENTS; break;
    default:
      if (id >= CC_W0 && id <= CC_W5) { U.widgets[id - CC_W0] = !U.widgets[id - CC_W0]; toast("%s widget %s", WIDGET_NAMES[id - CC_W0], U.widgets[id - CC_W0] ? "shown" : "hidden"); }
      else if (id >= CC_OUT0 && id <= CC_OUT3) { s->cur_output = id - CC_OUT0; toast("simulated · output: %s", s->outputs[s->cur_output]); }
      else if (id >= CC_NET0 && id <= CC_NET3) toast("simulated · connect to %s", s->wifi_list[id - CC_NET0]);
      else if (id >= CC_AG0 && id <= CC_AG2) {
        const char *c[] = {"claude", "codex", "agy"};
        char *cmd = g_strdup_printf("kitty --directory ~ %s", c[id - CC_AG0]); launch(cmd); g_free(cmd);
      } else if (id >= CC_PJ0 && id <= CC_PJ5 && id - CC_PJ0 < M.nproj) {
        char *cmd = g_strdup_printf("zed %s", M.proj[id - CC_PJ0].path); launch(cmd); g_free(cmd);
      }
  }
}

void ui_action(int kind, int idx, int button) {
  switch (kind) {
    case HK_CCBTN: U.cc_open = !U.cc_open; U.cc_page = CCP_MAIN; U.cc_focus = CC_NONE; U.menu_proj = -1; break;
    case HK_PROJECT: {
      Project *p = &M.proj[idx];
      char *cmd = NULL;
      if (button == 1) cmd = g_strdup_printf("zed %s", p->path);
      else if (button == 3) cmd = g_strdup_printf("kitty --directory %s", p->path);
      else { U.menu_proj = idx; U.menu_sel = 0; U.detail_k = HK_NONE; }
      if (cmd) { launch(cmd); g_free(cmd); }
      break;
    }
    case HK_MENU: {
      if (U.menu_proj < 0) break;
      const char *c[] = {"claude", "codex", "agy"};
      char *cmd = g_strdup_printf("kitty --directory %s %s", M.proj[U.menu_proj].path, c[idx]);
      launch(cmd); g_free(cmd);
      U.menu_proj = -1;
      break;
    }
    case HK_AGENT: {
      Session *s = &M.sess[idx];
      if (s->real && s->pid) toast("focus window of pid %d (via _NET_WM_PID of its terminal) · preview", s->pid);
      else toast("simulated session · would focus its terminal");
      break;
    }
    case HK_AGENTS: U.detail_k = U.detail_k == HK_AGENTS ? HK_NONE : HK_AGENTS; break;
    case HK_QUOTA: {
      const char *c[] = {"claude", "codex", "agy"};
      if (button == 1) { char *cmd = g_strdup_printf("kitty --directory ~ %s", c[idx]); launch(cmd); g_free(cmd); }
      else { U.detail_k = U.detail_k == HK_QUOTA && U.detail_i == idx ? HK_NONE : HK_QUOTA; U.detail_i = idx; }
      break;
    }
    case HK_GITDAY: {
      char d[32]; day_date(idx, d, sizeof d, TRUE);
      toast("%s · %d local commits · click opens local statistics (GitHub profile: Shift+click)", d, M.git.count[idx]);
      break;
    }
    case HK_TELEM: U.detail_k = U.detail_k == HK_TELEM ? HK_NONE : HK_TELEM; break;
    case HK_MUSIC: if (button == 1) M.music.playing = !M.music.playing; break;
    case HK_NOTES: toast("notes: Super+N opens the editor (unchanged)"); break;
    case HK_CC: {
      const Hit *h = hit_find(HK_CC, idx);
      double fx = -1;
      if (h && (idx == CC_VOL || idx == CC_BRIGHT) && U.mx >= 0) fx = CLAMP((U.mx - h->x) / h->w, 0, 1);
      cc_activate(idx, fx);
      U.cc_focus = idx >= CC_W0 || idx == CC_VOL || idx == CC_BRIGHT ? idx : U.cc_focus;
      break;
    }
  }
}

/* ------------------------------------------------------------------ states */
static void reset_ui(char concept) {
  U.concept = concept; U.cc_open = FALSE; U.cc_page = CCP_MAIN; U.cc_focus = CC_NONE;
  U.hk = U.hi = 0; U.detail_k = HK_NONE; U.detail_i = 0; U.menu_proj = -1; U.mx = U.my = -1;
  U.toast[0] = 0; U.focus_mode = FALSE; U.dnd = FALSE;
  for (int i = 0; i < 6; i++) U.widgets[i] = TRUE;
}
static int busiest_recent_day(void) {
  int best = M.git.today_idx;
  for (int d = M.git.today_idx; d > M.git.today_idx - 60 && d > 0; d--) if (M.git.count[d] > M.git.count[best]) best = d;
  return best;
}
/* returns FALSE for an unknown state name */
static gboolean apply_state(const char *st, char concept) {
  M = base;
  reset_ui(concept);
  if (strcmp(st, "real")) data_mock_light();      /* screenshots use deterministic sessions; "real" = live */
  if (!strcmp(st, "playing") || !strcmp(st, "real")) ;
  else if (!strcmp(st, "paused")) data_mock_paused();
  else if (!strcmp(st, "cc")) { U.cc_open = TRUE; U.cc_focus = CC_VOL; }
  else if (!strcmp(st, "cc2")) { U.cc_open = TRUE; U.cc_page = concept == 'A' ? CCP_WIDGETS : concept == 'B' ? CCP_AUDIO : CCP_NETWORK; U.cc_focus = CC_BACK; }
  else if (!strcmp(st, "git")) { U.hk = HK_GITDAY; U.hi = busiest_recent_day(); }
  else if (!strcmp(st, "project")) { U.hk = HK_PROJECT; U.hi = 0; }
  else if (!strcmp(st, "menu")) { U.menu_proj = 1; U.menu_sel = 0; }
  else if (!strcmp(st, "telemetry")) { data_mock_busy(); U.detail_k = HK_TELEM; }
  else if (!strcmp(st, "agents")) { data_mock_busy(); U.detail_k = HK_AGENTS; }
  else if (!strcmp(st, "busy")) data_mock_busy();
  else if (!strcmp(st, "idle")) data_mock_idle();
  else return FALSE;
  return TRUE;
}

static void render_png(const char *path) {
  cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, U.W, U.H);
  cairo_t *cr = cairo_create(s);
  scene_draw(cr);                      /* pass 1 registers hit regions used to anchor popovers */
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE); cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  scene_draw(cr);
  cairo_destroy(cr);
  cairo_surface_write_to_png(s, path);
  cairo_surface_destroy(s);
}

/* ------------------------------------------------------------------ window */
static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)u;
  int aw = gtk_widget_get_allocated_width(w), ah = gtk_widget_get_allocated_height(w);
  double sc = MIN((double)aw / U.W, (double)ah / U.H);
  cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr);
  cairo_translate(cr, (aw - U.W * sc) / 2, (ah - U.H * sc) / 2);
  cairo_scale(cr, sc, sc);
  scene_draw(cr);
  return TRUE;
}
static void to_scene(GtkWidget *w, double x, double y, double *sx, double *sy) {
  int aw = gtk_widget_get_allocated_width(w), ah = gtk_widget_get_allocated_height(w);
  double sc = MIN((double)aw / U.W, (double)ah / U.H);
  *sx = (x - (aw - U.W * sc) / 2) / sc; *sy = (y - (ah - U.H * sc) / 2) / sc;
}
static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u) {
  (void)u;
  to_scene(w, e->x, e->y, &U.mx, &U.my);
  const Hit *h = hit_at(U.mx, U.my);
  int k = h ? h->kind : HK_NONE, i = h ? h->idx : 0;
  if (k == HK_MENU) U.menu_sel = i;
  if (k != U.hk || i != U.hi) { U.hk = k; U.hi = i; redraw(); }
  return TRUE;
}
static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u) {
  (void)u;
  if (e->type != GDK_BUTTON_PRESS) return TRUE;
  to_scene(w, e->x, e->y, &U.mx, &U.my);
  const Hit *h = hit_at(U.mx, U.my);
  int k = h ? h->kind : HK_NONE;
  /* click outside closes overlays (Command Center, menu, pinned popover) */
  if (U.cc_open && k != HK_CC && k != HK_CCBTN) { U.cc_open = FALSE; redraw(); return TRUE; }
  if (U.menu_proj >= 0 && k != HK_MENU) { U.menu_proj = -1; redraw(); return TRUE; }
  if (U.detail_k && k != U.detail_k && k != HK_AGENT) U.detail_k = HK_NONE;
  if (h) ui_action(h->kind, h->idx, e->button);
  redraw();
  return TRUE;
}
static void cc_step(int dir) {
  if (!cc_norder) return;
  int pos = -1;
  for (int i = 0; i < cc_norder; i++) if (cc_order[i] == U.cc_focus) pos = i;
  pos = pos < 0 ? (dir > 0 ? 0 : cc_norder - 1) : (pos + dir + cc_norder) % cc_norder;
  U.cc_focus = cc_order[pos];
}
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u) {
  (void)w; (void)u;
  guint k = gdk_keyval_to_lower(e->keyval);
  gboolean shift = e->state & GDK_SHIFT_MASK;
  if (U.cc_open) {
    if (k == GDK_KEY_Escape) { if (U.cc_page != CCP_MAIN) cc_activate(CC_BACK, -1); else U.cc_open = FALSE; redraw(); return TRUE; }
    if (k == GDK_KEY_Tab || k == GDK_KEY_ISO_Left_Tab) { cc_step(shift || k == GDK_KEY_ISO_Left_Tab ? -1 : 1); redraw(); return TRUE; }
    if (k == GDK_KEY_Down) { cc_step(1); redraw(); return TRUE; }
    if (k == GDK_KEY_Up) { cc_step(-1); redraw(); return TRUE; }
    if ((k == GDK_KEY_Left || k == GDK_KEY_Right) && (U.cc_focus == CC_VOL || U.cc_focus == CC_BRIGHT)) {
      int *v = U.cc_focus == CC_VOL ? &M.sys.vol : &M.sys.bright;
      *v = CLAMP(*v + (k == GDK_KEY_Right ? 5 : -5), 0, 100);
      toast("simulated · %s %d%%", U.cc_focus == CC_VOL ? "volume" : "brightness", *v); redraw(); return TRUE;
    }
    if (k == GDK_KEY_Left && U.cc_page != CCP_MAIN) { cc_activate(CC_BACK, -1); redraw(); return TRUE; }
    if ((k == GDK_KEY_Return || k == GDK_KEY_space || k == GDK_KEY_KP_Enter) && U.cc_focus) { cc_activate(U.cc_focus, -1); redraw(); return TRUE; }
    if (k == GDK_KEY_a) { U.cc_open = FALSE; redraw(); return TRUE; }
    return TRUE;
  }
  if (U.menu_proj >= 0) {
    if (k == GDK_KEY_Escape) U.menu_proj = -1;
    else if (k == GDK_KEY_Down || k == GDK_KEY_Tab) U.menu_sel = (U.menu_sel + 1) % 3;
    else if (k == GDK_KEY_Up) U.menu_sel = (U.menu_sel + 2) % 3;
    else if (k == GDK_KEY_Return) ui_action(HK_MENU, U.menu_sel, 1);
    redraw(); return TRUE;
  }
  switch (k) {
    case GDK_KEY_Escape: if (U.detail_k) U.detail_k = HK_NONE; else toast("Q quits the preview"); break;
    case GDK_KEY_q: gtk_widget_destroy(win); return TRUE;
    case GDK_KEY_F1: U.concept = 'A'; toast("Concept A · Pure Minimal"); break;
    case GDK_KEY_F2: U.concept = 'B'; toast("Concept B · Developer Workstation"); break;
    case GDK_KEY_F3: U.concept = 'C'; toast("Concept C · Industrial Terminal"); break;
    case GDK_KEY_a: ui_action(HK_CCBTN, 0, 1); break;
    case GDK_KEY_m: M.music.playing = !M.music.playing; break;
    case GDK_KEY_b: { char c = U.concept; apply_state("busy", c); toast("busy state (simulated agents, high load)"); break; }
    case GDK_KEY_i: { char c = U.concept; apply_state("idle", c); toast("idle state: no agents, paused, empty notes"); break; }
    case GDK_KEY_r: { char c = U.concept; apply_state("real", c); agents_scan_real(); toast("real data (live agent sessions)"); break; }
    case GDK_KEY_t: ui_action(HK_TELEM, 0, 1); break;
    case GDK_KEY_g: ui_action(HK_AGENTS, 0, 1); break;
    default: return FALSE;
  }
  redraw();
  return TRUE;
}
static gboolean tick(gpointer u) { (void)u; data_tick(); redraw(); return G_SOURCE_CONTINUE; }
static gboolean anim(gpointer u) {
  (void)u;
  if (M.music.playing && !U.cc_open) { data_bars_step(); redraw(); }
  return G_SOURCE_CONTINUE;
}

static void activate(GtkApplication *app, gpointer u) {
  (void)u;
  win = gtk_application_window_new(app);
  gtk_window_set_title(GTK_WINDOW(win), "MONO 2.0 preview");
  gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
  area = gtk_drawing_area_new();
  gtk_widget_set_can_focus(area, TRUE);
  gtk_widget_add_events(area, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK | GDK_KEY_PRESS_MASK);
  g_signal_connect(area, "draw", G_CALLBACK(on_draw), NULL);
  g_signal_connect(area, "motion-notify-event", G_CALLBACK(on_motion), NULL);
  g_signal_connect(area, "button-press-event", G_CALLBACK(on_press), NULL);
  g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
  gtk_container_add(GTK_CONTAINER(win), area);
  if (win_w > 0) gtk_window_set_default_size(GTK_WINDOW(win), win_w, win_w * U.H / U.W);
  else { gtk_window_set_default_size(GTK_WINDOW(win), U.W, U.H); gtk_window_fullscreen(GTK_WINDOW(win)); }
  gtk_widget_show_all(win);
  gtk_widget_grab_focus(area);
  g_timeout_add_seconds(2, tick, NULL);
  g_timeout_add(125, anim, NULL);
  toast("F1/F2/F3 concept · A command center · M music · B busy · I idle · R real · Q quit");
}

/* ------------------------------------------------------------------ self-test + bench (no window is shown) */
static int fails;
#define CHECK(c, msg) do { if (c) g_print("  ok    %s\n", msg); else { g_print("  FAIL  %s\n", msg); fails++; } } while (0)
static void frame(void) {
  cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, U.W, U.H);
  cairo_t *cr = cairo_create(s); scene_draw(cr); cairo_destroy(cr); cairo_surface_destroy(s);
}
static void key(guint kv, GdkModifierType mods) {
  GdkEventKey e = {0}; e.type = GDK_KEY_PRESS; e.keyval = kv; e.state = mods;
  on_key(NULL, &e, NULL); frame();
}
static void click_hit(int kind, int idx, int button) {
  frame();
  const Hit *h = hit_find(kind, idx);
  if (!h) { g_print("  FAIL  no hit region for kind %d idx %d\n", kind, idx); fails++; return; }
  U.mx = h->x + h->w / 2; U.my = h->y + h->h / 2;
  const Hit *t = hit_at(U.mx, U.my);
  if (U.cc_open && t && t->kind != HK_CC && t->kind != HK_CCBTN) U.cc_open = FALSE;
  else if (t) ui_action(t->kind, t->idx, button);
  frame();
}
static int selftest(void) {
  for (const char *c = "ABC"; *c; c++) {
    g_print("concept %c\n", *c);
    apply_state("playing", *c); frame();
    click_hit(HK_CCBTN, 0, 1);                  CHECK(U.cc_open, "panel button opens the Command Center");
    key(GDK_KEY_Tab, 0); key(GDK_KEY_Tab, 0);    CHECK(U.cc_focus != CC_NONE, "Tab moves keyboard focus inside it");
    int v = M.sys.vol; U.cc_focus = CC_VOL;
    key(GDK_KEY_Right, 0);                       CHECK(M.sys.vol == MIN(100, v + 5), "Right arrow raises the focused volume slider (simulated)");
    U.cc_focus = CC_WIDGETS; key(GDK_KEY_Return, 0); CHECK(U.cc_page == CCP_WIDGETS, "Enter opens the widgets page");
    key(GDK_KEY_Escape, 0);                      CHECK(U.cc_open && U.cc_page == CCP_MAIN, "Escape returns to the main page");
    key(GDK_KEY_Escape, 0);                      CHECK(!U.cc_open, "second Escape closes it");
    key(GDK_KEY_a, GDK_SUPER_MASK);              CHECK(U.cc_open, "Super+A toggles it open");
    U.mx = 900; U.my = 600; { const Hit *t = hit_at(U.mx, U.my); if (U.cc_open && (!t || t->kind != HK_CC)) U.cc_open = FALSE; }
    CHECK(!U.cc_open, "click outside closes it");
    click_hit(HK_PROJECT, 2, 2);                 CHECK(U.menu_proj == 2, "middle click on a project opens the agent menu");
    key(GDK_KEY_Down, 0);                        CHECK(U.menu_sel == 1, "arrow keys move in the agent menu");
    key(GDK_KEY_Return, 0);                      CHECK(U.menu_proj < 0 && strstr(U.toast, "codex"), "Enter launches Codex in that project (simulated)");
    click_hit(HK_PROJECT, 0, 1);                 CHECK(strstr(U.toast, "zed ") != NULL, "left click opens the editor (simulated)");
    click_hit(HK_PROJECT, 0, 3);                 CHECK(strstr(U.toast, "kitty --directory") != NULL, "right click opens kitty in the project (simulated)");
    frame(); { const Hit *h = hit_find(HK_GITDAY, M.git.today_idx); CHECK(h != NULL, "today's heatmap cell is hoverable"); }
    click_hit(HK_TELEM, 0, 1);                   CHECK(U.detail_k == HK_TELEM, "telemetry click opens details");
    apply_state("busy", *c); frame();
    { int n = 0; for (int i = 0; i < M.nsess; i++) if (hit_find(HK_AGENT, i)) n++; CHECK(n >= 4, "busy: agent rows are interactive"); }
    U.detail_k = HK_AGENTS; frame(); CHECK(hit_find(HK_CC, CC_AG0) != NULL, "sessions popover offers 'new session' launchers");
    for (int i = 0; i < 6; i++) U.widgets[i] = FALSE;
    frame();
    CHECK(!hit_find(HK_PROJECT, 0) && !hit_find(HK_GITDAY, M.git.today_idx), "widget toggles hide widgets");
  }
  g_print(fails ? "%d checks FAILED\n" : "all checks passed\n", fails);
  return fails ? 1 : 0;
}
static void bench(void) {
  gint64 t0;
  #define TIME(label, n, stmt) do { t0 = g_get_monotonic_time(); for (int _i = 0; _i < (n); _i++) { stmt; } \
    g_print("  %-34s %8.3f ms per call\n", label, (g_get_monotonic_time() - t0) / 1000.0 / (n)); } while (0)
  g_print("provider costs (this machine):\n");
  TIME("telemetry sample (/proc + /sys)", 200, telemetry_sample());
  TIME("agent scan (session files + /proc)", 50, agents_scan_real());
  TIME("project status (6 repos, git)", 3, projects_refresh_blocking());
  TIME("git activity scan (warm cache)", 3, git_scan_blocking());
  TIME("system state (pactl/nmcli/bt)", 3, sys_refresh());
  apply_state("busy", 'B'); frame();   /* warm-up: wallpaper decode + font caches */
  TIME("full-frame render, concept A", 10, (U.concept = 'A', frame()));
  TIME("full-frame render, concept B", 10, (U.concept = 'B', frame()));
  TIME("full-frame render, concept C", 10, (U.concept = 'C', frame()));
}

int main(int argc, char **argv) {
  gdk_set_allowed_backends("x11");
  gtk_init(&argc, &argv);
  GdkMonitor *m = gdk_display_get_primary_monitor(gdk_display_get_default());
  if (!m) m = gdk_display_get_monitor(gdk_display_get_default(), 0);
  GdkRectangle r = {0, 0, 1920, 1080};
  if (m) gdk_monitor_get_geometry(m, &r);
  U.W = r.width; U.H = r.height;
  tokens_load();
  const char *shots = NULL; char concept = 'B'; gboolean st = FALSE, be = FALSE;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
    else if (!strcmp(argv[i], "--selftest")) st = TRUE;
    else if (!strcmp(argv[i], "--bench")) be = TRUE;
    else if (!strcmp(argv[i], "--live")) U.live_actions = TRUE;
    else if (!strcmp(argv[i], "--window") && i + 1 < argc) win_w = atoi(argv[++i]);
    else if (strlen(argv[i]) == 1) concept = g_ascii_toupper(argv[i][0]);
  }
  if (concept != 'A' && concept != 'B' && concept != 'C') concept = 'B';
  data_init(shots != NULL || st || be);
  base = M;
  if (st) return selftest();
  if (be) { bench(); return 0; }
  if (shots) {
    const char *states[] = {"playing", "paused", "cc", "cc2", "git", "project", "menu", "telemetry", "agents", "busy", "idle"};
    g_mkdir_with_parents(shots, 0755);
    for (const char *c = "ABC"; *c; c++)
      for (guint i = 0; i < G_N_ELEMENTS(states); i++) {
        apply_state(states[i], *c);
        char *p = g_strdup_printf("%s/%c-%02u-%s.png", shots, *c, i + 1, states[i]);
        render_png(p);
        g_print("%s\n", p);
        g_free(p);
      }
    /* live agent sessions as they are right now (Claude session files + processes) */
    for (const char *c = "ABC"; *c; c++) {
      apply_state("real", *c); U.detail_k = HK_AGENTS;
      char *p = g_strdup_printf("%s/%c-12-real-agents.png", shots, *c); render_png(p); g_print("%s\n", p); g_free(p);
    }
    return 0;
  }
  apply_state("real", concept);
  GtkApplication *app = gtk_application_new("dev.monodesk.Preview", G_APPLICATION_NON_UNIQUE);
  g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
  char *a0[] = {argv[0], NULL};
  int rc = g_application_run(G_APPLICATION(app), 1, a0);
  g_object_unref(app);
  return rc;
}
