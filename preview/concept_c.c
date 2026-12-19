/* Concept C — Industrial Terminal.
 * Numbered modules framed only by corner markers, a strict grid, IBM Plex Mono throughout, segmented
 * indicators and a dithered contribution map that echoes the wallpaper. Higher density, every number real. */
#include "m2.h"
#include <math.h>
#include <string.h>

#define ST 2
#define LX 40
#define LW 404
#define MONO T.mono

static void up(char *d, const char *s, size_t n) { g_strlcpy(d, s, n); for (char *c = d; *c; c++) *c = g_ascii_toupper(*c); }

/* module frame: corner markers + numbered header; returns content top */
static double module(cairo_t *cr, double x, double y, double w, double h, const char *num, const char *name, const char *status) {
  corners(cr, x - 8, y - 8, w + 16, h + 16, 5, T.inactive, 1);
  text(cr, x, y, MONO, 7, PANGO_WEIGHT_NORMAL, T.inactive, 1, num, AL_L, 0);
  text_sp(cr, x + 20, y, MONO, 7, PANGO_WEIGHT_MEDIUM, T.support, 1, name, AL_L, 1.0);
  if (status) text(cr, x + w, y, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, status, AL_R, 0);
  /* dotted rule: 1 px on, 2 px off — the wallpaper's dither, not a solid line */
  col(cr, T.border, 1);
  for (double i = 0; i < w; i += 3) cairo_rectangle(cr, floor(x + i), floor(y + 15), 1, 1);
  cairo_fill(cr);
  return y + 24;
}

/* ------------------------------------------------------------------ 01 AI: quota rows + session table */
static double ai(cairo_t *cr, double x, double y) {
  int act = 0, wait = 0;
  for (int i = 0; i < M.nsess; i++) { if (state_active(M.sess[i].st)) act++; if (M.sess[i].st == S_WAITING) wait++; }
  int rows = MIN(M.nsess, 5);
  double h = 24 + 3 * 20 + 14 + 16 + MAX(1, rows) * 17 + (M.nsess > 5 ? 16 : 0);
  char st[48]; g_snprintf(st, sizeof st, "SES %d · ACT %d · WAIT %d", M.nsess, act, wait);
  double yy = module(cr, x, y, LW, h, "01", "AGENTS / QUOTA", st);
  const char *nm[] = {"CLAUDE", "CODEX", "AGY"};
  for (int i = 0; i < 3; i++) {
    Quota *q = &M.quota[i];
    double ry = yy + i * 20;
    gboolean hv = U.hk == HK_QUOTA && U.hi == i;
    logo(cr, agent_logo(i), x, ry + 1, 12, hv ? T.emph : T.icon, 1);
    text(cr, x + 20, ry + 1, MONO, 7.5, PANGO_WEIGHT_MEDIUM, hv ? T.emph : T.support, 1, nm[i], AL_L, 0);
    seg_bar(cr, x + 80, ry + 3, 170, 7, q->remaining / 100, 25, q->remaining <= 15 ? T.emph : T.icon, T.active);
    char b[32]; g_snprintf(b, sizeof b, "%3d%%", (int)floor(q->remaining + .5));
    text(cr, x + 262, ry - 1, MONO, 9.5, PANGO_WEIGHT_MEDIUM, q->remaining <= 15 ? T.emph : T.text, 1, b, AL_L, 0);
    char left[16], ul[16]; fmt_left(q->resets - now_s(), left, sizeof left); up(ul, left, sizeof ul);
    char wl[8]; up(wl, q->win, sizeof wl);
    g_snprintf(b, sizeof b, "%s·%s", wl, ul);
    text(cr, x + LW, ry + 1, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, b, AL_R, 0);
    hit(x - 4, ry - 2, LW + 8, 20, HK_QUOTA, i);
  }
  yy += 3 * 20 + 10;
  const char *hd[] = {"ST", "AGENT", "PROJECT", "STATE"};
  double cx[] = {0, 20, 80, 236};
  for (int i = 0; i < 4; i++) text(cr, x + cx[i], yy, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, hd[i], AL_L, 0);
  text(cr, x + LW, yy, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "T+", AL_R, 0);
  hit(x, yy - 2, LW, 14, HK_AGENTS, 0);
  yy += 16;
  if (!M.nsess) text(cr, x + 20, yy, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "NO SESSIONS", AL_L, 0);
  for (int i = 0; i < rows; i++) {
    Session *s = &M.sess[i];
    double ry = yy + i * 17;
    gboolean hv = U.hk == HK_AGENT && U.hi == i;
    if (hv) fill(cr, x - 4, ry - 3, LW + 8, 17, T.surface2, 1);
    if (s->st == S_WAITING) fill(cr, x - 4, ry - 3, 2, 17, T.emph, 1);   /* attention bar instead of colour */
    state_glyph(cr, x + 4, ry + 5, 3, s->st, 1);
    text(cr, x + 20, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.icon, 1, nm[s->kind], AL_L, 0);
    text(cr, x + 80, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.text, 1, s->project, AL_L, 150);
    char sn[24]; up(sn, state_name(s->st), sizeof sn);
    text(cr, x + 236, ry - 1, MONO, 7.5, s->st == S_WAITING ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL,
         s->st == S_WAITING ? T.emph : state_active(s->st) ? T.support : T.secondary, 1, sn, AL_L, 120);
    char d[16], du[16]; fmt_dur(now_s() - s->started, d, sizeof d); up(du, d, sizeof du);
    text(cr, x + LW, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, du, AL_R, 0);
    hit(x - 4, ry - 3, LW + 8, 17, HK_AGENT, i);
  }
  if (M.nsess > 5) {
    char m[32]; g_snprintf(m, sizeof m, "+%d MORE", M.nsess - 5);
    text(cr, x + 20, yy + rows * 17, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, m, AL_L, 0);
    hit(x, yy + rows * 17 - 2, LW, 14, HK_AGENTS, 0);
  }
  return y + h;
}

/* ------------------------------------------------------------------ 02 REPOS */
static void repos(cairo_t *cr, double x, double y) {
  int n = MIN(M.nproj, 6), dirty = 0;
  for (int i = 0; i < n; i++) if (M.proj[i].modified || M.proj[i].untracked || M.proj[i].staged) dirty++;
  char st[32]; g_snprintf(st, sizeof st, "PIN %d · DIRTY %d", n, dirty);
  double h = 24 + 16 + n * 18;
  double yy = module(cr, x, y, LW, h, "02", "REPOSITORIES", st);
  const char *hd[] = {"", "NAME", "BRANCH", "!MOD", "?NEW", "↑↓", "AGE"};
  double cx[] = {0, 14, 136, 266, 304, 340, 0};
  for (int i = 1; i < 6; i++) text(cr, x + cx[i], yy, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, hd[i], AL_L, 0);
  text(cr, x + LW, yy, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, hd[6], AL_R, 0);
  yy += 16;
  for (int i = 0; i < n; i++) {
    Project *p = &M.proj[i];
    double ry = yy + i * 18;
    gboolean hv = (U.hk == HK_PROJECT && U.hi == i) || U.menu_proj == i;
    if (hv) { fill(cr, x - 4, ry - 3, LW + 8, 18, T.surface2, 1); fill(cr, x - 4, ry - 3, 2, 18, T.emph, 1); }
    gboolean d = p->modified || p->untracked || p->staged;
    if (d) fill(cr, x + 1, ry + 3, 5, 5, T.icon, 1); else box(cr, x + 1, ry + 3, 5, 5, T.inactive, 1);
    char nmu[48]; g_strlcpy(nmu, p->name, sizeof nmu);
    text(cr, x + 14, ry - 1, MONO, 8, PANGO_WEIGHT_MEDIUM, hv ? T.emph : T.text, 1, nmu, AL_L, 118);
    for (int k = 0; k < M.nsess; k++) if (!strcmp(M.sess[k].project, p->name)) { state_glyph(cr, x + 128, ry + 5, 2, M.sess[k].st, 1); break; }
    text(cr, x + 136, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, p->branch, AL_L, 122);
    char b[24];
    g_snprintf(b, sizeof b, "%d", p->modified + p->staged);
    text(cr, x + 266, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, p->modified + p->staged ? T.text : T.border, 1, b, AL_L, 0);
    g_snprintf(b, sizeof b, "%d", p->untracked);
    text(cr, x + 304, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, p->untracked ? T.support : T.border, 1, b, AL_L, 0);
    if (p->has_upstream) g_snprintf(b, sizeof b, "%d/%d", p->ahead, p->behind); else g_strlcpy(b, "—", sizeof b);
    text(cr, x + 340, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, p->ahead || p->behind ? T.support : T.border, 1, b, AL_L, 0);
    char a[16], au[16]; fmt_ago(p->last_commit, a, sizeof a); up(au, a, sizeof au);
    text(cr, x + LW, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, au, AL_R, 0);
    hit(x - 4, ry - 3, LW + 8, 18, HK_PROJECT, i);
  }
}

/* ------------------------------------------------------------------ 03 COMMITS */
static void commits(cairo_t *cr, double x, double y) {
  GitActivity *G = &M.git;
  double h = 24 + 14 + 7 * 8 + 30;
  char st[48]; g_snprintf(st, sizeof st, "LOCAL · %d REPOS · 48W", G->nrepos_scanned);
  double yy = module(cr, x, y, LW, h, "03", "COMMITS", st);
  heatmap(cr, x, yy, 48, 6, 2, ST, TRUE, TRUE);
  yy += 14 + 7 * 8 + 10;
  struct { const char *k; int v; const char *u; } S[] = {
    {"TOTAL/1Y", G->total_year, ""}, {"STREAK", G->streak, "D"}, {"LONGEST", G->longest, "D"}, {"ACTIVE", G->active_days, "D"}, {"7D", G->week_total, ""}};
  double sx = x;
  for (int i = 0; i < 5; i++) {
    int kw = text(cr, sx, yy + 2, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, S[i].k, AL_L, 0);
    char b[24]; g_snprintf(b, sizeof b, "%d%s", S[i].v, S[i].u);
    int vw = text(cr, sx + kw + 5, yy, MONO, 8.5, PANGO_WEIGHT_MEDIUM, T.text, 1, b, AL_L, 0);
    sx += kw + vw + 16;
  }
  hit(x, yy - 2, LW, 16, HK_GIT, 0);
}

/* ------------------------------------------------------------------ 05 SYSTEM */
static void system_(cairo_t *cr, double rx, double y, double w) {
  Telemetry *t = &M.tel;
  double x = rx - w, h = 24 + 14 + 7 * 8 + 30;
  char st[40]; g_snprintf(st, sizeof st, "%.2fGHZ · 2S", t->freq);
  double yy = module(cr, x, y, w, h, "05", "SYSTEM", st);
  const char *k[] = {"CPU", "MEM", "TMP"};
  double v[] = {t->cpu, t->mem, t->temp};
  for (int i = 0; i < 3; i++) {
    double ry = yy + i * 15;
    gboolean hot = (i == 0 && t->cpu > 70) || (i == 1 && t->mem > 85) || (i == 2 && t->temp > 80);
    text(cr, x, ry, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, k[i], AL_L, 0);
    if (i == 2 && !t->temp_ok) { text(cr, x + 30, ry, MONO, 7, PANGO_WEIGHT_NORMAL, T.inactive, 1, "NO SENSOR", AL_L, 0); continue; }
    seg_bar(cr, x + 30, ry + 2, 150, 6, v[i] / 100, 30, hot ? T.emph : T.icon, T.active);
    char b[24]; g_snprintf(b, sizeof b, i == 2 ? "%3d°C" : "%3d%%", (int)v[i]);
    text(cr, x + 188, ry - 2, MONO, 8.5, hot ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, b, AL_L, 0);
  }
  /* 60 s CPU history as stepped columns with a 50 % tick */
  double gx = x + 236, gy = yy, gw = w - 236, gh = 40;
  for (int i = 0; i <= 2; i++) fill(cr, gx - 3, gy + gh * i / 2.0, 2, 1, T.inactive, 1);
  sparkline(cr, gx, gy, gw, gh, t->cpu_h, t->nh, 100, t->cpu > 70 ? T.icon : T.secondary, 1, 2);
  text(cr, gx, gy + gh + 2, MONO, 6, PANGO_WEIGHT_NORMAL, T.inactive, 1, "CPU 60S", AL_L, 0);
  /* per-core + memory detail line */
  double ly = yy + 3 * 15 + 8;
  char b[64];
  for (int i = 0; i < t->ncores && i < 4; i++) {
    double cx = x + i * 56;
    text(cr, cx, ly - 1, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, (g_snprintf(b, sizeof b, "C%d", i), b), AL_L, 0);
    seg_bar(cr, cx + 14, ly + 1, 34, 5, t->core[i] / 100, 6, T.support, T.active);
  }
  g_snprintf(b, sizeof b, "MEM %.1f/%.1fG  SWP %.1fG", t->mem_total - t->mem_avail, t->mem_total, t->swap_used);
  text(cr, x, ly + 13, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, b, AL_L, 0);
  g_snprintf(b, sizeof b, "NET ↓%.0f ↑%.0fK", t->rx, t->tx);
  text(cr, x, ly + 26, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, b, AL_L, 0);
  if (M.sys.bat_ok) { g_snprintf(b, sizeof b, "BAT %d%% %s", M.sys.bat, M.sys.bat_state); char bu[32]; up(bu, b, sizeof bu); text(cr, x + 112, ly + 26, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, bu, AL_L, 0); }
  hit(x - 8, y - 8, w + 16, h + 16, HK_TELEM, 0);
}

/* ------------------------------------------------------------------ 04 NOTES (content unchanged, framed) */
static void notes(cairo_t *cr, double rx, double y, double w) {
  double x = rx - w;
  int lines = 1; for (const char *c = M.notes; *c; c++) if (*c == '\n') lines++;
  double h = 24 + (M.notes[0] ? lines * 20.5 + 6 : 24);
  module(cr, x, y, w, h, "04", "NOTES", M.notes[0] ? "INBOX.MD" : "EMPTY");
  notes_block(cr, x - 12, y + 20, w + 12, 1);
}

/* ------------------------------------------------------------------ Command Center: modular grid */
static void flag(cairo_t *cr, double x, double y, gboolean on, const char *a, const char *b) {
  const char *s = on ? a : b;
  int w = text_w(cr, MONO, 6.5, PANGO_WEIGHT_MEDIUM, s) + 10;
  if (on) fill(cr, x - w, y, w, 13, T.icon, 1); else box(cr, x - w, y, w, 13, T.border, 1);
  text(cr, x - w / 2.0, y + 1, MONO, 6.5, PANGO_WEIGHT_MEDIUM, on ? T.bg : T.secondary, 1, s, AL_C, 0);
}
static double cmod(cairo_t *cr, double x, double y, double w, double h, const char *name) {
  fill(cr, x, y, w, h, T.surface, 1);
  corners(cr, x, y, w, h, 4, T.inactive, 1);
  text_sp(cr, x + 10, y + 8, MONO, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, name, AL_L, 0.8);
  return y + 26;
}
static void cline(cairo_t *cr, int id, double x, double y, double w, const char *k, const char *v, gboolean on, const char *fa, const char *fb) {
  gboolean hot = cc_hot(id);
  if (hot) fill(cr, x - 4, y - 3, w + 8, 18, T.surface2, 1);
  text(cr, x, y, MONO, 7.5, PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, k, AL_L, 0);
  if (v) text(cr, x + 44, y, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, v, AL_L, w - 90);
  flag(cr, x + w, y - 1, on, fa, fb);
  cc_item(id, x - 4, y - 3, w + 8, 18);
}
double cc_page_audio(cairo_t *cr, int st, double x, double y, double w);
double cc_page_widgets(cairo_t *cr, int st, double x, double y, double w);
double cc_page_network(cairo_t *cr, int st, double x, double y, double w);

static void command_center(cairo_t *cr) {
  if (!U.cc_open) return;
  double w = 430, x = U.W - 16 - w, y = 36;
  static double last_h = 520;
  fill(cr, x, y, w, last_h, T.bg, 1);
  box(cr, x, y, w, last_h, T.border, 1);
  corners(cr, x - 3, y - 3, w + 6, last_h + 6, 8, T.support, 1);
  hit(x, y, w, last_h, HK_CC, CC_NONE);
  double ix = x + 12, iw = w - 24, yy = y + 12;
  char b[96], u[96];
  if (U.cc_page == CCP_NETWORK) yy = cc_page_network(cr, ST, ix, yy, iw);
  else if (U.cc_page == CCP_AUDIO) yy = cc_page_audio(cr, ST, ix, yy, iw);
  else if (U.cc_page == CCP_WIDGETS) yy = cc_page_widgets(cr, ST, ix, yy, iw);
  else {
    text_sp(cr, ix, yy, MONO, 8, PANGO_WEIGHT_MEDIUM, T.text, 1, "CONTROL", AL_L, 1.2);
    g_snprintf(b, sizeof b, "BAT %d%% · %s · %s", M.sys.bat, M.sys.bat_state, M.sys.profile); up(u, b, sizeof u);
    text(cr, ix + iw, yy + 1, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, u, AL_R, 0);
    yy += 22;
    double cw = (iw - 8) / 2, my;
    /* NET */
    my = cmod(cr, ix, yy, cw, 70, "NET");
    cline(cr, CC_NETWORK, ix + 10, my, cw - 20, "WLAN", M.sys.wifi_on ? M.sys.wifi : "—", M.sys.wifi_on, "ON", "OFF");
    cline(cr, CC_BT, ix + 10, my + 20, cw - 20, "BT", M.sys.bt_on ? "NO DEVICE" : "—", M.sys.bt_on, "ON", "OFF");
    /* SESSION */
    double sx = ix + cw + 8;
    my = cmod(cr, sx, yy, cw, 70, "SESSION");
    cline(cr, CC_FOCUS, sx + 10, my, cw - 20, "FOCUS", NULL, U.focus_mode, "ON", "OFF");
    cline(cr, CC_DND, sx + 10, my + 20, cw - 20, "DND", NULL, U.dnd, "ON", "OFF");
    yy += 78;
    /* AUDIO + DISPLAY */
    my = cmod(cr, ix, yy, iw, 92, "AUDIO / DISPLAY");
    const char *lab[] = {"VOL", "BRI"}; int ids[] = {CC_VOL, CC_BRIGHT}; int vals[] = {M.sys.vol, M.sys.bright};
    for (int i = 0; i < 2; i++) {
      double ry = my + i * 18;
      gboolean hot = cc_hot(ids[i]);
      text(cr, ix + 10, ry, MONO, 7.5, PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, lab[i], AL_L, 0);
      seg_bar(cr, ix + 44, ry + 2, iw - 110, 8, vals[i] / 100.0, 32, hot ? T.emph : T.icon, T.active);
      cc_item(ids[i], ix + 44, ry - 2, iw - 110, 16);
      g_snprintf(b, sizeof b, "%3d%%", vals[i]);
      text(cr, ix + iw - 10, ry, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.support, 1, b, AL_R, 0);
    }
    gboolean ho = cc_hot(CC_OUTPUT);
    if (ho) fill(cr, ix + 6, my + 36, iw - 12, 18, T.surface2, 1);
    text(cr, ix + 10, my + 39, MONO, 7.5, PANGO_WEIGHT_MEDIUM, ho ? T.emph : T.text, 1, "OUT", AL_L, 0);
    up(u, M.sys.outputs[M.sys.cur_output], sizeof u);
    text(cr, ix + 44, my + 39, MONO, 7, PANGO_WEIGHT_NORMAL, T.secondary, 1, u, AL_L, iw - 170);
    cc_item(CC_OUTPUT, ix + 6, my + 36, iw - 110, 18);
    cline(cr, CC_MIC, ix + iw - 86, my + 39, 76, "MIC", NULL, !M.sys.mic_muted, "LIVE", "MUTE");
    yy += 100;
    /* MEDIA */
    my = cmod(cr, ix, yy, iw, 54, "MEDIA");
    g_snprintf(b, sizeof b, "%s — %s", M.music.title, M.music.artist); up(u, b, sizeof u);
    text(cr, ix + 10, my - 2, MONO, 7.5, PANGO_WEIGHT_MEDIUM, T.text, 1, u, AL_L, iw - 120);
    seg_bar(cr, ix + 10, my + 15, iw - 120, 3, M.music.pos / M.music.len, 48, T.support, T.active);
    const char *mi[] = {"prev", M.music.playing ? "pause" : "play", "next"}; int mid[] = {CC_PREV, CC_PLAY, CC_NEXT};
    for (int i = 0; i < 3; i++) {
      double cx = ix + iw - 76 + i * 30;
      if (cc_hot(mid[i])) box(cr, cx - 11, my - 6, 22, 22, T.support, 1);
      icon(cr, mi[i], cx, my + 5, 10, cc_hot(mid[i]) ? T.emph : T.icon, 1);
      cc_item(mid[i], cx - 11, my - 6, 22, 22);
    }
    yy += 62;
    /* AGENTS + REPOS */
    my = cmod(cr, ix, yy, cw, 84, "AGENTS");
    const char *an[] = {"CLAUDE", "CODEX", "AGY"};
    for (int k = 0; k < 3; k++) {
      int n = 0, a = 0; for (int i = 0; i < M.nsess; i++) if ((int)M.sess[i].kind == k) { n++; if (state_active(M.sess[i].st)) a++; }
      double ry = my + k * 17;
      gboolean hot = cc_hot(CC_AG0 + k);
      if (hot) fill(cr, ix + 6, ry - 3, cw - 12, 17, T.surface2, 1);
      logo(cr, agent_logo(k), ix + 10, ry, 10, n ? T.icon : T.inactive, 1);
      text(cr, ix + 26, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.text, 1, an[k], AL_L, 0);
      g_snprintf(b, sizeof b, "%d/%d", a, n);
      text(cr, ix + 100, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, n ? T.support : T.inactive, 1, b, AL_L, 0);
      text(cr, ix + cw - 10, ry - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.secondary, 1, "+NEW", AL_R, 0);
      cc_item(CC_AG0 + k, ix + 6, ry - 3, cw - 12, 17);
    }
    my = cmod(cr, sx, yy, cw, 84, "REPOS");
    for (int i = 0; i < MIN(M.nproj, 6); i++) {
      double cx = sx + 10 + (i % 2) * ((cw - 20) / 2), cy = my + (i / 2) * 17;
      gboolean hot = cc_hot(CC_PJ0 + i);
      if (hot) fill(cr, cx - 4, cy - 3, (cw - 20) / 2, 17, T.surface2, 1);
      gboolean d = M.proj[i].modified || M.proj[i].untracked || M.proj[i].staged;
      if (d) fill(cr, cx, cy + 3, 4, 4, T.support, 1); else box(cr, cx, cy + 3, 4, 4, T.inactive, 1);
      text(cr, cx + 9, cy - 1, MONO, 7, PANGO_WEIGHT_NORMAL, hot ? T.emph : T.icon, 1, M.proj[i].name, AL_L, (cw - 20) / 2 - 14);
      cc_item(CC_PJ0 + i, cx - 4, cy - 3, (cw - 20) / 2, 17);
    }
    yy += 92;
    /* POWER */
    my = cmod(cr, ix, yy, iw, 48, "POWER");
    seg_bar(cr, ix + 10, my + 1, 80, 8, M.sys.bat / 100.0, 10, T.icon, T.active);
    g_snprintf(b, sizeof b, "%d%%", M.sys.bat);
    text(cr, ix + 96, my - 1, MONO, 7.5, PANGO_WEIGHT_NORMAL, T.text, 1, b, AL_L, 0);
    const char *pf[] = {"SAV", "BAL", "PRF"}; const char *pk[] = {"power-saver", "balanced", "performance"};
    double px = ix + 140;
    for (int i = 0; i < 3; i++) {
      gboolean on = !strcmp(M.sys.profile, pk[i]);
      if (on) fill(cr, px, my - 3, 34, 15, T.icon, 1); else box(cr, px, my - 3, 34, 15, T.border, 1);
      text(cr, px + 17, my - 1, MONO, 6.5, PANGO_WEIGHT_MEDIUM, on ? T.bg : T.secondary, 1, pf[i], AL_C, 0);
      px += 36;
    }
    if (cc_hot(CC_PROFILE)) box(cr, ix + 138, my - 5, 112, 19, T.support, 1);
    cc_item(CC_PROFILE, ix + 138, my - 5, 112, 19);
    const char *ic[] = {"layers", "gear", "power"}; int iid[] = {CC_WIDGETS, CC_SETTINGS, CC_POWER};
    for (int i = 0; i < 3; i++) {
      double cx = ix + iw - 70 + i * 28;
      if (cc_hot(iid[i])) box(cr, cx - 10, my - 6, 20, 20, T.support, 1);
      icon(cr, ic[i], cx, my + 4, 11, cc_hot(iid[i]) ? T.emph : T.secondary, 1);
      cc_item(iid[i], cx - 10, my - 6, 20, 20);
    }
    yy += 48;
  }
  last_h = yy + 12 - y;
}

/* ------------------------------------------------------------------ composition: strict grid */
void concept_c(cairo_t *cr) {
  int top = 28 + 34;
  double bottom = U.H - 44 - 124;
  if (!U.focus_mode) {
    double y = top;
    if (U.widgets[0] || U.widgets[1]) y = ai(cr, LX, y) + 34;
    if (U.widgets[2]) repos(cr, LX, y);
    if (U.widgets[3]) commits(cr, LX, bottom);
    if (U.widgets[5]) notes(cr, U.W - 40, top, 300);
    if (U.widgets[4]) system_(cr, U.W - 40, bottom, 340);
  }
  music_block(cr, U.W / 2.0, U.H - 44 - 116, U.W * 0.34, ST);
  if (!U.focus_mode) {
    pop_gitday(cr, ST);
    pop_project(cr, ST);
    pop_quota(cr, ST);
    pop_menu(cr, ST);
    pop_agents(cr, ST, LX + LW + 20, top);
    pop_telem(cr, ST, U.W - 40, bottom - 16);
  }
  command_center(cr);
}
