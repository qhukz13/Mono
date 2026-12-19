/* monodesk — Command Center (Super+A / panel button). Modular engineering layout from Concept C.
 * One popup surface with a pointer+keyboard grab while open (Esc or a click outside closes it); nothing exists or
 * runs while it is closed. System state is read in a worker thread when it opens and after each action, through
 * the services that already run: PulseAudio/PipeWire (pactl), NetworkManager (nmcli), BlueZ (bluetoothctl),
 * xfce4-power-manager's backlight helper, xfce4-notifyd (DND), xfce4-session (lock/suspend/restart/shutdown). */
#include "ui.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

enum { PG_MAIN, PG_NET, PG_AUDIO, PG_WIDGETS, PG_SETTINGS, PG_POWER, PG_REPOS };
enum { CC_NONE, CC_WIFI, CC_BT, CC_MIC, CC_FOCUS, CC_DND, CC_VOL, CC_BRIGHT, CC_OUTPUT, CC_MUTE, CC_NETPAGE,
       CC_PREV, CC_PLAY, CC_NEXT, CC_SETTINGS, CC_WIDGETS, CC_POWER, CC_BACK, CC_PROF0, CC_PROF1, CC_PROF2,
       CC_AGF0, CC_AGF1, CC_AGF2, CC_AGN0, CC_AGN1, CC_AGN2, CC_PJ0, CC_PJ9 = CC_PJ0 + 9, CC_REPOEDIT,
       CC_NET0, CC_NET9 = CC_NET0 + 9, CC_BTD0, CC_BTD9 = CC_BTD0 + 9, CC_NMEDIT, CC_BTMGR,
       CC_OUT0, CC_OUT9 = CC_OUT0 + 9, CC_MIXER,
       CC_W0, CC_W9 = CC_W0 + 9, CC_S0, CC_S19 = CC_S0 + 19, CC_LOCK, CC_SUSPEND, CC_LOGOUT, CC_REBOOT, CC_HALT,
       CC_RP0, CC_RP9 = CC_RP0 + 9, CC_RU0, CC_RU9 = CC_RU0 + 9, CC_RESET, CC_MAX };
#define HK_CC 1

typedef struct {
  gboolean ready;
  int vol; gboolean muted, mic_muted, mic_ok; char sink[128];
  char out_name[8][128], out_desc[8][64]; int nout;
  int bright, bright_raw, bright_max; gboolean bright_ok;
  gboolean wifi_on, nm_ok; char wifi[64]; int wifi_signal;
  char net_ssid[10][64]; int net_sig[10]; gboolean net_secure[10], net_known[10], net_cur[10]; int nnet;
  gboolean bt_ok, bt_on; char bt_mac[10][20], bt_name[10][48]; gboolean bt_conn[10]; int nbt;
  gboolean dnd;
  gboolean prof_ok; char profile[24];
} Sys;

static Surf *cc;
static Sys S;
static int page = PG_MAIN, focus = CC_NONE;
static int order[160], norder;
static gint64 closed_at;
static guint bright_src, refresh_src;
static int pending_bright = -1;
static int confirm_id; static gint64 confirm_until;
static char toast[96]; static gint64 toast_until;

gboolean cc_is_open(void) { return cc && cc->shown; }

/* ------------------------------------------------------------------ system state (worker thread) */
static char *run(char **argv) {
  char *out = NULL; int st = 0;
  if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL)) return NULL;
  if (!g_spawn_check_wait_status(st, NULL)) { g_free(out); return NULL; }
  return out;
}
static long slurp_long(const char *p, long d) { char *t = NULL; long v = g_file_get_contents(p, &t, NULL, NULL) ? atol(t) : d; g_free(t); return v; }
/* nmcli -t escapes ':' as '\:' */
static int nm_split(char *line, char **f, int max) {
  int n = 0; char *w = line, *r = line; f[n++] = w;
  while (*r && n < max) {
    if (*r == '\\' && r[1]) { *w++ = r[1]; r += 2; continue; }
    if (*r == ':') { *w++ = 0; r++; f[n++] = w; continue; }
    *w++ = *r++;
  }
  *w = 0;
  return n;
}
static void read_sys(GTask *t, gpointer s, gpointer d, GCancellable *c) {
  (void)s; (void)d; (void)c;
  Sys *x = g_new0(Sys, 1);
  char *o;
  char *a1[] = {"pactl", "get-sink-volume", "@DEFAULT_SINK@", NULL};
  if ((o = run(a1))) { char *pc = strchr(o, '%'); if (pc) { while (pc > o && g_ascii_isdigit(pc[-1])) pc--; x->vol = atoi(pc); } g_free(o); }
  char *a2[] = {"pactl", "get-sink-mute", "@DEFAULT_SINK@", NULL};
  if ((o = run(a2))) { x->muted = strstr(o, "yes") != NULL; g_free(o); }
  char *a3[] = {"pactl", "get-source-mute", "@DEFAULT_SOURCE@", NULL};
  if ((o = run(a3))) { x->mic_ok = TRUE; x->mic_muted = strstr(o, "yes") != NULL; g_free(o); }
  char *a4[] = {"pactl", "get-default-sink", NULL};
  if ((o = run(a4))) { g_strlcpy(x->sink, g_strstrip(o), sizeof x->sink); g_free(o); }
  char *a5[] = {"pactl", "list", "sinks", NULL};
  if ((o = run(a5))) {
    char **ls = g_strsplit(o, "\n", -1);
    for (char **l = ls; *l; l++) {
      char *s1 = g_strstrip(*l);
      if (g_str_has_prefix(s1, "Name: ") && x->nout < 8) g_strlcpy(x->out_name[x->nout], s1 + 6, sizeof x->out_name[0]);
      else if (g_str_has_prefix(s1, "Description: ") && x->nout < 8) g_strlcpy(x->out_desc[x->nout++], s1 + 13, sizeof x->out_desc[0]);
    }
    g_strfreev(ls); g_free(o);
  }
  long b = slurp_long("/sys/class/backlight/intel_backlight/brightness", -1), bm = slurp_long("/sys/class/backlight/intel_backlight/max_brightness", -1);
  if (b < 0) {   /* any other backlight device */
    GDir *dd = g_dir_open("/sys/class/backlight", 0, NULL); const char *e = dd ? g_dir_read_name(dd) : NULL;
    if (e) { char p1[160], p2[160]; g_snprintf(p1, sizeof p1, "/sys/class/backlight/%s/brightness", e); g_snprintf(p2, sizeof p2, "/sys/class/backlight/%s/max_brightness", e); b = slurp_long(p1, -1); bm = slurp_long(p2, -1); }
    if (dd) g_dir_close(dd);
  }
  x->bright_ok = b >= 0 && bm > 0 && g_file_test("/usr/sbin/xfpm-power-backlight-helper", G_FILE_TEST_EXISTS);
  x->bright_raw = b; x->bright_max = bm; x->bright = bm > 0 ? (int)lround(100.0 * b / bm) : 0;
  char *a6[] = {"nmcli", "-t", "-f", "WIFI", "radio", NULL};
  if ((o = run(a6))) { x->nm_ok = TRUE; x->wifi_on = strstr(o, "enabled") != NULL; g_free(o); }
  if (x->nm_ok && x->wifi_on) {
    GHashTable *known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    char *a7[] = {"nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", NULL};
    if ((o = run(a7))) {
      char **ls = g_strsplit(o, "\n", -1);
      for (char **l = ls; *l; l++) { char *f[4]; if (nm_split(*l, f, 4) >= 2 && strstr(f[1], "wireless")) g_hash_table_add(known, g_strdup(f[0])); }
      g_strfreev(ls); g_free(o);
    }
    char *a8[] = {"nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY", "device", "wifi", "list", "--rescan", "no", NULL};
    if ((o = run(a8))) {
      char **ls = g_strsplit(o, "\n", -1);
      for (char **l = ls; *l && x->nnet < 10; l++) {
        char *f[6]; int nf = nm_split(*l, f, 6); if (nf < 4 || !*f[1]) continue;
        int dup = -1; for (int i = 0; i < x->nnet && dup < 0; i++) if (!strcmp(x->net_ssid[i], f[1])) dup = i;
        if (dup >= 0) {   /* same SSID on several access points: keep the one in use / strongest */
          if (f[0][0] == '*') { x->net_cur[dup] = TRUE; g_strlcpy(x->wifi, f[1], sizeof x->wifi); x->wifi_signal = atoi(f[2]); }
          x->net_sig[dup] = MAX(x->net_sig[dup], atoi(f[2]));
          continue;
        }
        int i = x->nnet++;
        g_strlcpy(x->net_ssid[i], f[1], sizeof x->net_ssid[0]);
        x->net_sig[i] = atoi(f[2]); x->net_cur[i] = f[0][0] == '*';
        x->net_secure[i] = *f[3] && strcmp(f[3], "--"); x->net_known[i] = g_hash_table_contains(known, f[1]);
        if (x->net_cur[i]) { g_strlcpy(x->wifi, f[1], sizeof x->wifi); x->wifi_signal = x->net_sig[i]; }
      }
      g_strfreev(ls); g_free(o);
    }
    g_hash_table_destroy(known);
    if (!x->wifi[0]) {   /* AP list can be momentarily empty (scan in progress): fall back to the active connection */
      char *a8b[] = {"nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", "--active", NULL};
      if ((o = run(a8b))) {
        char **ls = g_strsplit(o, "\n", -1);
        for (char **l = ls; *l; l++) { char *f[4]; if (nm_split(*l, f, 4) >= 2 && strstr(f[1], "wireless")) { g_strlcpy(x->wifi, f[0], sizeof x->wifi); break; } }
        g_strfreev(ls); g_free(o);
      }
    }
  }
  char *a9[] = {"bluetoothctl", "show", NULL};
  if ((o = run(a9))) { x->bt_ok = strstr(o, "Controller") != NULL; x->bt_on = strstr(o, "Powered: yes") != NULL; g_free(o); }
  if (x->bt_ok) {
    char *a10[] = {"bluetoothctl", "devices", "Paired", NULL};
    if (!(o = run(a10))) { char *a10b[] = {"bluetoothctl", "paired-devices", NULL}; o = run(a10b); }
    char *a11[] = {"bluetoothctl", "devices", "Connected", NULL};
    char *oc = x->bt_on ? run(a11) : NULL;
    if (o) {
      char **ls = g_strsplit(o, "\n", -1);
      for (char **l = ls; *l && x->nbt < 10; l++) {
        char mac[20], name[64];
        if (sscanf(*l, "Device %19s %63[^\n]", mac, name) != 2) continue;
        int i = x->nbt++;
        g_strlcpy(x->bt_mac[i], mac, sizeof x->bt_mac[0]); g_strlcpy(x->bt_name[i], name, sizeof x->bt_name[0]);
        x->bt_conn[i] = oc && strstr(oc, mac);
      }
      g_strfreev(ls); g_free(o);
    }
    g_free(oc);
  }
  char *a12[] = {"xfconf-query", "-c", "xfce4-notifyd", "-p", "/do-not-disturb", NULL};
  if ((o = run(a12))) { x->dnd = strstr(o, "true") != NULL; g_free(o); }
  char *a13[] = {"powerprofilesctl", "get", NULL};
  if ((o = run(a13))) { x->prof_ok = TRUE; g_strlcpy(x->profile, g_strstrip(o), sizeof x->profile); g_free(o); }
  x->ready = TRUE;
  g_task_return_pointer(t, x, g_free);
}
static void sys_done(GObject *s, GAsyncResult *r, gpointer u) {
  (void)s; (void)u;
  Sys *x = g_task_propagate_pointer(G_TASK(r), NULL);
  if (!x) return;
  if (pending_bright >= 0) x->bright = S.bright;   /* keep the value being dragged */
  S = *x; g_free(x);
  surf_redraw(cc);
}
static void sys_refresh(void) { GTask *t = g_task_new(NULL, NULL, sys_done, NULL); g_task_run_in_thread(t, read_sys); g_object_unref(t); }
static gboolean refresh_cb(gpointer u) { (void)u; refresh_src = 0; if (cc_is_open()) sys_refresh(); return G_SOURCE_REMOVE; }
static void refresh_soon(int ms) { if (refresh_src) g_source_remove(refresh_src); refresh_src = g_timeout_add(ms, refresh_cb, NULL); }

static void say(const char *m) { g_strlcpy(toast, m, sizeof toast); toast_until = g_get_monotonic_time() + 2500000; surf_redraw(cc); }
static void sh(const char *const *argv) { md_spawn_argv(NULL, argv); }

/* ------------------------------------------------------------------ drawing helpers */
static void item(int id, double x, double y, double w, double h) { hit(x, y, w, h, HK_CC, id); if (norder < (int)G_N_ELEMENTS(order)) order[norder++] = id; }
static gboolean ccf(int id) { return focus == id; }
static gboolean cch(int id) { return ccf(id) || hot(HK_CC, id); }

static void flag(cairo_t *cr, double x, double y, gboolean on, const char *a, const char *b) {
  const char *s = on ? a : b;
  int w = text_w(cr, MONO, 7, W_M, s) + 10;
  if (on) fill(cr, x - w, y, w, 13, cfg.icon, 1); else box(cr, x - w, y, w, 13, cfg.border, 1);
  text(cr, x - w / 2.0, y + 1, MONO, 7, W_M, on ? cfg.bg : cfg.sec, 1, s, AL_C, 0);
}
static double cmod(cairo_t *cr, double x, double y, double w, double h, const char *name) {
  fill(cr, x, y, w, h, cfg.surface, 1);
  corners(cr, x, y, w, h, 4, cfg.dim, 1);
  text_sp(cr, x + 10, y + 8, MONO, 7, W_N, cfg.dim, 1, name, AL_L, 0.8);
  return y + 26;
}
static void cline(cairo_t *cr, int id, double x, double y, double w, const char *k, const char *v, gboolean on, const char *fa, const char *fb, gboolean enabled) {
  gboolean h = enabled && cch(id);
  if (h) fill(cr, x - 4, y - 3, w + 8, 18, cfg.surface2, 1);
  text(cr, x, y, MONO, 8, W_M, !enabled ? cfg.dim : h ? cfg.emph : cfg.text, 1, k, AL_L, 0);
  if (v) text(cr, x + 44, y, MONO, 8, W_N, cfg.sec, 1, v, AL_L, w - 96);
  if (enabled) flag(cr, x + w, y - 1, on, fa, fb); else text(cr, x + w, y, MONO, 7, W_N, cfg.dim, 1, "N/A", AL_R, 0);
  if (enabled) item(id, x - 4, y - 3, w + 8, 18);
}
static double page_head(cairo_t *cr, double x, double y, double w, const char *t, const char *right) {
  gboolean h = cch(CC_BACK);
  icon(cr, "back", x + 5, y + 7, 11, h ? cfg.emph : cfg.support, 1);
  char u[64]; up(u, t, sizeof u);
  text_sp(cr, x + 18, y + 1, MONO, 8.5, W_M, h ? cfg.emph : cfg.text, 1, u, AL_L, 1.0);
  if (right) text(cr, x + w, y + 2, MONO, 7.5, W_N, cfg.sec, 1, right, AL_R, 0);
  item(CC_BACK, x - 4, y - 4, 170, 22);
  dotted(cr, x, y + 22, w, cfg.border);
  return y + 32;
}
static double row_toggle(cairo_t *cr, int id, double x, double y, double w, const char *k, const char *hint, gboolean on) {
  gboolean h = cch(id);
  if (h) fill(cr, x - 4, y - 4, w + 8, 21, cfg.surface2, 1);
  char u[64]; up(u, k, sizeof u);
  text(cr, x, y, MONO, 8, W_N, on ? cfg.text : cfg.sec, 1, u, AL_L, 0);
  if (hint) text(cr, x + 150, y + 1, MONO, 7, W_N, cfg.dim, 1, hint, AL_L, w - 220);
  flag(cr, x + w, y - 1, on, "ON", "OFF");
  item(id, x - 4, y - 4, w + 8, 21);
  return y + 22;
}
static double row_step(cairo_t *cr, int id, double x, double y, double w, const char *k, const char *val, double frac) {
  gboolean h = cch(id);
  if (h) fill(cr, x - 4, y - 4, w + 8, 21, cfg.surface2, 1);
  char u[64]; up(u, k, sizeof u);
  text(cr, x, y, MONO, 8, W_N, h ? cfg.emph : cfg.text, 1, u, AL_L, 0);
  seg_bar(cr, x + 150, y + 3, w - 150 - 86, 6, frac, 16, h ? cfg.emph : cfg.icon, cfg.active);
  text(cr, x + w - 62, y, MONO, 8, W_N, cfg.dim, 1, "‹", AL_C, 0);
  text(cr, x + w - 34, y, MONO, 8, W_M, cfg.text, 1, val, AL_C, 0);
  text(cr, x + w - 6, y, MONO, 8, W_N, cfg.dim, 1, "›", AL_C, 0);
  item(id, x - 4, y - 4, w + 8, 21);
  return y + 22;
}

/* ------------------------------------------------------------------ pages */
static int sess_of(int k, int *act) { int n = 0; *act = 0; for (int i = 0; i < M.nsess; i++) if ((int)M.sess[i].kind == k) { n++; if (state_active(M.sess[i].st) || M.sess[i].st == S_WAITING) (*act)++; } return n; }

static double page_main(cairo_t *cr, double ix, double yy, double iw) {
  char b[128], u[128];
  text_sp(cr, ix, yy, MONO, 8.5, W_M, cfg.text, 1, "CONTROL", AL_L, 1.2);
  Telemetry *t = &M.tel;
  if (t->bat_ok) g_snprintf(b, sizeof b, "BAT %d%% · %s%s%s", t->bat, t->bat_state, S.prof_ok ? " · " : "", S.prof_ok ? S.profile : "");
  else g_strlcpy(b, "AC", sizeof b);
  up(u, b, sizeof u);
  text(cr, ix + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, u, AL_R, 0);
  yy += 22;
  double cw = (iw - 8) / 2, my, sx = ix + cw + 8;
  /* NET */
  my = cmod(cr, ix, yy, cw, 70, "NET");
  char wl[64]; up(wl, S.wifi_on ? (S.wifi[0] ? S.wifi : "NOT CONNECTED") : "—", sizeof wl);
  cline(cr, CC_WIFI, ix + 10, my, cw - 20, "WLAN", wl, S.wifi_on, "ON", "OFF", S.nm_ok);
  int conn = 0; for (int i = 0; i < S.nbt; i++) if (S.bt_conn[i]) conn = i + 1;
  char bl[64]; up(bl, !S.bt_on ? "—" : conn ? S.bt_name[conn - 1] : "NO DEVICE", sizeof bl);
  cline(cr, CC_BT, ix + 10, my + 20, cw - 20, "BT", bl, S.bt_on, "ON", "OFF", S.bt_ok);
  /* SESSION */
  my = cmod(cr, sx, yy, cw, 70, "SESSION");
  cline(cr, CC_FOCUS, sx + 10, my, cw - 20, "FOCUS", NULL, md_focus_mode, "ON", "OFF", TRUE);
  cline(cr, CC_DND, sx + 10, my + 20, cw - 20, "DND", NULL, S.dnd, "ON", "OFF", TRUE);
  if (cch(CC_NETPAGE)) box(cr, ix + cw - 26, yy + 3, 22, 16, cfg.support, 1);
  icon(cr, "chev", ix + cw - 15, yy + 11, 10, cch(CC_NETPAGE) ? cfg.emph : cfg.dim, 1);
  item(CC_NETPAGE, ix + cw - 28, yy + 1, 26, 20);
  yy += 78;
  /* AUDIO / DISPLAY */
  my = cmod(cr, ix, yy, iw, 92, "AUDIO / DISPLAY");
  const char *lab[] = {"VOL", "BRI"}; int ids[] = {CC_VOL, CC_BRIGHT}; int vals[] = {S.vol, S.bright}; gboolean en[] = {S.ready && S.nout > 0, S.bright_ok};
  for (int i = 0; i < 2; i++) {
    double ry = my + i * 18;
    gboolean h = cch(ids[i]);
    text(cr, ix + 10, ry, MONO, 8, W_M, !en[i] ? cfg.dim : h ? cfg.emph : cfg.text, 1, lab[i], AL_L, 0);
    MdRGB on = (i == 0 && S.muted) ? cfg.sec : h ? cfg.emph : cfg.icon;
    seg_bar(cr, ix + 44, ry + 2, iw - 110, 8, en[i] ? vals[i] / 100.0 : 0, 32, on, cfg.active);
    if (en[i]) item(ids[i], ix + 44, ry - 2, iw - 110, 16);
    if (en[i]) g_snprintf(b, sizeof b, i == 0 && S.muted ? "MUTE" : "%3d%%", vals[i]); else g_strlcpy(b, "N/A", sizeof b);
    text(cr, ix + iw - 10, ry, MONO, 8, W_N, cfg.support, 1, b, AL_R, 0);
    if (i == 0 && en[0]) item(CC_MUTE, ix + iw - 50, ry - 2, 44, 16);
  }
  gboolean ho = cch(CC_OUTPUT);
  if (ho) fill(cr, ix + 6, my + 36, iw - 110, 18, cfg.surface2, 1);
  text(cr, ix + 10, my + 39, MONO, 8, W_M, ho ? cfg.emph : cfg.text, 1, "OUT", AL_L, 0);
  const char *od = "—";
  for (int i = 0; i < S.nout; i++) if (!strcmp(S.out_name[i], S.sink)) od = S.out_desc[i];
  up(u, od, sizeof u);
  text(cr, ix + 44, my + 39, MONO, 7.5, W_N, cfg.sec, 1, u, AL_L, iw - 170);
  item(CC_OUTPUT, ix + 6, my + 36, iw - 110, 18);
  cline(cr, CC_MIC, ix + iw - 86, my + 39, 76, "MIC", NULL, !S.mic_muted, "LIVE", "MUTE", S.mic_ok);
  yy += 100;
  /* MEDIA */
  MdMedia m; music_media(&m);
  my = cmod(cr, ix, yy, iw, 54, "MEDIA");
  if (m.present) { g_snprintf(b, sizeof b, "%s%s%s", m.title[0] ? m.title : "UNKNOWN TRACK", m.artist[0] ? " — " : "", m.artist); up(u, b, sizeof u); }
  else g_strlcpy(u, "NO PLAYER", sizeof u);
  text(cr, ix + 10, my - 2, MONO, 8, W_M, m.present ? cfg.text : cfg.dim, 1, u, AL_L, iw - 120);
  if (m.present && m.pos_ok && m.len > 0) seg_bar(cr, ix + 10, my + 15, iw - 120, 3, m.pos / m.len, 48, cfg.support, cfg.active);
  const char *mi[] = {"prev", m.playing ? "pause" : "play", "next"}; int mid[] = {CC_PREV, CC_PLAY, CC_NEXT};
  for (int i = 0; i < 3; i++) {
    double cx = ix + iw - 76 + i * 30;
    if (cch(mid[i])) box(cr, cx - 11, my - 6, 22, 22, cfg.support, 1);
    icon(cr, mi[i], cx, my + 5, 10, !m.present ? cfg.border : cch(mid[i]) ? cfg.emph : cfg.icon, 1);
    if (m.present) item(mid[i], cx - 11, my - 6, 22, 22);
  }
  yy += 62;
  /* AGENTS + REPOS */
  my = cmod(cr, ix, yy, cw, 84, "AGENTS");
  for (int k = 0; k < 3; k++) {
    int a, n = sess_of(k, &a);
    double ry = my + k * 17;
    gboolean hf = cch(CC_AGF0 + k), hn = cch(CC_AGN0 + k);
    if (hf) fill(cr, ix + 6, ry - 3, cw - 56, 17, cfg.surface2, 1);
    if (hn) fill(cr, ix + cw - 50, ry - 3, 44, 17, cfg.surface2, 1);
    logo(cr, agent_logo(k), ix + 10, ry, 10, n ? cfg.icon : cfg.dim, 1);
    text(cr, ix + 26, ry - 1, MONO, 8, W_N, hf ? cfg.emph : cfg.text, 1, agent_short(k), AL_L, 0);
    g_snprintf(b, sizeof b, "%d/%d", a, n);
    text(cr, ix + 100, ry - 1, MONO, 8, W_N, n ? cfg.support : cfg.dim, 1, b, AL_L, 0);
    text(cr, ix + cw - 10, ry - 1, MONO, 8, W_N, hn ? cfg.emph : cfg.sec, 1, "+NEW", AL_R, 0);
    if (n) item(CC_AGF0 + k, ix + 6, ry - 3, cw - 56, 17);
    item(CC_AGN0 + k, ix + cw - 50, ry - 3, 44, 17);
  }
  my = cmod(cr, sx, yy, cw, 84, "REPOS");
  if (cch(CC_REPOEDIT)) box(cr, sx + cw - 26, yy + 3, 22, 16, cfg.support, 1);
  icon(cr, "chev", sx + cw - 15, yy + 11, 10, cch(CC_REPOEDIT) ? cfg.emph : cfg.dim, 1);
  item(CC_REPOEDIT, sx + cw - 28, yy + 1, 26, 20);
  for (int i = 0; i < MIN(M.nproj, 6); i++) {
    double cx = sx + 10 + (i % 2) * ((cw - 20) / 2), cy = my + (i / 2) * 17;
    gboolean h = cch(CC_PJ0 + i);
    if (h) fill(cr, cx - 4, cy - 3, (cw - 20) / 2, 17, cfg.surface2, 1);
    gboolean d = M.proj[i].modified || M.proj[i].untracked || M.proj[i].staged;
    if (d) fill(cr, cx, cy + 3, 4, 4, cfg.support, 1); else box(cr, cx, cy + 3, 4, 4, cfg.dim, 1);
    text(cr, cx + 9, cy - 1, MONO, 7.5, W_N, h ? cfg.emph : cfg.icon, 1, M.proj[i].name, AL_L, (cw - 20) / 2 - 14);
    item(CC_PJ0 + i, cx - 4, cy - 3, (cw - 20) / 2, 17);
  }
  yy += 92;
  /* POWER */
  my = cmod(cr, ix, yy, iw, 48, "POWER");
  if (t->bat_ok) {
    seg_bar(cr, ix + 10, my + 1, 80, 8, t->bat / 100.0, 10, cfg.icon, cfg.active);
    g_snprintf(b, sizeof b, "%d%%", t->bat);
    text(cr, ix + 96, my - 1, MONO, 8, W_N, cfg.text, 1, b, AL_L, 0);
  } else text(cr, ix + 10, my - 1, MONO, 8, W_N, cfg.sec, 1, "AC POWER", AL_L, 0);
  const char *pf[] = {"SAV", "BAL", "PRF"}; const char *pk[] = {"power-saver", "balanced", "performance"};
  double px = ix + 140;
  for (int i = 0; i < 3; i++) {
    gboolean on = S.prof_ok && !strcmp(S.profile, pk[i]), h = S.prof_ok && cch(CC_PROF0 + i);
    if (on) fill(cr, px, my - 3, 34, 15, cfg.icon, 1); else box(cr, px, my - 3, 34, 15, h ? cfg.support : cfg.border, 1);
    text(cr, px + 17, my - 1, MONO, 7, W_M, on ? cfg.bg : S.prof_ok ? cfg.sec : cfg.border, 1, pf[i], AL_C, 0);
    if (S.prof_ok) item(CC_PROF0 + i, px, my - 3, 34, 15);
    px += 36;
  }
  if (!S.prof_ok) text(cr, ix + 140, my + 14, MONO, 6.5, W_N, cfg.dim, 1, "NO POWER-PROFILES-DAEMON", AL_L, 0);
  const char *ic[] = {"layers", "gear", "power"}; int iid[] = {CC_WIDGETS, CC_SETTINGS, CC_POWER};
  for (int i = 0; i < 3; i++) {
    double cx = ix + iw - 70 + i * 28;
    if (cch(iid[i])) box(cr, cx - 10, my - 6, 20, 20, cfg.support, 1);
    icon(cr, ic[i], cx, my + 4, 11, cch(iid[i]) ? cfg.emph : cfg.sec, 1);
    item(iid[i], cx - 10, my - 6, 20, 20);
  }
  return yy + 48;
}

static double page_net(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "Network", S.nm_ok ? "NETWORKMANAGER" : "NO NETWORKMANAGER");
  y = row_toggle(cr, CC_WIFI, x, y, w, "Wi-Fi", NULL, S.wifi_on);
  for (int i = 0; i < S.nnet && S.wifi_on; i++) {
    int id = CC_NET0 + i; gboolean h = cch(id);
    if (h) fill(cr, x - 4, y - 3, w + 8, 20, cfg.surface2, 1);
    int bars = MIN(4, S.net_sig[i] / 25 + 1);
    for (int b = 0; b < 4; b++) fill(cr, x + b * 4, y + 10 - b * 3, 3, 3 + b * 3, b < bars ? (S.net_cur[i] ? cfg.text : cfg.support) : cfg.active, 1);
    text(cr, x + 24, y, MONO, 8, S.net_cur[i] ? W_M : W_N, S.net_cur[i] ? cfg.text : cfg.icon, 1, S.net_ssid[i], AL_L, w - 150);
    const char *st = S.net_cur[i] ? (h ? "DISCONNECT" : "CONNECTED") : S.net_known[i] ? "SAVED" : S.net_secure[i] ? "SECURED" : "OPEN";
    text(cr, x + w, y + 1, MONO, 7, W_N, S.net_cur[i] ? cfg.support : cfg.dim, 1, st, AL_R, 0);
    item(id, x - 4, y - 3, w + 8, 20);
    y += 20;
  }
  dotted(cr, x, y + 3, w, cfg.border); y += 12;
  y = row_toggle(cr, CC_BT, x, y, w, "Bluetooth", S.bt_ok ? NULL : "no controller", S.bt_on);
  for (int i = 0; i < S.nbt && S.bt_on; i++) {
    int id = CC_BTD0 + i; gboolean h = cch(id);
    if (h) fill(cr, x - 4, y - 3, w + 8, 20, cfg.surface2, 1);
    if (S.bt_conn[i]) fill(cr, x + 2, y + 4, 5, 5, cfg.text, 1); else box(cr, x + 2, y + 4, 5, 5, cfg.dim, 1);
    text(cr, x + 24, y, MONO, 8, W_N, S.bt_conn[i] ? cfg.text : cfg.icon, 1, S.bt_name[i], AL_L, w - 150);
    text(cr, x + w, y + 1, MONO, 7, W_N, cfg.dim, 1, S.bt_conn[i] ? (h ? "DISCONNECT" : "CONNECTED") : (h ? "CONNECT" : "PAIRED"), AL_R, 0);
    item(id, x - 4, y - 3, w + 8, 20);
    y += 20;
  }
  dotted(cr, x, y + 3, w, cfg.border); y += 14;
  const char *bt[] = {"CONNECTION EDITOR", "BLUETOOTH MANAGER"}; int bid[] = {CC_NMEDIT, CC_BTMGR};
  double bx = x;
  for (int i = 0; i < 2; i++) {
    int tw = text_w(cr, MONO, 7, W_M, bt[i]) + 16;
    if (cch(bid[i])) fill(cr, bx, y - 3, tw, 16, cfg.surface2, 1);
    box(cr, bx, y - 3, tw, 16, cch(bid[i]) ? cfg.support : cfg.border, 1);
    text(cr, bx + tw / 2.0, y, MONO, 7, W_M, cch(bid[i]) ? cfg.emph : cfg.sec, 1, bt[i], AL_C, 0);
    item(bid[i], bx, y - 3, tw, 16);
    bx += tw + 8;
  }
  return y + 20;
}

static double page_audio(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "Sound", "PULSEAUDIO");
  text(cr, x, y, MONO, 7, W_N, cfg.dim, 1, "OUTPUT", AL_L, 0); y += 16;
  for (int i = 0; i < S.nout; i++) {
    int id = CC_OUT0 + i; gboolean on = !strcmp(S.out_name[i], S.sink), h = cch(id);
    if (h) fill(cr, x - 4, y - 3, w + 8, 20, cfg.surface2, 1);
    box(cr, x, y + 2, 9, 9, on ? cfg.text : cfg.border, 1); if (on) fill(cr, x + 2, y + 4, 5, 5, cfg.emph, 1);
    text(cr, x + 18, y, MONO, 8, on ? W_M : W_N, on ? cfg.text : cfg.icon, 1, S.out_desc[i], AL_L, w - 24);
    item(id, x - 4, y - 3, w + 8, 20);
    y += 20;
  }
  y += 6;
  char b[16]; g_snprintf(b, sizeof b, S.muted ? "MUTE" : "%d%%", S.vol);
  gboolean h = cch(CC_VOL);
  text(cr, x, y, MONO, 8, W_M, h ? cfg.emph : cfg.text, 1, "VOL", AL_L, 0);
  seg_bar(cr, x + 44, y + 2, w - 100, 8, S.vol / 100.0, 32, S.muted ? cfg.sec : h ? cfg.emph : cfg.icon, cfg.active);
  item(CC_VOL, x + 44, y - 2, w - 100, 16);
  text(cr, x + w, y, MONO, 8, W_N, cfg.support, 1, b, AL_R, 0);
  item(CC_MUTE, x + w - 44, y - 2, 46, 16);
  y += 26;
  dotted(cr, x, y, w, cfg.border); y += 10;
  y = row_toggle(cr, CC_MIC, x, y, w, "Microphone", S.mic_ok ? (S.mic_muted ? "muted" : "live") : "no input", !S.mic_muted);
  y += 4;
  int tw = text_w(cr, MONO, 7, W_M, "MIXER") + 16;
  if (cch(CC_MIXER)) fill(cr, x, y - 3, tw, 16, cfg.surface2, 1);
  box(cr, x, y - 3, tw, 16, cch(CC_MIXER) ? cfg.support : cfg.border, 1);
  text(cr, x + tw / 2.0, y, MONO, 7, W_M, cch(CC_MIXER) ? cfg.emph : cfg.sec, 1, "MIXER", AL_C, 0);
  item(CC_MIXER, x, y - 3, tw, 16);
  return y + 20;
}

static const char *WN[] = {"01 agents / quota", "02 repositories", "03 commits", "04 notes", "05 system", "music spectrum"};
static gboolean *widget_flag(int i) {
  gboolean *f[] = {&cfg.quota_on, &cfg.repos_on, &cfg.commits_on, &cfg.notes_on, &cfg.system_on, &cfg.music_on};
  return f[i];
}
static const char *WK[][2] = {{"quota", "enabled"}, {"repos", "enabled"}, {"commits", "enabled"}, {"notes", "enabled"}, {"system", "enabled"}, {"music", "enabled"}};
static double page_widgets(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "Desktop widgets", NULL);
  for (int i = 0; i < 6; i++) y = row_toggle(cr, CC_W0 + i, x, y, w, WN[i], NULL, *widget_flag(i));
  dotted(cr, x, y + 2, w, cfg.border); y += 12;
  y = row_toggle(cr, CC_FOCUS, x, y, w, "Focus mode", "Super+Shift+F", md_focus_mode);
  y = row_toggle(cr, CC_W0 + 6, x, y, w, "Focus hides music", NULL, cfg.focus_hide_music);
  y = row_toggle(cr, CC_W0 + 7, x, y, w, "Focus enables DND", NULL, cfg.focus_dnd);
  text(cr, x, y + 2, MONO, 6.5, W_N, cfg.dim, 1, "hidden widgets stop their sampling and refreshes", AL_L, w);
  return y + 16;
}

/* settings rows: id offset → (section, key, min, max, step, fmt) */
typedef struct { const char *label, *sec, *key; double min, max, step; const char *fmt; } Step;
static const Step ST[] = {
  {"UI scale", "ui", "scale", 0.9, 1.15, 0.05, "%.2f"},
  {"Secondary text", "ui", "secondary_brightness", 100, 140, 6, "%.0f%%"},
  {"Telemetry interval", "system", "refresh_seconds", 1, 5, 1, "%.0fs"},
  {"Spectrum FPS", "music", "fps", 10, 30, 5, "%.0f"},
  {"Spectrum bars", "music", "bars", 32, 96, 16, "%.0f"},
  {"Quota refresh", "quota", "refresh_seconds", 120, 900, 60, "%.0fs"},
};
static double step_val(int i) {
  switch (i) { case 0: return cfg.scale; case 1: return cfg.sec_pct; case 2: return cfg.system_refresh_s; case 3: return cfg.fps; case 4: return cfg.bars; default: return cfg.quota_refresh_s; }
}
static const char *NT[] = {"Agent notifications", "  task completed", "  errors", "  approval requests", "  quota exhausted", "Panel approval indicator"};
static gboolean *notif_flag(int i) { gboolean *f[] = {&cfg.notify_on, &cfg.notify_done, &cfg.notify_error, &cfg.notify_approval, &cfg.notify_quota, &cfg.panel_indicator}; return f[i]; }
static const char *NK[] = {"notifications", "notify_completed", "notify_error", "notify_approval", "notify_quota", "panel_indicator"};
static double page_settings(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "MONO settings", "MONODESK.TOML");
  for (guint i = 0; i < G_N_ELEMENTS(ST); i++) {
    char v[16]; g_snprintf(v, sizeof v, ST[i].fmt, step_val(i));
    y = row_step(cr, CC_S0 + i, x, y, w, ST[i].label, v, (step_val(i) - ST[i].min) / (ST[i].max - ST[i].min));
  }
  dotted(cr, x, y + 2, w, cfg.border); y += 12;
  for (int i = 0; i < 6; i++) y = row_toggle(cr, CC_S0 + 10 + i, x, y, w, NT[i], NULL, *notif_flag(i));
  dotted(cr, x, y + 2, w, cfg.border); y += 14;
  gboolean h = cch(CC_RESET), armed = confirm_id == CC_RESET && g_get_monotonic_time() < confirm_until;
  const char *rl = armed ? "PRESS AGAIN TO RESTORE DEFAULTS" : "RESTORE DEFAULT SETTINGS";
  int tw = text_w(cr, MONO, 7, W_M, rl) + 16;
  if (h || armed) fill(cr, x, y - 3, tw, 16, armed ? cfg.icon : cfg.surface2, 1);
  box(cr, x, y - 3, tw, 16, h ? cfg.support : cfg.border, 1);
  text(cr, x + tw / 2.0, y, MONO, 7, W_M, armed ? cfg.bg : h ? cfg.emph : cfg.sec, 1, rl, AL_C, 0);
  item(CC_RESET, x, y - 3, tw, 16);
  text(cr, x, y + 18, MONO, 6.5, W_N, cfg.dim, 1, "notes, pinned repositories and git identities are kept · old file → .bak", AL_L, w);
  return y + 32;
}

static double page_repos(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "Repositories", "PIN · ORDER");
  for (int i = 0; i < M.nproj; i++) {
    Project *p = &M.proj[i];
    gboolean hp = cch(CC_RP0 + i), hu = cch(CC_RU0 + i);
    if (hp || hu) fill(cr, x - 4, y - 4, w + 8, 21, cfg.surface2, 1);
    text(cr, x, y, MONO, 8, W_M, p->pinned ? cfg.text : cfg.sec, 1, p->name, AL_L, 130);
    char *hpth = path_home(p->path);
    text(cr, x + 136, y + 1, MONO, 7, W_N, cfg.dim, 1, hpth, AL_L, w - 136 - 110);
    g_free(hpth);
    if (p->pinned && i > 0) { text(cr, x + w - 92, y, MONO, 8, W_N, hu ? cfg.emph : cfg.sec, 1, "▲", AL_C, 0); item(CC_RU0 + i, x + w - 102, y - 4, 20, 21); }
    flag(cr, x + w, y - 1, p->pinned, "PINNED", "PIN");
    item(CC_RP0 + i, x + w - 64, y - 4, 68, 21);
    y += 22;
  }
  text(cr, x, y + 2, MONO, 6.5, W_N, cfg.dim, 1, "unpinned rows are your most recently active repositories", AL_L, w);
  return y + 16;
}

static double page_power(cairo_t *cr, double x, double y, double w) {
  y = page_head(cr, x, y, w, "Session", NULL);
  const char *lab[] = {"Lock screen", "Suspend", "Log out", "Restart", "Shut down"};
  const char *ic[] = {"lock", "moon", "logout", "restart", "power"};
  int ids[] = {CC_LOCK, CC_SUSPEND, CC_LOGOUT, CC_REBOOT, CC_HALT};
  for (int i = 0; i < 5; i++) {
    gboolean h = cch(ids[i]), armed = confirm_id == ids[i] && g_get_monotonic_time() < confirm_until;
    if (h || armed) fill(cr, x - 4, y - 4, w + 8, 24, armed ? cfg.active : cfg.surface2, 1);
    if (armed) fill(cr, x - 4, y - 4, 2, 24, cfg.emph, 1);
    icon(cr, ic[i], x + 7, y + 7, 12, h || armed ? cfg.emph : cfg.icon, 1);
    char u[32]; up(u, lab[i], sizeof u);
    text(cr, x + 24, y + 1, MONO, 8.5, W_M, h || armed ? cfg.emph : cfg.text, 1, u, AL_L, 0);
    if (armed) text(cr, x + w, y + 2, MONO, 7.5, W_SB, cfg.emph, 1, "PRESS AGAIN TO CONFIRM", AL_R, 0);
    else if (i > 0) text(cr, x + w, y + 2, MONO, 7, W_N, cfg.dim, 1, "CONFIRM", AL_R, 0);
    item(ids[i], x - 4, y - 4, w + 8, 24);
    y += 26;
  }
  return y + 4;
}

static double last_h = 560;
static void cc_draw(Surf *s, cairo_t *cr) {
  (void)s;
  norder = 0;
  double w = 430, H = last_h;
  popover_bg(cr, w + 6, H + 6);
  hit(0, 0, w + 6, H + 6, HK_CC, CC_NONE);
  double ix = 3 + 12, iw = w - 24, yy = 3 + 12;
  switch (page) {
    case PG_NET: yy = page_net(cr, ix, yy, iw); break;
    case PG_AUDIO: yy = page_audio(cr, ix, yy, iw); break;
    case PG_WIDGETS: yy = page_widgets(cr, ix, yy, iw); break;
    case PG_SETTINGS: yy = page_settings(cr, ix, yy, iw); break;
    case PG_POWER: yy = page_power(cr, ix, yy, iw); break;
    case PG_REPOS: yy = page_repos(cr, ix, yy, iw); break;
    default: yy = page_main(cr, ix, yy, iw); break;
  }
  if (toast[0] && g_get_monotonic_time() < toast_until) {
    text(cr, ix, yy + 6, MONO, 7, W_N, cfg.support, 1, toast, AL_L, iw);
    yy += 16;
  }
  double nh = yy + 12 - 3;
  if ((int)nh != (int)last_h) { last_h = nh; surf_place(cc, cc->x, cc->y, (int)w + 6, (int)last_h + 6); }
  if (focus != CC_NONE) { gboolean ok = FALSE; for (int i = 0; i < norder; i++) ok |= order[i] == focus; if (!ok) focus = CC_NONE; }
}

/* ------------------------------------------------------------------ actions */
static gboolean bright_cb(gpointer u) {
  (void)u; bright_src = 0;
  if (pending_bright < 0 || S.bright_max <= 0) return G_SOURCE_REMOVE;
  char v[24]; g_snprintf(v, sizeof v, "%ld", MAX(1L, lround(pending_bright / 100.0 * S.bright_max)));
  const char *a[] = {"pkexec", "/usr/sbin/xfpm-power-backlight-helper", "--set-brightness", v, NULL};
  sh(a);
  pending_bright = -1;
  return G_SOURCE_REMOVE;
}
static void set_volume(int v) {
  S.vol = CLAMP(v, 0, 150); char b[16]; g_snprintf(b, sizeof b, "%d%%", S.vol);
  const char *a[] = {"pactl", "set-sink-volume", "@DEFAULT_SINK@", b, NULL}; sh(a);
  if (S.muted) { const char *m[] = {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "0", NULL}; sh(m); S.muted = FALSE; }
  surf_redraw(cc);
}
static void set_bright(int v) {
  S.bright = CLAMP(v, 1, 100); pending_bright = S.bright;
  if (bright_src) g_source_remove(bright_src);
  bright_src = g_timeout_add(140, bright_cb, NULL);
  surf_redraw(cc);
}
static void cfg_bool(const char *sec, const char *key, gboolean v) { md_config_set(sec, key, v ? "true" : "false", FALSE); }
static void step_setting(int i, int dir) {
  const Step *s = &ST[i];
  double v = CLAMP(step_val(i) + dir * s->step, s->min, s->max);
  char b[32];
  if (s->step < 1) g_ascii_formatd(b, sizeof b, "%.2f", v); else g_snprintf(b, sizeof b, "%.0f", v);
  md_config_set(s->sec, s->key, b, FALSE);
  /* apply immediately for display; the file monitor reloads everything a moment later */
  switch (i) { case 0: cfg.scale = v; break; case 1: cfg.sec_pct = v; break; case 2: cfg.system_refresh_s = v; break; case 3: cfg.fps = v; break; case 4: cfg.bars = v; break; default: cfg.quota_refresh_s = v; }
  surf_redraw(cc);
}
static gboolean confirm(int id) {
  if (confirm_id == id && g_get_monotonic_time() < confirm_until) { confirm_id = 0; return TRUE; }
  confirm_id = id; confirm_until = g_get_monotonic_time() + 4 * G_USEC_PER_SEC;
  surf_redraw(cc);
  return FALSE;
}
static void go(int p) { page = p; focus = CC_NONE; confirm_id = 0; surf_redraw(cc); }

static void activate(int id, int button) {
  if (id == CC_NONE) return;
  if (id == CC_BACK) { go(page == PG_REPOS || page == PG_WIDGETS || page == PG_SETTINGS || page == PG_NET || page == PG_AUDIO || page == PG_POWER ? PG_MAIN : PG_MAIN); return; }
  if (id == CC_WIFI) { const char *a[] = {"nmcli", "radio", "wifi", S.wifi_on ? "off" : "on", NULL}; sh(a); S.wifi_on = !S.wifi_on; refresh_soon(1500); }
  else if (id == CC_BT) { const char *a[] = {"bluetoothctl", "power", S.bt_on ? "off" : "on", NULL}; sh(a); S.bt_on = !S.bt_on; refresh_soon(1500); }
  else if (id == CC_NETPAGE) { go(PG_NET); if (S.wifi_on) { const char *a[] = {"nmcli", "device", "wifi", "rescan", NULL}; sh(a); refresh_soon(3500); } }
  else if (id == CC_MIC) { const char *a[] = {"pactl", "set-source-mute", "@DEFAULT_SOURCE@", "toggle", NULL}; sh(a); S.mic_muted = !S.mic_muted; }
  else if (id == CC_MUTE) { const char *a[] = {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle", NULL}; sh(a); S.muted = !S.muted; }
  else if (id == CC_FOCUS) { md_toggle_focus(); }
  else if (id == CC_DND) { S.dnd = !S.dnd; const char *a[] = {"xfconf-query", "-c", "xfce4-notifyd", "-p", "/do-not-disturb", "-n", "-t", "bool", "-s", S.dnd ? "true" : "false", NULL}; sh(a); }
  else if (id == CC_VOL) { if (button == 4) set_volume(S.vol + 5); else if (button == 5) set_volume(S.vol - 5); else go(PG_AUDIO); return; }
  else if (id == CC_BRIGHT) { if (button == 4) set_bright(S.bright + 5); else if (button == 5) set_bright(S.bright - 5); return; }
  else if (id == CC_OUTPUT) go(PG_AUDIO);
  else if (id == CC_PREV) music_cmd("Previous");
  else if (id == CC_PLAY) music_cmd("PlayPause");
  else if (id == CC_NEXT) music_cmd("Next");
  else if (id == CC_WIDGETS) go(PG_WIDGETS);
  else if (id == CC_SETTINGS) go(PG_SETTINGS);
  else if (id == CC_POWER) go(PG_POWER);
  else if (id == CC_REPOEDIT) go(PG_REPOS);
  else if (id >= CC_PROF0 && id <= CC_PROF2) {
    const char *pk[] = {"power-saver", "balanced", "performance"};
    const char *a[] = {"powerprofilesctl", "set", pk[id - CC_PROF0], NULL}; sh(a); g_strlcpy(S.profile, pk[id - CC_PROF0], sizeof S.profile);
  } else if (id >= CC_AGF0 && id <= CC_AGF2) {
    int k = id - CC_AGF0, best = -1;
    for (int i = 0; i < M.nsess; i++) if ((int)M.sess[i].kind == k && (best < 0 || M.sess[i].st == S_WAITING)) best = i;
    if (best >= 0) { Session s = M.sess[best]; cc_close(); if (!agent_focus(&s)) md_notify("focus", "MONO", "The session's terminal window could not be located."); }
    return;
  } else if (id >= CC_AGN0 && id <= CC_AGN2) { cc_close(); agent_launch(id - CC_AGN0, g_get_home_dir()); return; }
  else if (id >= CC_PJ0 && id <= CC_PJ9) {
    int i = id - CC_PJ0; if (i >= M.nproj) return;
    char path[256]; g_strlcpy(path, M.proj[i].path, sizeof path);
    cc_close();
    if (button == 3) md_spawn_in_dir(path, NULL);
    else { char *line = g_strdup_printf("%s %s", cfg.editor, path); char *q = g_shell_quote(path); g_free(line); line = g_strdup_printf("%s %s", cfg.editor, q); md_spawn_line(line); g_free(line); g_free(q); }
    return;
  } else if (id >= CC_NET0 && id <= CC_NET9) {
    int i = id - CC_NET0; if (i >= S.nnet) return;
    const char *ss = S.net_ssid[i];
    if (S.net_cur[i]) { const char *a[] = {"nmcli", "connection", "down", "id", ss, NULL}; sh(a); say("disconnecting…"); }
    else if (S.net_known[i]) { const char *a[] = {"nmcli", "connection", "up", "id", ss, NULL}; sh(a); say("connecting…"); }
    else if (!S.net_secure[i]) { const char *a[] = {"nmcli", "device", "wifi", "connect", ss, NULL}; sh(a); say("connecting…"); }
    else { char *q = g_shell_quote(ss), *c = g_strdup_printf("nmcli --ask device wifi connect %s", q); cc_close(); md_spawn_in_dir(g_get_home_dir(), c); g_free(c); g_free(q); return; }
    refresh_soon(4000);
  } else if (id >= CC_BTD0 && id <= CC_BTD9) {
    int i = id - CC_BTD0; if (i >= S.nbt) return;
    const char *a[] = {"bluetoothctl", S.bt_conn[i] ? "disconnect" : "connect", S.bt_mac[i], NULL}; sh(a);
    say(S.bt_conn[i] ? "disconnecting…" : "connecting…"); refresh_soon(4000);
  } else if (id == CC_NMEDIT) { const char *a[] = {"nm-connection-editor", NULL}; cc_close(); sh(a); return; }
  else if (id == CC_BTMGR) { const char *a[] = {"blueman-manager", NULL}; cc_close(); sh(a); return; }
  else if (id == CC_MIXER) { const char *a[] = {"pavucontrol", NULL}; cc_close(); sh(a); return; }
  else if (id >= CC_OUT0 && id <= CC_OUT9) {
    int i = id - CC_OUT0; if (i >= S.nout) return;
    const char *a[] = {"pactl", "set-default-sink", S.out_name[i], NULL}; sh(a); g_strlcpy(S.sink, S.out_name[i], sizeof S.sink); refresh_soon(600);
  } else if (id >= CC_W0 && id < CC_W0 + 6) {
    int i = id - CC_W0; gboolean *f = widget_flag(i); *f = !*f;
    cfg_bool(WK[i][0], WK[i][1], *f);
  } else if (id == CC_W0 + 6) { cfg.focus_hide_music = !cfg.focus_hide_music; cfg_bool("focus", "hide_music", cfg.focus_hide_music); }
  else if (id == CC_W0 + 7) { cfg.focus_dnd = !cfg.focus_dnd; cfg_bool("focus", "do_not_disturb", cfg.focus_dnd); }
  else if (id >= CC_S0 && id < CC_S0 + (int)G_N_ELEMENTS(ST)) { step_setting(id - CC_S0, button == 3 || button == 5 ? -1 : 1); return; }
  else if (id >= CC_S0 + 10 && id < CC_S0 + 16) { int i = id - CC_S0 - 10; gboolean *f = notif_flag(i); *f = !*f; cfg_bool("agents", NK[i], *f); agents_panel_update(); }
  else if (id == CC_RESET) { if (confirm(id)) { say(md_config_reset() ? "defaults restored (previous file kept as monodesk.toml.bak)" : "default config not found"); } return; }
  else if (id >= CC_RP0 && id <= CC_RP9) { int i = id - CC_RP0; if (i < M.nproj) repo_pin(M.proj[i].name, M.proj[i].path, !M.proj[i].pinned); }
  else if (id >= CC_RU0 && id <= CC_RU9) {
    int i = id - CC_RU0; if (i <= 0 || i >= M.nproj || !M.proj[i].pinned) return;
    /* swap with the previous pinned entry in repos.pinned */
    char **items = g_strsplit(cfg.repos_pinned, ";", -1); int n = g_strv_length(items);
    char *hp = path_home(M.proj[i].path); int at = -1;
    for (int k = 0; k < n; k++) { char *e = strchr(items[k], '='); if (e && !strcmp(g_strstrip(e + 1), hp)) at = k; }
    if (at > 0) { char *t = items[at]; items[at] = items[at - 1]; items[at - 1] = t; }
    GString *s = g_string_new(NULL);
    for (int k = 0; k < n; k++) { char *t = g_strstrip(items[k]); if (*t) g_string_append_printf(s, "%s%s", s->len ? "; " : "", t); }
    md_config_set("repos", "pinned", s->str, TRUE); g_strlcpy(cfg.repos_pinned, s->str, sizeof cfg.repos_pinned);
    g_string_free(s, TRUE); g_free(hp); g_strfreev(items);
    repos_refresh();
  } else if (id >= CC_LOCK && id <= CC_HALT) {
    if (id != CC_LOCK && !confirm(id)) return;
    cc_close();
    const char *lock[] = {"xflock4", NULL}, *susp[] = {"xfce4-session-logout", "--suspend", NULL}, *out[] = {"xfce4-session-logout", "--logout", "--fast", NULL},
               *reb[] = {"xfce4-session-logout", "--reboot", "--fast", NULL}, *halt[] = {"xfce4-session-logout", "--halt", "--fast", NULL};
    sh(id == CC_LOCK ? lock : id == CC_SUSPEND ? susp : id == CC_LOGOUT ? out : id == CC_REBOOT ? reb : halt);
    return;
  }
  surf_redraw(cc);
}

/* pointer on a segmented slider sets the value at the click position */
static void slider_at(int id) {
  const Hit *h = hit_find(cc, HK_CC, id);
  if (!h) return;
  gint px; GdkDevice *dev = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
  gdk_window_get_device_position(gtk_widget_get_window(cc->win), dev, &px, NULL, NULL);
  double f = CLAMP((px / cc->scale - h->x) / h->w, 0, 1);
  if (id == CC_VOL) set_volume((int)lround(f * 100)); else set_bright((int)lround(f * 100));
}
static void cc_act(Surf *s, int kind, int idx, int button, guint32 t) {
  (void)s; (void)t;
  if (kind < 0) { cc_close(); closed_at = g_get_monotonic_time(); return; }
  if (kind != HK_CC) return;
  if ((idx == CC_VOL || idx == CC_BRIGHT) && button == 1) { focus = idx; slider_at(idx); return; }
  if (button == 2) return;
  focus = idx;
  activate(idx, button);
}
static void move_focus(int d) {
  if (!norder) return;
  int at = -1;
  for (int i = 0; i < norder; i++) if (order[i] == focus) at = i;
  at = at < 0 ? (d > 0 ? 0 : norder - 1) : (at + d + norder) % norder;
  focus = order[at];
  surf_redraw(cc);
}
static gboolean cc_key(Surf *s, GdkEventKey *e) {
  (void)s;
  guint k = e->keyval;
  if (k == GDK_KEY_Escape) { if (page != PG_MAIN) go(PG_MAIN); else cc_close(); return TRUE; }
  if (k == GDK_KEY_BackSpace && page != PG_MAIN) { go(PG_MAIN); return TRUE; }
  if ((k == GDK_KEY_a || k == GDK_KEY_A) && (e->state & GDK_SUPER_MASK)) { cc_close(); return TRUE; }
  if (k == GDK_KEY_Tab || k == GDK_KEY_Down) { move_focus(1); return TRUE; }
  if (k == GDK_KEY_ISO_Left_Tab || k == GDK_KEY_Up) { move_focus(-1); return TRUE; }
  if (k == GDK_KEY_Left || k == GDK_KEY_Right) {
    int d = k == GDK_KEY_Right ? 1 : -1;
    if (focus == CC_VOL) set_volume(S.vol + 5 * d);
    else if (focus == CC_BRIGHT) set_bright(S.bright + 5 * d);
    else if (focus >= CC_S0 && focus < CC_S0 + (int)G_N_ELEMENTS(ST)) step_setting(focus - CC_S0, d);
    else move_focus(d);
    return TRUE;
  }
  if (k == GDK_KEY_Return || k == GDK_KEY_KP_Enter || k == GDK_KEY_space) { if (focus != CC_NONE) activate(focus, 1); return TRUE; }
  return TRUE;
}

/* ------------------------------------------------------------------ open / close */
static void place(void) {
  GdkRectangle scr = md_screen();
  int w = 436;
  surf_place(cc, scr.x + scr.width - (int)((w + 13) * cfg.scale), scr.y + cfg.panel_height + 6, w, (int)last_h + 6);
}
void cc_close(void) {
  if (!cc_is_open()) return;
  surf_show(cc, FALSE);
  if (bright_src) { g_source_remove(bright_src); bright_cb(NULL); }
  if (refresh_src) { g_source_remove(refresh_src); refresh_src = 0; }
  closed_at = g_get_monotonic_time();
}
static void cc_open(void) {
  board_close_overlays();
  page = PG_MAIN; focus = CC_NONE; confirm_id = 0; toast[0] = 0;
  if (!M.tel.nh && !M.tel.bat_ok) telemetry_sample();
  sys_refresh();
  place();
  surf_show(cc, TRUE);
  GdkWindow *gw = gtk_widget_get_window(cc->win);
  if (gw) gdk_window_focus(gw, GDK_CURRENT_TIME);
  surf_grab(cc);
}
void cc_toggle(void) {
  if (cc_is_open()) { cc_close(); return; }
  if (g_get_monotonic_time() - closed_at < 400000) return;   /* the click outside that closed it was on the panel button */
  cc_open();
}
void cc_init(void) {
  cc = surf_popup("monodesk-command-center", cc_draw, cc_act);
  cc->key = cc_key;
}
void cc_snapshot(cairo_t *cr) { surf_paint_to(cc, cr); }
/* monodesk-ctl qa cc | cc:net | cc:audio | cc:widgets | cc:settings | cc:power | cc:repos | off (no grab: screenshots) */
void cc_qa(const char *w) {
  if (!strcmp(w, "off")) { cc_close(); return; }
  if (!cc_is_open()) { page = PG_MAIN; sys_refresh(); place(); surf_show(cc, TRUE); }
  const char *c = strchr(w, ':');
  page = !c ? PG_MAIN : !strcmp(c + 1, "net") ? PG_NET : !strcmp(c + 1, "audio") ? PG_AUDIO : !strcmp(c + 1, "widgets") ? PG_WIDGETS :
         !strcmp(c + 1, "settings") ? PG_SETTINGS : !strcmp(c + 1, "power") ? PG_POWER : !strcmp(c + 1, "repos") ? PG_REPOS : PG_MAIN;
  focus = page == PG_MAIN ? CC_VOL : CC_NONE;
  surf_redraw(cc);
}
