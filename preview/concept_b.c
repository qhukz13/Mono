/* Concept B — Developer Workstation.
 * Transparent surfaces, fine horizontal separators, labelled groups, one left column with a shared
 * left edge (quota → agents → projects), heatmap bottom-left, telemetry bottom-right aligned to it. */
#include "m2.h"
#include <math.h>
#include <string.h>

#define LX 40
#define LW 300
#define ST 1

static int section(cairo_t *cr, double x, double y, double w, const char *label, const char *meta) {
  text_sp(cr, x, y, T.sans, 7, PANGO_WEIGHT_SEMIBOLD, T.secondary, 1, label, AL_L, 1.4);
  if (meta) text(cr, x + w, y, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, meta, AL_R, 0);
  hl(cr, x, y + 16, w, T.active, 1);
  return y + 24;
}

/* ------------------------------------------------------------------ quota (existing widget, +12 %) */
static void quota(cairo_t *cr, double x, double y) {
  double cw = LW / 3.0;
  for (int i = 0; i < 3; i++) {
    Quota *q = &M.quota[i];
    double cx = x + cw * i + cw / 2;
    gboolean hv = U.hk == HK_QUOTA && U.hi == i;
    logo(cr, agent_logo(i), cx - 8.5, y + 2, 17, hv ? T.emph : T.icon, 1);
    char buf[32]; g_snprintf(buf, sizeof buf, "%d", (int)floor(q->remaining + .5));
    gboolean low = q->remaining <= 15;
    int tw = text_w(cr, T.mono, 13.5, PANGO_WEIGHT_MEDIUM, buf), pw = text_w(cr, T.mono, 8, PANGO_WEIGHT_NORMAL, "%");
    double x0 = cx - (tw + pw + 1) / 2.0;
    text(cr, x0, y + 25, T.mono, 13.5, low ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_MEDIUM, low ? T.emph : T.text, 1, buf, AL_L, 0);
    text(cr, x0 + tw + 1, y + 32, T.mono, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, "%", AL_L, 0);
    seg_bar(cr, cx - 31, y + 53, 63, 2, q->remaining / 100, 16, T.icon, T.active);
    char left[16]; fmt_left(q->resets - now_s(), left, sizeof left);
    g_snprintf(buf, sizeof buf, "%s · %s", q->win, left);
    text(cr, cx, y + 61, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_C, 0);
    hit(cx - cw / 2, y, cw, 76, HK_QUOTA, i);
  }
}

/* ------------------------------------------------------------------ agent sessions */
static double agents(cairo_t *cr, double x, double y) {
  int act = 0, wait = 0;
  for (int i = 0; i < M.nsess; i++) { if (state_active(M.sess[i].st)) act++; if (M.sess[i].st == S_WAITING) wait++; }
  char meta[48];
  if (!M.nsess) g_strlcpy(meta, "none running", sizeof meta);
  else if (wait) g_snprintf(meta, sizeof meta, "%d active · %d waiting", act, wait);
  else g_snprintf(meta, sizeof meta, "%d active · %d idle", act, M.nsess - act);
  hit(x, y - 2, LW, 18, HK_AGENTS, 0);
  y = section(cr, x, y, LW, "AGENTS", meta);
  if (!M.nsess) {
    text(cr, x, y + 2, T.sans, 9, PANGO_WEIGHT_NORMAL, T.inactive, 1, "No agent sessions", AL_L, 0);
    return y + 24;
  }
  int shown = MIN(M.nsess, 4);
  for (int i = 0; i < shown; i++) {
    Session *s = &M.sess[i];
    double ry = y + i * 24;
    gboolean hv = U.hk == HK_AGENT && U.hi == i;
    if (hv) fill(cr, x - 6, ry - 3, LW + 12, 23, T.surface, 0.9);
    state_glyph(cr, x + 4, ry + 8, 3.5, s->st, 1);
    logo(cr, agent_logo(s->kind), x + 16, ry + 2, 12, T.support, 1);
    text(cr, x + 36, ry, T.sans, 9.5, PANGO_WEIGHT_MEDIUM, T.text, 1, s->project, AL_L, 142);
    text(cr, x + 186, ry + 1, T.sans, 8.5, s->st == S_WAITING ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL,
         s->st == S_WAITING ? T.emph : state_active(s->st) ? T.support : T.secondary, 1, state_name(s->st), AL_L, 90);
    char d[16]; fmt_dur(now_s() - s->started, d, sizeof d);
    text(cr, x + LW, ry + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, d, AL_R, 0);
    hit(x - 6, ry - 3, LW + 12, 24, HK_AGENT, i);
  }
  double yy = y + shown * 24;
  if (M.nsess > shown) {
    char more[32]; g_snprintf(more, sizeof more, "+%d more", M.nsess - shown);
    text(cr, x + 36, yy, T.sans, 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, more, AL_L, 0);
    hit(x, yy - 2, LW, 18, HK_AGENTS, 0);
    yy += 20;
  }
  return yy;
}

/* ------------------------------------------------------------------ projects */
static gboolean project_has_agent(const Project *p, AState *st) {
  for (int i = 0; i < M.nsess; i++) if (!strcmp(M.sess[i].project, p->name)) { *st = M.sess[i].st; return TRUE; }
  return FALSE;
}
static void projects(cairo_t *cr, double x, double y) {
  char meta[32]; g_snprintf(meta, sizeof meta, "%d pinned", M.nproj);
  y = section(cr, x, y, LW, "PROJECTS", meta);
  for (int i = 0; i < M.nproj && i < 6; i++) {
    Project *p = &M.proj[i];
    double ry = y + i * 25;
    gboolean hv = (U.hk == HK_PROJECT && U.hi == i) || U.menu_proj == i;
    if (hv) fill(cr, x - 6, ry - 4, LW + 12, 24, T.surface, 0.9);
    gboolean dirty = p->modified || p->untracked || p->staged;
    if (dirty) fill(cr, x + 1, ry + 5, 6, 6, T.icon, 1); else box(cr, x + 1, ry + 5, 6, 6, T.inactive, 1);
    text(cr, x + 16, ry, T.sans, 9.5, PANGO_WEIGHT_MEDIUM, hv ? T.emph : T.text, 1, p->name, AL_L, 142);
    AState as;
    if (project_has_agent(p, &as)) state_glyph(cr, x + 168, ry + 8, 2.5, as, 1);
    text(cr, x + 180, ry + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, p->branch, AL_L, 72);
    char c[24];
    if (dirty) {
      double rx = x + LW;
      if (p->untracked) { g_snprintf(c, sizeof c, "?%d", p->untracked); rx -= text(cr, rx, ry + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, c, AL_R, 0) + 6; }
      if (p->modified + p->staged) { g_snprintf(c, sizeof c, "!%d", p->modified + p->staged); text(cr, rx, ry + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.support, 1, c, AL_R, 0); }
    } else text(cr, x + LW, ry + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "clean", AL_R, 0);
    hit(x - 6, ry - 4, LW + 12, 25, HK_PROJECT, i);
  }
}

/* ------------------------------------------------------------------ git activity */
static void git(cairo_t *cr, double x, double y) {
  GitActivity *G = &M.git;
  char meta[64]; g_snprintf(meta, sizeof meta, "local git · %d repositories", G->nrepos_scanned);
  double w = 52 * 9 - 2 + 14;
  hit(x, y - 2, w, 18, HK_GIT, 0);
  y = section(cr, x, y, w, "ACTIVITY", meta);
  heatmap(cr, x, y, 52, 7, 2, ST, TRUE, TRUE);
  double sy = y + 14 + 63 + 9;
  char buf[96];
  int tw = text(cr, x, sy, T.mono, 11, PANGO_WEIGHT_MEDIUM, T.text, 1, (g_snprintf(buf, sizeof buf, "%d", G->total_year), buf), AL_L, 0);
  int t2 = text(cr, x + tw + 5, sy + 3, T.sans, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, "commits this year", AL_L, 0);
  double sx = x + tw + 5 + t2 + 22;
  tw = text(cr, sx, sy, T.mono, 11, PANGO_WEIGHT_MEDIUM, T.text, 1, (g_snprintf(buf, sizeof buf, "%d", G->streak), buf), AL_L, 0);
  t2 = text(cr, sx + tw + 5, sy + 3, T.sans, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, G->streak == 1 ? "day streak" : "day streak", AL_L, 0);
  sx += tw + 5 + t2 + 22;
  tw = text(cr, sx, sy, T.mono, 11, PANGO_WEIGHT_MEDIUM, T.text, 1, (g_snprintf(buf, sizeof buf, "%d", G->week_total), buf), AL_L, 0);
  text(cr, sx + tw + 5, sy + 3, T.sans, 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, "this week", AL_L, 0);
  heat_legend(cr, x + w - 5 * 9 + 2, sy + 5, 7, ST);
}

/* ------------------------------------------------------------------ telemetry */
static void telemetry(cairo_t *cr, double rx, double y) {
  Telemetry *t = &M.tel;
  double w = 300, x = rx - w;
  hit(x, y - 4, w, 124, HK_TELEM, 0);
  y = section(cr, x, y, w, "SYSTEM", t->temp_ok ? "i5-4210M · 60 s" : "i5-4210M · no temp sensor");
  struct { const char *k; double v, max; const double *h; char val[16], sub[24]; } R[3] = {
    {"CPU", t->cpu, 100, t->cpu_h, "", ""}, {"Memory", t->mem, 100, t->mem_h, "", ""}, {"Temp", t->temp, 100, t->temp_h, "", ""}};
  g_snprintf(R[0].val, 16, "%d%%", (int)t->cpu); g_snprintf(R[0].sub, 24, "%.1f GHz", t->freq);
  g_snprintf(R[1].val, 16, "%d%%", (int)t->mem); g_snprintf(R[1].sub, 24, "%.1f / %.0f G", t->mem_total - t->mem_avail, t->mem_total);
  if (t->temp_ok) { g_snprintf(R[2].val, 16, "%d°", (int)t->temp); g_strlcpy(R[2].sub, "package", 24); }
  else { g_strlcpy(R[2].val, "—", 16); g_strlcpy(R[2].sub, "unavailable", 24); }
  for (int i = 0; i < 3; i++) {
    double ry = y + i * 32;
    gboolean hot = (i == 0 && t->cpu > 70) || (i == 1 && t->mem > 85) || (i == 2 && t->temp > 80);
    text(cr, x, ry + 4, T.sans, 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, R[i].k, AL_L, 0);
    text(cr, x + 58, ry + 1, T.mono, 12, hot ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, R[i].val, AL_L, 0);
    if (i != 2 || t->temp_ok) sparkline(cr, x + 110, ry + 1, 120, 20, R[i].h, t->nh, R[i].max, hot ? T.text : T.support, hot ? 0.95 : 0.7, 1);
    else hl(cr, x + 110, ry + 12, 120, T.active, 1);
    text(cr, x + w, ry + 5, T.mono, 7, PANGO_WEIGHT_NORMAL, T.inactive, 1, R[i].sub, AL_R, 0);
  }
}

/* ------------------------------------------------------------------ Command Center */
static void tile(cairo_t *cr, int id, double x, double y, double w, double h, const char *ic, const char *t1, const char *t2, gboolean on) {
  gboolean hot = cc_hot(id);
  fill(cr, x, y, w, h, on ? gray(0x1e) : T.surface, 1);
  if (hot) box(cr, x, y, w, h, cc_focused(id) ? T.support : T.border, 1);
  icon(cr, ic, x + 20, y + h / 2, 15, on ? T.emph : T.secondary, 1);
  text(cr, x + 38, y + 11, T.sans, 9, PANGO_WEIGHT_MEDIUM, on ? T.emph : T.icon, 1, t1, AL_L, w - 46);
  text(cr, x + 38, y + 27, T.sans, 7.5, PANGO_WEIGHT_NORMAL, on ? T.support : T.inactive, 1, t2, AL_L, w - 46);
  cc_item(id, x, y, w, h);
}
static double card(cairo_t *cr, double x, double y, double w, double h) { fill(cr, x, y, w, h, T.surface, 1); return y; }

double cc_page_audio(cairo_t *cr, int st, double x, double y, double w);
double cc_page_widgets(cairo_t *cr, int st, double x, double y, double w);
double cc_page_network(cairo_t *cr, int st, double x, double y, double w);

static void command_center(cairo_t *cr) {
  if (!U.cc_open) return;
  double w = 384, x = U.W - 12 - w, y = 34, pad = 12;
  static double last_h = 560;
  fill(cr, x, y, w, last_h, T.bg, 1);
  box(cr, x, y, w, last_h, T.border, 1);
  hit(x, y, w, last_h, HK_CC, CC_NONE);
  double yy = y + pad, iw = w - 2 * pad, ix = x + pad;
  char buf[96];
  if (U.cc_page == CCP_AUDIO) yy = cc_page_audio(cr, ST, ix, yy, iw);
  else if (U.cc_page == CCP_WIDGETS) yy = cc_page_widgets(cr, ST, ix, yy, iw);
  else if (U.cc_page == CCP_NETWORK) yy = cc_page_network(cr, ST, ix, yy, iw);
  else {
    text(cr, ix, yy + 1, T.sans, 10.5, PANGO_WEIGHT_MEDIUM, T.text, 1, "Control Center", AL_L, 0);
    g_snprintf(buf, sizeof buf, "%d%% · %s", M.sys.bat, M.sys.bat_state);
    icon(cr, "gear", ix + iw - 8, yy + 9, 13, cc_hot(CC_SETTINGS) ? T.emph : T.secondary, 1);
    cc_item(CC_SETTINGS, ix + iw - 18, yy - 1, 20, 20);
    text(cr, ix + iw - 26, yy + 3, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_R, 0);
    icon(cr, "bolt", ix + iw - 32 - text_w(cr, T.mono, 7.5, PANGO_WEIGHT_NORMAL, buf), yy + 9, 9, T.secondary, 1);
    yy += 30;
    double tw = (iw - 8) / 2, th = 46;
    tile(cr, CC_WIFI, ix, yy, tw, th, "wifi", "Wi-Fi", M.sys.wifi_on ? M.sys.wifi : "Off", M.sys.wifi_on);
    tile(cr, CC_BT, ix + tw + 8, yy, tw, th, "bt", "Bluetooth", M.sys.bt_on ? "On · no device" : "Off", M.sys.bt_on);
    yy += th + 8;
    tile(cr, CC_FOCUS, ix, yy, tw, th, "moon", "Focus mode", U.focus_mode ? "Widgets hidden" : "Off", U.focus_mode);
    tile(cr, CC_DND, ix + tw + 8, yy, tw, th, "dnd", "Do not disturb", U.dnd ? "Notifications paused" : "Off", U.dnd);
    yy += th + 12;
    /* sound + display */
    card(cr, ix, yy, iw, 102);
    icon(cr, M.sys.muted ? "mute" : "vol", ix + 18, yy + 18, 14, T.icon, 1);
    slider(cr, ix + 38, yy + 18, iw - 96, M.sys.vol / 100.0, 1, cc_focused(CC_VOL));
    cc_item(CC_VOL, ix + 38, yy + 8, iw - 96, 20);
    g_snprintf(buf, sizeof buf, "%d%%", M.sys.vol);
    text(cr, ix + iw - 46, yy + 11, T.mono, 8, PANGO_WEIGHT_NORMAL, T.support, 1, buf, AL_L, 0);
    icon(cr, "chev", ix + iw - 12, yy + 18, 10, cc_hot(CC_OUTPUT) ? T.emph : T.secondary, 1);
    text(cr, ix + 38, yy + 30, T.sans, 7.5, PANGO_WEIGHT_NORMAL, cc_hot(CC_OUTPUT) ? T.text : T.secondary, 1, M.sys.outputs[M.sys.cur_output], AL_L, iw - 100);
    cc_item(CC_OUTPUT, ix + 34, yy + 28, iw - 34, 16);
    icon(cr, "sun", ix + 18, yy + 62, 14, T.icon, 1);
    slider(cr, ix + 38, yy + 62, iw - 96, M.sys.bright / 100.0, 1, cc_focused(CC_BRIGHT));
    cc_item(CC_BRIGHT, ix + 38, yy + 52, iw - 96, 20);
    g_snprintf(buf, sizeof buf, "%d%%", M.sys.bright);
    text(cr, ix + iw - 46, yy + 55, T.mono, 8, PANGO_WEIGHT_NORMAL, T.support, 1, buf, AL_L, 0);
    icon(cr, M.sys.mic_muted ? "micoff" : "mic", ix + 18, yy + 86, 12, T.secondary, 1);
    text(cr, ix + 38, yy + 80, T.sans, 8, PANGO_WEIGHT_NORMAL, T.support, 1, M.sys.mic_muted ? "Microphone muted" : "Microphone live", AL_L, 0);
    toggle(cr, ix + iw - 36, yy + 80, !M.sys.mic_muted, 1);
    cc_item(CC_MIC, ix + iw - 40, yy + 76, 32, 20);
    yy += 102 + 8;
    /* media */
    card(cr, ix, yy, iw, 52);
    text(cr, ix + 12, yy + 10, T.sans, 9, PANGO_WEIGHT_MEDIUM, T.text, 1, M.music.title, AL_L, iw - 130);
    text(cr, ix + 12, yy + 26, T.sans, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, M.music.artist, AL_L, iw - 130);
    const char *mi[] = {"prev", M.music.playing ? "pause" : "play", "next"}; int mid[] = {CC_PREV, CC_PLAY, CC_NEXT};
    for (int i = 0; i < 3; i++) {
      double cx = ix + iw - 86 + i * 32;
      icon(cr, mi[i], cx, yy + 22, 12, cc_hot(mid[i]) ? T.emph : i == 1 ? T.text : T.support, 1);
      cc_item(mid[i], cx - 12, yy + 10, 24, 24);
    }
    hl(cr, ix + 12, yy + 44, iw - 24, T.active, 1); hl(cr, ix + 12, yy + 44, (iw - 24) * M.music.pos / M.music.len, T.support, 1);
    yy += 52 + 8;
    /* agents */
    card(cr, ix, yy, iw, 40);
    text_sp(cr, ix + 12, yy + 13, T.sans, 7, PANGO_WEIGHT_SEMIBOLD, T.secondary, 1, "AGENTS", AL_L, 1.2);
    cc_item(CC_AGENTS, ix, yy, 70, 40);
    for (int k = 0; k < 3; k++) {
      int n = 0, a = 0; for (int i = 0; i < M.nsess; i++) if ((int)M.sess[i].kind == k) { n++; if (state_active(M.sess[i].st) || M.sess[i].st == S_WAITING) a++; }
      double cx = ix + 82 + k * 78;
      gboolean hot = cc_hot(CC_AG0 + k);
      logo(cr, agent_logo(k), cx, yy + 13, 13, hot ? T.emph : n ? T.icon : T.inactive, 1);
      g_snprintf(buf, sizeof buf, "%d", n);
      text(cr, cx + 19, yy + 11, T.mono, 9, PANGO_WEIGHT_MEDIUM, n ? T.text : T.inactive, 1, buf, AL_L, 0);
      if (a) state_glyph(cr, cx + 33, yy + 20, 2.5, S_RUNNING, 1);
      icon(cr, "plus", cx + 48, yy + 20, 8, hot ? T.emph : T.inactive, 1);
      cc_item(CC_AG0 + k, cx - 4, yy + 6, 60, 28);
    }
    yy += 40 + 8;
    /* projects */
    card(cr, ix, yy, iw, 66);
    text_sp(cr, ix + 12, yy + 9, T.sans, 7, PANGO_WEIGHT_SEMIBOLD, T.secondary, 1, "PROJECTS", AL_L, 1.2);
    double cw = (iw - 24 - 12) / 3;
    for (int i = 0; i < MIN(M.nproj, 6); i++) {
      double cx = ix + 12 + (i % 3) * (cw + 6), cy = yy + 26 + (i / 3) * 20;
      gboolean hot = cc_hot(CC_PJ0 + i);
      if (hot) fill(cr, cx - 4, cy - 2, cw + 2, 18, T.surface2, 1);
      gboolean dirty = M.proj[i].modified || M.proj[i].untracked || M.proj[i].staged;
      if (dirty) fill(cr, cx, cy + 5, 4, 4, T.support, 1); else box(cr, cx, cy + 5, 4, 4, T.inactive, 1);
      text(cr, cx + 10, cy, T.sans, 8, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.icon, 1, M.proj[i].name, AL_L, cw - 14);
      cc_item(CC_PJ0 + i, cx - 4, cy - 2, cw + 2, 18);
    }
    yy += 66 + 10;
    /* footer: power profile · widgets · power */
    const char *pf[] = {"Saver", "Balanced", "Performance"}; const char *pk[] = {"power-saver", "balanced", "performance"};
    double px = ix;
    for (int i = 0; i < 3; i++) {
      gboolean on = !strcmp(M.sys.profile, pk[i]);
      int tw2 = text_w(cr, T.sans, 8, PANGO_WEIGHT_NORMAL, pf[i]) + 16;
      fill(cr, px, yy, tw2, 22, on ? gray(0x1e) : T.surface, 1);
      text(cr, px + 8, yy + 4, T.sans, 8, on ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL, on ? T.emph : T.secondary, 1, pf[i], AL_L, 0);
      px += tw2 + 1;
    }
    if (cc_hot(CC_PROFILE)) box(cr, ix, yy, px - ix - 1, 22, T.support, 1);
    cc_item(CC_PROFILE, ix, yy, px - ix, 22);
    icon(cr, "layers", ix + iw - 90, yy + 11, 13, cc_hot(CC_WIDGETS) ? T.emph : T.secondary, 1);
    text(cr, ix + iw - 78, yy + 4, T.sans, 8, PANGO_WEIGHT_NORMAL, cc_hot(CC_WIDGETS) ? T.emph : T.secondary, 1, "Widgets", AL_L, 0);
    cc_item(CC_WIDGETS, ix + iw - 100, yy, 70, 22);
    icon(cr, "power", ix + iw - 6, yy + 11, 12, cc_hot(CC_POWER) ? T.emph : T.secondary, 1);
    cc_item(CC_POWER, ix + iw - 16, yy, 20, 22);
    yy += 22;
  }
  last_h = yy + pad - y;
}

/* ------------------------------------------------------------------ composition */
void concept_b(cairo_t *cr) {
  int top = 28 + 28;
  int bottom_y = U.H - 44 - 123;                 /* shared top line of the bottom band */
  if (!U.focus_mode) {
    if (U.widgets[0]) quota(cr, LX, top);
    double y = top + 94;
    if (U.widgets[1]) y = agents(cr, LX, y) + 22;
    if (U.widgets[2]) projects(cr, LX, y + 4);
    if (U.widgets[3]) git(cr, LX, bottom_y);
    if (U.widgets[5]) notes_block(cr, U.W - 40 - 300, top, 300, ST);
    if (U.widgets[4]) telemetry(cr, U.W - 40, bottom_y);
  }
  music_block(cr, U.W / 2.0, U.H - 44 - 116, U.W * 0.34, ST);
  if (!U.focus_mode) {
    pop_gitday(cr, ST);
    pop_project(cr, ST);
    pop_quota(cr, ST);
    pop_menu(cr, ST);
    pop_agents(cr, ST, LX + LW + 16, top + 94);
    pop_telem(cr, ST, U.W - 40, bottom_y - 12);
  }
  command_center(cr);
}
