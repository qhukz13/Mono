/* Concept A — Pure Minimal.
 * No surfaces, no separators, almost no labels. Agent activity lives inside the existing quota columns
 * (one dot per session). Projects are a quiet list on the right, under the notes. Details only on hover. */
#include "m2.h"
#include <math.h>
#include <string.h>

#define ST 0
#define LX 36

/* ------------------------------------------------------------------ quota + agent dots */
static void quota(cairo_t *cr, double x, double y) {
  double W = 280, cw = W / 3.0;
  for (int i = 0; i < 3; i++) {
    Quota *q = &M.quota[i];
    double cx = x + cw * i + cw / 2;
    gboolean hv = U.hk == HK_QUOTA && U.hi == i;
    logo(cr, agent_logo(i), cx - 8, y + 2, 16, hv ? T.emph : T.icon, 1);
    char buf[32]; g_snprintf(buf, sizeof buf, "%d", (int)floor(q->remaining + .5));
    int tw = text_w(cr, T.mono, 13, PANGO_WEIGHT_MEDIUM, buf), pw = text_w(cr, T.mono, 8, PANGO_WEIGHT_NORMAL, "%");
    double x0 = cx - (tw + pw + 1) / 2.0;
    text(cr, x0, y + 25, T.mono, 13, PANGO_WEIGHT_MEDIUM, q->remaining <= 15 ? T.emph : T.text, 1, buf, AL_L, 0);
    text(cr, x0 + tw + 1, y + 32, T.mono, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, "%", AL_L, 0);
    seg_bar(cr, cx - 29, y + 51, 59, 2, q->remaining / 100, 15, T.icon, T.active);
    char left[16]; fmt_left(q->resets - now_s(), left, sizeof left);
    g_snprintf(buf, sizeof buf, "%s · %s", q->win, left);
    text(cr, cx, y + 59, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_C, 0);
    /* agent sessions of this provider: one dot each (solid working · dim idle · ring waiting) */
    int n = 0, idx[8];
    for (int k = 0; k < M.nsess; k++) if ((int)M.sess[k].kind == i && n < 8) idx[n++] = k;
    double dx = cx - (n - 1) * 5.0;
    hit(cx - cw / 2, y, cw, 90, HK_QUOTA, i);
    for (int k = 0; k < n; k++) {
      gboolean hv2 = U.hk == HK_AGENT && U.hi == idx[k];
      state_glyph(cr, dx + k * 10, y + 82, hv2 ? 3.2 : 2.5, M.sess[idx[k]].st, 1);
      hit(dx + k * 10 - 5, y + 76, 10, 12, HK_AGENT, idx[k]);   /* each dot: click focuses that session */
    }
  }
}

/* ------------------------------------------------------------------ projects: names only */
static void projects(cairo_t *cr, double x, double y, double w) {
  text(cr, x + 12, y, T.sans, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "projects", AL_L, 0);
  y += 22;
  for (int i = 0; i < M.nproj && i < 6; i++) {
    Project *p = &M.proj[i];
    double ry = y + i * 22;
    gboolean hv = (U.hk == HK_PROJECT && U.hi == i) || U.menu_proj == i;
    gboolean dirty = p->modified || p->untracked || p->staged;
    AState as = S_OFFLINE; gboolean ag = FALSE;
    for (int k = 0; k < M.nsess; k++) if (!strcmp(M.sess[k].project, p->name)) { as = M.sess[k].st; ag = TRUE; }
    /* status mark: filled = uncommitted changes, hairline = clean */
    if (dirty) fill(cr, x + 1, ry + 6, 4, 4, hv ? T.emph : T.support, 1); else fill(cr, x + 1, ry + 8, 4, 1, T.inactive, 1);
    int nw = text(cr, x + 12, ry, T.sans, 9, PANGO_WEIGHT_NORMAL, hv ? T.emph : T.support, 1, p->name, AL_L, w - 40);
    if (ag) state_glyph(cr, x + 12 + nw + 8, ry + 8, 2, as, 1);
    if (hv) {   /* the only extra resting detail appears on hover */
      char c[32];
      if (dirty) g_snprintf(c, sizeof c, "%d changed", p->modified + p->staged + p->untracked); else g_strlcpy(c, "clean", sizeof c);
      text(cr, x + w, ry + 2, T.mono, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, c, AL_R, 0);
    }
    hit(x - 4, ry - 3, w + 8, 22, HK_PROJECT, i);
  }
}

/* ------------------------------------------------------------------ git: compact 26-week heatmap */
static void git(cairo_t *cr, double x, double y) {
  GitActivity *G = &M.git;
  int w = heatmap(cr, x, y, 26, 6, 3, ST, FALSE, FALSE);
  char buf[96];
  g_snprintf(buf, sizeof buf, "%d commits · %d-day streak", G->total_26w, G->streak);
  text(cr, x, y + 7 * 9 + 6, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_L, 0);
  hit(x, y + 7 * 9 + 2, w, 16, HK_GIT, 0);
}

/* ------------------------------------------------------------------ telemetry: three whispers */
static void telemetry(cairo_t *cr, double rx, double by) {
  Telemetry *t = &M.tel;
  const char *k[] = {"cpu", "mem", "temp"};
  double v[] = {t->cpu, t->mem, t->temp};
  const double *h[] = {t->cpu_h, t->mem_h, t->temp_h};
  double y = by - 3 * 20;
  for (int i = 0; i < 3; i++) {
    double ry = y + i * 20;
    gboolean hot = (i == 0 && t->cpu > 70) || (i == 1 && t->mem > 85) || (i == 2 && t->temp > 80);
    char buf[16];
    if (i == 2 && !t->temp_ok) g_strlcpy(buf, "—", sizeof buf); else g_snprintf(buf, sizeof buf, i == 2 ? "%d°" : "%d%%", (int)v[i]);
    text(cr, rx, ry, T.mono, 8, PANGO_WEIGHT_NORMAL, hot ? T.text : T.support, 1, buf, AL_R, 0);
    if (i != 2 || t->temp_ok) sparkline(cr, rx - 160, ry + 2, 118, 10, h[i], t->nh, 100, hot ? T.icon : T.support, hot ? 0.9 : 0.5, 0);
    text(cr, rx - 196, ry + 1, T.sans, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, k[i], AL_L, 0);
  }
  hit(rx - 200, y - 4, 200, 64, HK_TELEM, 0);
}

/* ------------------------------------------------------------------ Command Center: one flat sheet of rows */
static double row(cairo_t *cr, int id, double x, double y, double w, const char *ic, const char *label, const char *value, gboolean chevron) {
  gboolean hot = cc_hot(id);
  if (hot) fill(cr, x - 6, y, w + 12, 32, T.surface, 1);
  icon(cr, ic, x + 8, y + 16, 13, hot ? T.emph : T.support, 1);
  text(cr, x + 28, y + 8, T.sans, 9, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.text, 1, label, AL_L, 0);
  if (value) text(cr, x + w - (chevron ? 16 : 0), y + 9, T.sans, 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, value, AL_R, w - 140);
  if (chevron) icon(cr, "chev", x + w - 4, y + 16, 9, T.secondary, 1);
  cc_item(id, x - 6, y, w + 12, 32);
  return y + 32;
}
static double trow(cairo_t *cr, int id, double x, double y, double w, const char *ic, const char *label, gboolean on) {
  gboolean hot = cc_hot(id);
  if (hot) fill(cr, x - 6, y, w + 12, 32, T.surface, 1);
  icon(cr, ic, x + 8, y + 16, 13, on || hot ? T.emph : T.support, 1);
  text(cr, x + 28, y + 8, T.sans, 9, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.text, 1, label, AL_L, 0);
  toggle(cr, x + w - 22, y + 10, on, 0);
  cc_item(id, x - 6, y, w + 12, 32);
  return y + 32;
}
static double srow(cairo_t *cr, int id, double x, double y, double w, const char *ic, int v) {
  icon(cr, ic, x + 8, y + 16, 13, cc_hot(id) ? T.emph : T.support, 1);
  slider(cr, x + 30, y + 16, w - 64, v / 100.0, 0, cc_focused(id));
  char b[8]; g_snprintf(b, sizeof b, "%d", v);
  text(cr, x + w, y + 9, T.mono, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, b, AL_R, 0);
  cc_item(id, x + 30, y + 6, w - 64, 20);
  return y + 32;
}
double cc_page_audio(cairo_t *cr, int st, double x, double y, double w);
double cc_page_widgets(cairo_t *cr, int st, double x, double y, double w);
double cc_page_network(cairo_t *cr, int st, double x, double y, double w);

static void command_center(cairo_t *cr) {
  if (!U.cc_open) return;
  double w = 316, x = U.W - 36 - w, y = 36, pad = 16;
  static double last_h = 520;
  fill(cr, x, y, w, last_h, T.bg, 1);
  box(cr, x, y, w, last_h, gray(0x22), 1);
  hit(x, y, w, last_h, HK_CC, CC_NONE);
  double ix = x + pad, iw = w - 2 * pad, yy = y + 10;
  char buf[96];
  if (U.cc_page == CCP_WIDGETS) yy = cc_page_widgets(cr, ST, ix, yy + 6, iw);
  else if (U.cc_page == CCP_AUDIO) yy = cc_page_audio(cr, ST, ix, yy + 6, iw);
  else if (U.cc_page == CCP_NETWORK) yy = cc_page_network(cr, ST, ix, yy + 6, iw);
  else {
    yy = row(cr, CC_NETWORK, ix, yy, iw, "wifi", "Wi-Fi", M.sys.wifi_on ? M.sys.wifi : "off", TRUE);
    yy = trow(cr, CC_BT, ix, yy, iw, "bt", "Bluetooth", M.sys.bt_on);
    hl(cr, ix, yy + 4, iw, T.surface2, 1); yy += 9;
    yy = srow(cr, CC_VOL, ix, yy, iw, M.sys.muted ? "mute" : "vol", M.sys.vol);
    yy = srow(cr, CC_BRIGHT, ix, yy, iw, "sun", M.sys.bright);
    yy = row(cr, CC_OUTPUT, ix, yy, iw, "speaker", "Output", M.sys.outputs[M.sys.cur_output], TRUE);
    hl(cr, ix, yy + 4, iw, T.surface2, 1); yy += 9;
    yy = trow(cr, CC_FOCUS, ix, yy, iw, "moon", "Focus mode", U.focus_mode);
    yy = trow(cr, CC_DND, ix, yy, iw, "dnd", "Do not disturb", U.dnd);
    yy = trow(cr, CC_MIC, ix, yy, iw, M.sys.mic_muted ? "micoff" : "mic", "Microphone", !M.sys.mic_muted);
    hl(cr, ix, yy + 4, iw, T.surface2, 1); yy += 13;
    /* media: one line */
    g_snprintf(buf, sizeof buf, "%s — %s", M.music.title, M.music.artist);
    text(cr, ix + 2, yy + 4, T.sans, 8.5, PANGO_WEIGHT_NORMAL, M.music.playing ? T.text : T.secondary, 1, buf, AL_L, iw - 96);
    const char *mi[] = {"prev", M.music.playing ? "pause" : "play", "next"}; int mid[] = {CC_PREV, CC_PLAY, CC_NEXT};
    for (int i = 0; i < 3; i++) {
      double cx = ix + iw - 70 + i * 28;
      icon(cr, mi[i], cx, yy + 11, 11, cc_hot(mid[i]) ? T.emph : T.support, 1);
      cc_item(mid[i], cx - 11, yy, 22, 22);
    }
    yy += 30;
    hl(cr, ix, yy, iw, T.surface2, 1); yy += 5;
    /* agents: three logos with counts */
    int tot = 0;
    for (int k = 0; k < 3; k++) {
      int n = 0; for (int i = 0; i < M.nsess; i++) if ((int)M.sess[i].kind == k) n++;
      tot += n;
      double cx = ix + 2 + k * 58;
      logo(cr, agent_logo(k), cx, yy + 10, 12, n ? T.icon : T.inactive, 1);
      g_snprintf(buf, sizeof buf, "%d", n);
      text(cr, cx + 18, yy + 8, T.mono, 8.5, PANGO_WEIGHT_NORMAL, n ? T.text : T.inactive, 1, buf, AL_L, 0);
    }
    gboolean hot = cc_hot(CC_AGENTS);
    text(cr, ix + iw - 14, yy + 9, T.sans, 8.5, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.secondary, 1, tot ? "Sessions" : "No sessions", AL_R, 0);
    icon(cr, "chev", ix + iw - 4, yy + 16, 9, T.secondary, 1);
    cc_item(CC_AGENTS, ix - 6, yy, iw + 12, 32);
    yy += 32;
    yy = row(cr, CC_WIDGETS, ix, yy, iw, "layers", "Widgets", "6 of 6", TRUE);
    hl(cr, ix, yy + 4, iw, T.surface2, 1); yy += 12;
    /* footer */
    g_snprintf(buf, sizeof buf, "%d%%  ·  %s  ·  %s", M.sys.bat, M.sys.bat_state, M.sys.profile);
    text(cr, ix + 2, yy + 4, T.mono, 7.5, PANGO_WEIGHT_NORMAL, cc_hot(CC_PROFILE) ? T.emph : T.secondary, 1, buf, AL_L, 0);
    cc_item(CC_PROFILE, ix - 4, yy, iw - 60, 22);
    icon(cr, "gear", ix + iw - 32, yy + 10, 12, cc_hot(CC_SETTINGS) ? T.emph : T.secondary, 1);
    cc_item(CC_SETTINGS, ix + iw - 42, yy, 20, 22);
    icon(cr, "power", ix + iw - 6, yy + 10, 11, cc_hot(CC_POWER) ? T.emph : T.secondary, 1);
    cc_item(CC_POWER, ix + iw - 16, yy, 20, 22);
    yy += 22;
  }
  last_h = yy + 12 - y;
}

/* ------------------------------------------------------------------ composition */
void concept_a(cairo_t *cr) {
  int top = 28 + 28;
  GdkRectangle p = protected_rect();
  double rx = U.W - 36 - 280;                    /* right column (notes + projects) */
  if (!U.focus_mode) {
    if (U.widgets[0]) quota(cr, LX, top);
    if (U.widgets[3]) git(cr, LX + 10, U.H - 44 - 80);
    if (U.widgets[5]) notes_block(cr, rx, top, 280, ST);
    if (U.widgets[2]) projects(cr, rx, p.y + p.height / 2.0 - 80, 280);
    if (U.widgets[4]) telemetry(cr, U.W - 36, U.H - 44 - 18);
  }
  music_block(cr, U.W / 2.0, U.H - 44 - 116, U.W * 0.34, ST);
  if (!U.focus_mode) {
    pop_gitday(cr, ST);
    pop_project(cr, ST);
    pop_quota(cr, ST);
    pop_menu(cr, ST);
    pop_agents(cr, ST, LX + 290, top);
    pop_telem(cr, ST, U.W - 36, U.H - 44 - 84);
  }
  command_center(cr);
}
