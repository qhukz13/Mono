/* monodesk — MONO 2.0 "Industrial Terminal" board: modules 01 AGENTS/QUOTA, 02 REPOSITORIES, 03 COMMITS,
 * 05 SYSTEM (04 NOTES is notes.c, the spectrum is music.c). Each module is one transparent desktop window that is
 * redrawn only when its data changes. Popovers and menus share one popup surface. Visual reference: Concept C
 * (preview/concept_c.c, design-review/shots/C-*). */
#include "ui.h"
#include <math.h>
#include <string.h>

#define LX 40
#define LW 404
#define SYS_W 340
#define PAD 12          /* window margin around module content (corner markers sit 8 px outside it) */

enum { HK_NONE, HK_MOD01, HK_QUOTA, HK_QLOGO, HK_SESS, HK_SESSHDR, HK_MOD02, HK_REPO, HK_MOD03, HK_DAY, HK_STATS,
       HK_MOD05, HK_MENU = 20, HK_LAUNCH, HK_PSESS, HK_OVR, HK_POPBODY, HK_SRC };
enum { P_NONE, P_QUOTA, P_REPO, P_DAY, P_OVERVIEW, P_SYSTEM, P_SESSIONS, P_AGENTMENU, P_CTXMENU };

static Surf *m01, *m02, *m03, *m05, *pop;
static gboolean active;
static GitActivity *act_src(void) { return cfg.commits_github ? &M.gh : &M.git; }   /* what module 03 shows */
static int pop_kind, pop_idx, menu_sel;
static gboolean pop_pinned;
static guint hover_src, hide_src;
static int pend_kind, pend_idx; static Surf *pend_surf;

static double SW(void) { return md_screen().width / cfg.scale; }
static double SH(void) { return md_screen().height / cfg.scale; }
static int top_y(void) { return cfg.panel_height + 34; }
static double bottom_y(void) { return SH() - cfg.margin_bottom - 124; }

/* ================================================================== 01 AGENTS / QUOTA */
static int rows01(void) { return MIN(M.nsess, 5); }
static double h01(void) { return 25 + 3 * 20 + 10 + 16 + MAX(1, rows01()) * 17 + (M.nsess > 5 ? 16 : 0); }

#define H01_MAX (25 + 3 * 20 + 10 + 16 + 5 * 17 + 16)   /* five sessions + the "N more" line */
static void draw01(Surf *s, cairo_t *cr) {
  (void)s;
  double x = PAD, y = PAD;
  int act = 0, wait = 0;
  for (int i = 0; i < M.nsess; i++) { if (state_active(M.sess[i].st)) act++; if (M.sess[i].st == S_WAITING) wait++; }
  char st[48]; g_snprintf(st, sizeof st, "SES %d · ACT %d · WAIT %d", M.nsess, act, wait);
  double yy = module_frame(cr, x, y, LW, h01(), "01", "AGENTS / QUOTA", st, HK_MOD01);
  for (int i = 0; i < 3; i++) {
    const MdProvider *p = quota_provider(i);
    const MdQWin *q = quota_primary(i);
    gboolean stale = quota_stale(i), hv = hot(HK_QUOTA, i), hl_ = hot(HK_QLOGO, i);
    double ry = yy + i * 20;
    if (hv || hl_) fill(cr, x - 4, ry - 3, LW + 8, 20, cfg.surface2, 1);
    logo(cr, p->logo, x, ry + 1, 12, hl_ ? cfg.emph : cfg.icon, 1);
    text(cr, x + 20, ry + 1, MONO, 8, W_M, hl_ ? cfg.emph : hv ? cfg.text : cfg.support, 1, agent_short(i), AL_L, 0);
    hit(x - 4, ry - 3, 76, 20, HK_QLOGO, i);
    double rem = q ? q->remaining : -1;
    gboolean low = q && rem <= 15;
    seg_bar(cr, x + 80, ry + 3, 170, 7, rem < 0 ? 0 : rem / 100, 25, stale ? cfg.sec : low ? cfg.emph : cfg.icon, cfg.active);
    char b[48];
    if (q) g_snprintf(b, sizeof b, "%3d%%", (int)floor(rem + .5)); else g_strlcpy(b, "  —", sizeof b);
    text(cr, x + 262, ry - 1, MONO, 10, low ? W_SB : W_M, !q ? cfg.dim : stale ? cfg.sec : low ? cfg.emph : cfg.text, 1, b, AL_L, 0);
    if (q && q->resets_at > 0) {
      char left[16], ul[16], wl[8]; fmt_left(q->resets_at - now_s(), left, sizeof left); up(ul, left, sizeof ul);
      up(wl, quota_short_label(q), sizeof wl);
      g_snprintf(b, sizeof b, "%s%s%s", wl, wl[0] ? "·" : "", ul);
    } else if (q) up(b, quota_short_label(q), sizeof b);
    else up(b, p->busy ? "reading" : p->status == QST_ERROR ? "n/a" : "waiting", sizeof b);
    if (stale) { char t[48]; g_snprintf(t, sizeof t, "STALE·%s", b); g_strlcpy(b, t, sizeof b); }
    text(cr, x + LW, ry + 1, MONO, 7.5, W_N, cfg.sec, 1, b, AL_R, 0);
    hit(x + 76, ry - 3, LW - 72, 20, HK_QUOTA, i);
  }
  yy += 3 * 20 + 10;
  const char *hd[] = {"ST", "AGENT", "PROJECT", "STATE"};
  double cx[] = {0, 20, 80, 236};
  gboolean hh = hot(HK_SESSHDR, 0);
  for (int i = 0; i < 4; i++) text(cr, x + cx[i], yy, MONO, 7, W_N, hh ? cfg.sec : cfg.dim, 1, hd[i], AL_L, 0);
  text(cr, x + LW, yy, MONO, 7, W_N, hh ? cfg.sec : cfg.dim, 1, "T+", AL_R, 0);
  hit(x - 4, yy - 3, LW + 8, 15, HK_SESSHDR, 0);
  yy += 16;
  if (!M.nsess) text(cr, x + 20, yy, MONO, 8, W_N, cfg.dim, 1, "NO SESSIONS", AL_L, 0);
  int rows = rows01();
  for (int i = 0; i < rows; i++) {
    Session *se = &M.sess[i];
    double ry = yy + i * 17;
    gboolean hv = hot(HK_SESS, i), w = se->st == S_WAITING;
    if (hv || w) fill(cr, x - 4, ry - 3, LW + 8, 17, w && !hv ? cfg.surface : cfg.surface2, 1);
    if (w) fill(cr, x - 4, ry - 3, 2, 17, cfg.emph, 1);     /* attention bar instead of colour */
    state_glyph(cr, x + 4, ry + 5, 3, se->st, 1);
    text(cr, x + 20, ry - 1, MONO, 8, W_N, cfg.icon, 1, agent_short(se->kind), AL_L, 0);
    text(cr, x + 80, ry - 1, MONO, 8, W_N, cfg.text, 1, se->project, AL_L, 148);
    char sn[24]; up(sn, state_name(se->st), sizeof sn);
    text(cr, x + 236, ry - 1, MONO, 8, w ? W_SB : W_N, w ? cfg.emph : state_active(se->st) ? cfg.support : cfg.sec, 1, sn, AL_L, 120);
    char d[16], du[16]; fmt_dur(now_s() - se->started, d, sizeof d); up(du, d, sizeof du);
    text(cr, x + LW, ry - 1, MONO, 8, W_N, cfg.sec, 1, se->started ? du : "—", AL_R, 0);
    hit(x - 4, ry - 3, LW + 8, 17, HK_SESS, i);
  }
  if (M.nsess > 5) {
    char m[32]; g_snprintf(m, sizeof m, "+%d MORE", M.nsess - 5);
    text(cr, x + 20, yy + rows * 17, MONO, 7.5, W_N, hot(HK_SESSHDR, 1) ? cfg.emph : cfg.sec, 1, m, AL_L, 0);
    hit(x - 4, yy + rows * 17 - 3, LW + 8, 15, HK_SESSHDR, 1);
  }
}

/* ================================================================== 02 REPOSITORIES */
static double h02(void) { return 25 + 16 + MAX(1, M.nproj) * 18; }
static void draw02(Surf *s, cairo_t *cr) {
  (void)s;
  double x = PAD, y = PAD;
  int dirty = 0, pinned = 0;
  for (int i = 0; i < M.nproj; i++) { if (M.proj[i].modified || M.proj[i].untracked || M.proj[i].staged) dirty++; if (M.proj[i].pinned) pinned++; }
  gboolean gh = cfg.github_on;   /* extra column: open pull requests / issues */
  char st[32]; g_snprintf(st, sizeof st, "PIN %d · DIRTY %d", pinned, dirty);
  double yy = module_frame(cr, x, y, LW, h02(), "02", "REPOSITORIES", st, HK_MOD02);
  const char *hd[] = {"NAME", "BRANCH", "!MOD", "?NEW", "↑↓", "PR/IS"};
  double cx[] = {14, 136, gh ? 238 : 266, gh ? 272 : 304, gh ? 304 : 340, 346};
  for (int i = 0; i < (gh ? 6 : 5); i++) text(cr, x + cx[i], yy, MONO, 7, W_N, cfg.dim, 1, hd[i], AL_L, 0);
  text(cr, x + LW, yy, MONO, 7, W_N, cfg.dim, 1, "AGE", AL_R, 0);
  yy += 16;
  if (!M.nproj) text(cr, x + 14, yy, MONO, 8, W_N, cfg.dim, 1, "READING REPOSITORIES…", AL_L, 0);
  for (int i = 0; i < M.nproj; i++) {
    Project *p = &M.proj[i];
    double ry = yy + i * 18;
    gboolean hv = hot(HK_REPO, i) || ((pop_kind == P_AGENTMENU || pop_kind == P_CTXMENU) && pop_idx == i);
    if (hv) { fill(cr, x - 4, ry - 3, LW + 8, 18, cfg.surface2, 1); fill(cr, x - 4, ry - 3, 2, 18, cfg.emph, 1); }
    gboolean d = p->modified || p->untracked || p->staged;
    if (d) fill(cr, x + 1, ry + 3, 5, 5, cfg.icon, 1); else box(cr, x + 1, ry + 3, 5, 5, cfg.dim, 1);
    text(cr, x + 14, ry - 1, MONO, 8.5, W_M, hv ? cfg.emph : p->pinned ? cfg.text : cfg.icon, 1, p->name, AL_L, 110);
    for (int k = 0; k < M.nsess; k++) if (!strcmp(M.sess[k].project, p->name)) { state_glyph(cr, x + 128, ry + 5, 2.5, M.sess[k].st, 1); break; }
    if (!p->ok) { text(cr, x + 136, ry - 1, MONO, 8, W_N, cfg.dim, 1, "—", AL_L, 0); hit(x - 4, ry - 3, LW + 8, 18, HK_REPO, i); continue; }
    text_mid(cr, x + 136, ry - 1, MONO, 8, W_N, cfg.sec, 1, p->detached ? "(detached)" : p->branch, AL_L, gh ? 94 : 122);
    char b[24];
    g_snprintf(b, sizeof b, "%d", p->modified + p->staged);
    text(cr, x + cx[2], ry - 1, MONO, 8, W_N, p->modified + p->staged ? cfg.text : cfg.border, 1, b, AL_L, 0);
    g_snprintf(b, sizeof b, "%d", p->untracked);
    text(cr, x + cx[3], ry - 1, MONO, 8, W_N, p->untracked ? cfg.support : cfg.border, 1, b, AL_L, 0);
    if (p->has_upstream) g_snprintf(b, sizeof b, "%d/%d", p->ahead, p->behind); else g_strlcpy(b, "—", sizeof b);
    text(cr, x + cx[4], ry - 1, MONO, 8, W_N, p->ahead || p->behind ? cfg.support : cfg.border, 1, b, AL_L, 0);
    const GhRepo *gr = gh ? github_repo(p) : NULL;
    if (gr) g_snprintf(b, sizeof b, "%d/%d", gr->prs, gr->issues); else g_strlcpy(b, "—", sizeof b);
    if (gh) text(cr, x + cx[5], ry - 1, MONO, 8, W_N, gr && (gr->prs || gr->issues) ? cfg.support : cfg.border, 1, b, AL_L, 0);
    char a[16], au[16]; fmt_ago(p->last_commit, a, sizeof a); up(au, a, sizeof au);
    text(cr, x + LW, ry - 1, MONO, 8, W_N, cfg.sec, 1, au, AL_R, 0);
    hit(x - 4, ry - 3, LW + 8, 18, HK_REPO, i);
  }
}

/* ================================================================== 03 COMMITS */
static int heatmap(cairo_t *cr, double x, double y, int weeks, int cell, int gap) {
  GitActivity *G = act_src();
  int pitch = cell + gap;
  int first = G->today_idx - (weeks - 1) * 7 - (G->today_idx % 7);
  double ox = x + 16, oy = y + 14;
  const char *dn[] = {"M", "", "W", "", "F", "", ""};
  for (int r = 0; r < 7; r++) if (*dn[r]) text(cr, x, oy + r * pitch + cell / 2.0 - 6, MONO, 7, W_N, cfg.dim, 1, dn[r], AL_L, 0);
  char lastm[8] = "";
  MdRGB empty = gray(0x2e), on = cfg.icon, top = cfg.text;
  for (int w = 0; w < weeks; w++) {
    int d0 = first + w * 7;
    if (d0 >= 0 && G->ready) {
      char buf[16]; day_date(d0, buf, sizeof buf, FALSE);
      int dd = atoi(buf); char *sp = strchr(buf, ' ');
      if (sp && dd <= 7 && strcmp(sp + 1, lastm) && w < weeks - 2) {
        g_strlcpy(lastm, sp + 1, sizeof lastm);
        char u[8]; up(u, sp + 1, sizeof u);
        text(cr, ox + w * pitch, y - 1, MONO, 7, W_N, cfg.dim, 1, u, AL_L, 0);
      }
    }
    for (int r = 0; r < 7; r++) {
      int d = d0 + r;
      if (d < 0 || d > G->today_idx) continue;
      int lv = G->ready ? heat_level(G, G->count[d]) : 0;
      double cx = ox + w * pitch, cy = oy + r * pitch;
      if (lv == 0) fill(cr, cx + cell / 2 - 1, cy + cell / 2 - 1, 2, 2, empty, 1);
      else { col(cr, lv == 4 ? top : on, 1); dither_cell(cr, cx, cy, cell, lv); cairo_fill(cr); }
      if (d == G->today_idx) box(cr, cx - 1, cy - 1, cell + 2, cell + 2, cfg.support, 1);
      if (hot(HK_DAY, d) || (pop_kind == P_DAY && pop_idx == d && pop_pinned)) box(cr, cx - 2, cy - 2, cell + 4, cell + 4, cfg.emph, 1);
      hit(cx - gap / 2.0, cy - gap / 2.0, pitch, pitch, HK_DAY, d);
    }
  }
  return 16 + weeks * pitch - gap;
}
static void draw03(Surf *s, cairo_t *cr) {
  (void)s;
  GitActivity *G = act_src();
  double x = PAD, y = PAD, h = 25 + 14 + 7 * 8 + 30;
  char st[48];
  gboolean gh = cfg.commits_github;
  if (gh && M.gh_err[0]) g_snprintf(st, sizeof st, G->ready ? "%s · CACHED" : "%s", M.gh_err);
  else if (G->ready) g_snprintf(st, sizeof st, "%d REPOS · 48W", G->nrepos_scanned); else g_strlcpy(st, G->scanning ? "SCANNING…" : "48W", sizeof st);
  double yy = module_frame(cr, x, y, LW, h, "03", gh ? "CONTRIBUTIONS" : "COMMITS", NULL, HK_MOD03);
  double rx = x + LW;
  if (cfg.github_on) {   /* source switch: the active one is bright and underlined */
    gboolean hs = hot(HK_SRC, 0);
    const char *nm[] = {"GITHUB", "LOCAL"};
    double end = rx;
    for (int i = 0; i < 2; i++) {
      gboolean on = (i == 0) == gh;
      int tw = text_w(cr, MONO, 7.5, on ? W_M : W_N, nm[i]);
      text(cr, rx, y, MONO, 7.5, on ? W_M : W_N, on ? cfg.text : hs ? cfg.support : cfg.dim, 1, nm[i], AL_R, 0);
      if (on) fill(cr, rx - tw, y + 12, tw, 1, cfg.text, 1);
      rx -= tw;
      if (i == 0) { text(cr, rx - 4, y, MONO, 7.5, W_N, cfg.dim, 1, "/", AL_R, 0); rx -= 13; }
    }
    hit(rx - 4, y - 6, end - rx + 8, 22, HK_SRC, 0);
    rx -= 14;
  } else { text(cr, rx, y, MONO, 7.5, W_N, cfg.sec, 1, "LOCAL", AL_R, 0); rx -= 44; }
  text(cr, rx, y, MONO, 7.5, W_N, cfg.sec, 1, st, AL_R, 0);
  heatmap(cr, x, yy, 48, 6, 2);
  yy += 14 + 7 * 8 + 10;
  struct { const char *k; int v; const char *u; } S[] = {
    {"TOTAL/1Y", G->total_year, ""}, {"STREAK", G->streak, "D"}, {"LONGEST", G->longest, "D"}, {"ACTIVE", G->active_days, "D"}, {"7D", G->week_total, ""}};
  double sx = x;
  gboolean hv = hot(HK_STATS, 0);
  for (int i = 0; i < 5; i++) {
    int kw = text(cr, sx, yy + 2, MONO, 7, W_N, hv ? cfg.sec : cfg.dim, 1, S[i].k, AL_L, 0);
    char b[24]; g_snprintf(b, sizeof b, "%d%s", S[i].v, S[i].u);
    int vw = text(cr, sx + kw + 5, yy, MONO, 9, W_M, hv ? cfg.emph : cfg.text, 1, G->ready ? b : "—", AL_L, 0);
    sx += kw + vw + 16;
  }
  hit(x - 4, yy - 3, LW + 8, 18, HK_STATS, 0);
}

/* ================================================================== 05 SYSTEM */
static void draw05(Surf *s, cairo_t *cr) {
  (void)s;
  Telemetry *t = &M.tel;
  double w = SYS_W, x = PAD, y = PAD, h = 25 + 14 + 7 * 8 + 30;
  char st[40]; g_snprintf(st, sizeof st, "%.2fGHZ · %dS", t->freq, cfg.system_refresh_s);
  double yy = module_frame(cr, x, y, w, h, "05", "SYSTEM", st, HK_MOD05);
  const char *k[] = {"CPU", "MEM", "TMP"};
  double v[] = {t->cpu, t->mem, t->temp};
  for (int i = 0; i < 3; i++) {
    double ry = yy + i * 15;
    gboolean hotv = (i == 0 && t->cpu > 70) || (i == 1 && t->mem > 85) || (i == 2 && t->temp > 80);
    text(cr, x, ry, MONO, 7.5, W_N, cfg.sec, 1, k[i], AL_L, 0);
    if (i == 2 && !t->temp_ok) { text(cr, x + 30, ry, MONO, 7.5, W_N, cfg.dim, 1, "NO SENSOR", AL_L, 0); continue; }
    seg_bar(cr, x + 30, ry + 2, 150, 6, v[i] / 100, 30, hotv ? cfg.emph : cfg.icon, cfg.active);
    char b[24]; g_snprintf(b, sizeof b, i == 2 ? "%3d°C" : "%3d%%", (int)lround(v[i]));
    text(cr, x + 188, ry - 2, MONO, 9, hotv ? W_SB : W_M, hotv ? cfg.emph : cfg.text, 1, b, AL_L, 0);
  }
  double gx = x + 236, gy = yy, gw = w - 236, gh = 40;
  for (int i = 0; i <= 2; i++) fill(cr, gx - 3, gy + gh * i / 2.0, 2, 1, cfg.dim, 1);
  fill(cr, gx, gy + gh, gw, 1, cfg.active, 1);
  sparkline_steps(cr, gx, gy, gw, gh, t->cpu_h, t->nh, 100, t->cpu > 70 ? cfg.icon : cfg.sec);
  text(cr, gx, gy + gh + 3, MONO, 6.5, W_N, cfg.dim, 1, "CPU 60S", AL_L, 0);
  double ly = yy + 3 * 15 + 8;
  char b[64];
  for (int i = 0; i < t->ncores && i < 4; i++) {
    double cx = x + i * 56;
    g_snprintf(b, sizeof b, "C%d", i);
    text(cr, cx, ly - 1, MONO, 7, W_N, cfg.dim, 1, b, AL_L, 0);
    seg_bar(cr, cx + 15, ly + 1, 34, 5, t->core[i] / 100, 6, cfg.support, cfg.active);
  }
  g_snprintf(b, sizeof b, "MEM %.1f/%.1fG  SWP %.1fG", t->mem_total - t->mem_avail, t->mem_total, t->swap_used);
  text(cr, x, ly + 13, MONO, 7, W_N, cfg.sec, 1, b, AL_L, 0);
  g_snprintf(b, sizeof b, "NET ↓%.0f ↑%.0fK", t->rx, t->tx);
  text(cr, x, ly + 26, MONO, 7, W_N, cfg.sec, 1, b, AL_L, 0);
  if (t->bat_ok) {
    char bu[40]; g_snprintf(b, sizeof b, "BAT %d%% %s", t->bat, t->bat_state); up(bu, b, sizeof bu);
    text(cr, x + 120, ly + 26, MONO, 7, W_N, cfg.sec, 1, bu, AL_L, w - 120);
  }
  hit(x - 8, y - 8, w + 16, h + 16, HK_MOD05, 0);
}

/* ================================================================== popovers */
static void ptitle(cairo_t *cr, double x, double y, const char *s) { char u[96]; up(u, s, sizeof u); text_sp(cr, x, y, MONO, 8.5, W_M, cfg.text, 1, u, AL_L, 0.8); }
static double kv(cairo_t *cr, double x, double y, double w, const char *k, const char *v) {
  char u[48]; up(u, k, sizeof u);
  text(cr, x, y, MONO, 7.5, W_N, cfg.sec, 1, u, AL_L, 0);
  text(cr, x + w, y, MONO, 8, W_N, cfg.icon, 1, v, AL_R, w - 90);
  return y + 16;
}
static double sep(cairo_t *cr, double x, double y, double w) { hl(cr, x, y, w, cfg.active, 1); return y + 8; }

static void P_quota(cairo_t *cr, int i, double *ow, double *oh) {
  const MdProvider *p = quota_provider(i);
  double w = 280, x = 15, yy = 14, iw = w - 30;
  ptitle(cr, x, yy, p->name);
  if (p->account[0]) text(cr, x + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, p->account, AL_R, 120);
  yy = sep(cr, x, yy + 22, iw);
  const char *lastgroup = "";
  char buf[128];
  for (int k = 0; k < p->nwin; k++) {
    const MdQWin *q = &p->win[k];
    if (q->group[0] && strcmp(q->group, lastgroup)) {
      lastgroup = q->group;
      char u[48]; up(u, q->group, sizeof u);
      text(cr, x, yy, MONO, 7, W_N, cfg.dim, 1, u, AL_L, iw); yy += 14;
    }
    gboolean valid = q->remaining >= 0 && !(q->resets_at > 0 && q->resets_at <= now_s());
    char u[48]; up(u, q->label, sizeof u);
    text(cr, x, yy, MONO, 8, W_N, cfg.support, 1, u, AL_L, iw - 80);
    if (valid) g_snprintf(buf, sizeof buf, "%d%% LEFT", (int)floor(q->remaining + .5)); else g_strlcpy(buf, q->remaining < 0 ? "UNKNOWN" : "RESET PASSED", sizeof buf);
    text(cr, x + iw, yy, MONO, 8, W_M, valid ? cfg.text : cfg.dim, 1, buf, AL_R, 0);
    yy += 15;
    seg_bar(cr, x, yy, iw, 3, valid ? q->remaining / 100 : 0, (int)(iw / 4), cfg.icon, cfg.active);
    yy += 7;
    if (q->resets_at > 0) {
      char left[16]; fmt_left(q->resets_at - now_s(), left, sizeof left);
      GDateTime *dt = g_date_time_new_from_unix_local(q->resets_at);
      char *at = g_date_time_format(dt, q->resets_at - now_s() > 86400 ? "%a %H:%M" : "%H:%M");
      g_snprintf(buf, sizeof buf, "resets in %s · %s", left, at);
      g_free(at); g_date_time_unref(dt);
      text(cr, x, yy, MONO, 7.5, W_N, cfg.sec, 1, buf, AL_L, iw); yy += 14;
    }
    yy += 6;
  }
  if (!p->nwin) { text(cr, x, yy, MONO, 8, W_N, cfg.support, 1, "no quota information", AL_L, 0); yy += 18; }
  yy = sep(cr, x, yy, iw);
  char when[24] = "never";
  if (p->updated) { fmt_ago(p->updated, when, sizeof when); if (strcmp(when, "now")) g_strlcat(when, " ago", sizeof when); }
  g_snprintf(buf, sizeof buf, "updated %s · %s", when, quota_state(i));
  text(cr, x, yy, MONO, 7.5, W_N, cfg.sec, 1, buf, AL_L, iw); yy += 15;
  if (p->err[0]) {
    PangoLayout *l = md_layout(cr, SANS, 8, W_N, p->err);
    pango_layout_set_width(l, iw * PANGO_SCALE); pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    int tw, th; md_text_size(l, &tw, &th);
    col(cr, cfg.support, 1); cairo_move_to(cr, x, yy); pango_cairo_show_layout(cr, l); g_object_unref(l);
    yy += th + 4;
  }
  int ns = 0; for (int k = 0; k < M.nsess; k++) if ((int)M.sess[k].kind == i) ns++;
  if (ns) {
    yy = sep(cr, x, yy + 2, iw);
    for (int k = 0; k < M.nsess; k++) if ((int)M.sess[k].kind == i) {
      state_glyph(cr, x + 3, yy + 6, 3, M.sess[k].st, 1);
      g_snprintf(buf, sizeof buf, "%s · %s", M.sess[k].project, state_name(M.sess[k].st));
      text(cr, x + 12, yy, MONO, 8, W_N, cfg.icon, 1, buf, AL_L, iw - 12); yy += 15;
    }
  }
  text(cr, x, yy + 4, MONO, 6.5, W_N, cfg.dim, 1, "L new session · R pin · M refresh", AL_L, 0);
  *ow = w; *oh = yy + 24;
}

static void P_repo(cairo_t *cr, int i, double *ow, double *oh) {
  Project *p = &M.proj[i];
  double w = 310, x = 15, iw = w - 30, yy = 14;
  char buf[200];
  ptitle(cr, x, yy, p->name);
  text(cr, x + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, !p->ok ? "UNREADABLE" : p->modified || p->untracked || p->staged ? "DIRTY" : "CLEAN", AL_R, 0);
  yy += 22;
  icon(cr, "branch", x + 5, yy + 7, 11, cfg.support, 1);
  text(cr, x + 16, yy, MONO, 8, W_N, cfg.text, 1, p->branch, AL_L, iw - 16);
  yy = sep(cr, x, yy + 18, iw);
  buf[0] = 0;
  if (p->modified) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%d modified", p->modified);
  if (p->staged) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%s%d staged", buf[0] ? " · " : "", p->staged);
  if (p->untracked) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%s%d untracked", buf[0] ? " · " : "", p->untracked);
  if (!buf[0]) g_strlcpy(buf, "clean", sizeof buf);
  yy = kv(cr, x, yy, iw, "status", buf);
  if (!p->has_upstream) g_strlcpy(buf, "no upstream", sizeof buf);
  else if (!p->ahead && !p->behind) g_strlcpy(buf, "up to date (last fetch)", sizeof buf);
  else g_snprintf(buf, sizeof buf, "%d ahead · %d behind", p->ahead, p->behind);
  yy = kv(cr, x, yy, iw, "remote", buf);
  const GhRepo *gr = github_repo(p);
  if (gr) { g_snprintf(buf, sizeof buf, "%d open PR · %d open issues", gr->prs, gr->issues); yy = kv(cr, x, yy, iw, "github", buf); }
  char ago[16]; fmt_ago(p->last_commit, ago, sizeof ago);
  g_snprintf(buf, sizeof buf, "%s%s", ago, strcmp(ago, "now") && strcmp(ago, "—") ? " ago" : "");
  yy = kv(cr, x, yy, iw, "last commit", buf);
  if (p->last_subject[0]) { text(cr, x, yy, SANS, 8.5, W_N, cfg.support, 1, p->last_subject, AL_L, iw); yy += 18; }
  char *hp = path_home(p->path);
  text(cr, x, yy, MONO, 7.5, W_N, cfg.dim, 1, hp, AL_L, iw); g_free(hp);
  yy += 16;
  int nag = 0;
  for (int k = 0; k < M.nsess; k++) if (!strcmp(M.sess[k].project, p->name)) {
    if (!nag++) yy = sep(cr, x, yy, iw);
    state_glyph(cr, x + 3, yy + 6, 3, M.sess[k].st, 1);
    g_snprintf(buf, sizeof buf, "%s · %s", agent_name(M.sess[k].kind), state_name(M.sess[k].st));
    text(cr, x + 12, yy, MONO, 8, W_N, cfg.icon, 1, buf, AL_L, iw - 12); yy += 15;
  }
  text(cr, x, yy + 4, MONO, 6.5, W_N, cfg.dim, 1, p->pinned ? "L editor · M agent · R menu · pinned" : "L editor · M agent · R menu", AL_L, 0);
  *ow = w; *oh = yy + 24;
}

static void P_day(cairo_t *cr, int d, double *ow, double *oh) {
  GitActivity *G = act_src();
  double w = 240, x = 15, iw = w - 30, yy = 14;
  char date[48], buf[64];
  day_date(d, date, sizeof date, TRUE);
  ptitle(cr, x, yy, date);
  yy += 20;
  gboolean gh = cfg.commits_github;
  if (gh) g_snprintf(buf, sizeof buf, G->count[d] == 1 ? "%d contribution" : "%d contributions", G->count[d]);
  else if (!G->count[d]) g_strlcpy(buf, "no local commits", sizeof buf);
  else g_snprintf(buf, sizeof buf, G->count[d] == 1 ? "1 local commit" : "%d local commits", G->count[d]);
  text(cr, x, yy, MONO, 8.5, W_N, G->count[d] ? cfg.text : cfg.sec, 1, buf, AL_L, 0);
  yy += 18;
  int shown = 0;
  for (int i = 0; i < G->nrepo; i++) if (G->repos[d] & (1u << i)) {
    if (!shown) yy = sep(cr, x, yy, iw);
    if (shown >= 6) { text(cr, x + 10, yy, MONO, 7.5, W_N, cfg.sec, 1, "…", AL_L, 0); yy += 15; break; }
    fill(cr, x, yy + 4, 4, 4, cfg.support, 1);
    text(cr, x + 10, yy, MONO, 8, W_N, cfg.icon, 1, G->repo[i], AL_L, iw - 10);
    yy += 15; shown++;
  }
  text(cr, x, yy + 4, MONO, 6.5, W_N, cfg.dim, 1, gh ? "GitHub · commits, PRs, issues, reviews" : "local git · not GitHub contributions", AL_L, 0);
  *ow = w; *oh = yy + 24;
}

static void P_overview(cairo_t *cr, int unused, double *ow, double *oh) {
  (void)unused;
  GitActivity *G = act_src();
  double w = 340, x = 15, iw = w - 30, yy = 14;
  char buf[96];
  gboolean gh = cfg.commits_github;
  ptitle(cr, x, yy, gh ? "GitHub contributions" : "Local commit activity");
  g_snprintf(buf, sizeof buf, "%d REPOS", G->nrepos_scanned);
  text(cr, x + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, buf, AL_R, 0);
  yy = sep(cr, x, yy + 22, iw);
  text(cr, x, yy, MONO, 7, W_N, cfg.dim, 1, "REPOSITORY", AL_L, 0);
  text(cr, x + iw - 60, yy, MONO, 7, W_N, cfg.dim, 1, "30D", AL_R, 0);
  text(cr, x + iw, yy, MONO, 7, W_N, cfg.dim, 1, "1Y", AL_R, 0);
  yy += 15;
  int order[MAXREPO], n = 0;
  for (int i = 0; i < G->nrepo; i++) order[n++] = i;
  for (int i = 1; i < n; i++) for (int j = i; j > 0 && G->repo_year[order[j - 1]] < G->repo_year[order[j]]; j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
  for (int k = 0; k < MIN(n, 8); k++) {
    int i = order[k];
    gboolean hv = hot(HK_OVR, i);
    if (hv) fill(cr, x - 4, yy - 3, iw + 8, 16, cfg.surface2, 1);
    text(cr, x, yy, MONO, 8, W_N, hv ? cfg.emph : cfg.icon, 1, G->repo[i], AL_L, iw - 110);
    g_snprintf(buf, sizeof buf, "%d", G->repo_30d[i]); text(cr, x + iw - 60, yy, MONO, 8, W_N, cfg.support, 1, buf, AL_R, 0);
    g_snprintf(buf, sizeof buf, "%d", G->repo_year[i]); text(cr, x + iw, yy, MONO, 8, W_N, cfg.text, 1, buf, AL_R, 0);
    hit(x - 4, yy - 3, iw + 8, 16, HK_OVR, i);
    yy += 16;
  }
  yy = sep(cr, x, yy + 2, iw);
  const char *dgh[] = {"TOTAL/1Y  contributions in a year, as on profile", "STREAK    consecutive active days, to today",
                       "LONGEST   longest streak in the 53-week grid", "ACTIVE    days with at least one contribution",
                       "7D        contributions in the last 7 days"};
  const char *dloc[] = {"TOTAL/1Y  commits in the last 365 days", "STREAK    consecutive days with a commit, to today",
                        "LONGEST   longest streak in the 53-week grid", "ACTIVE    days with at least one commit",
                        "7D        commits in the last 7 days"};
  for (int i = 0; i < 5; i++) { text(cr, x, yy, MONO, 7, W_N, cfg.sec, 1, gh ? dgh[i] : dloc[i], AL_L, iw); yy += 13; }
  yy += 4;
  if (gh) g_strlcpy(buf, "table: commits per repository · grid: all contributions", sizeof buf);
  else g_snprintf(buf, sizeof buf, "your commits only · clones/worktrees counted once · scanned %.1fs", G->scan_ms / 1000);
  text(cr, x, yy, MONO, 6.5, W_N, cfg.dim, 1, buf, AL_L, iw);
  text(cr, x, yy + 12, MONO, 6.5, W_N, cfg.dim, 1, gh ? "via gh CLI · private ones included · click a row to open it" : "local git history · not GitHub contributions · click a row to open", AL_L, iw);
  *ow = w; *oh = yy + 34;
}

static void P_system(cairo_t *cr, int unused, double *ow, double *oh) {
  (void)unused;
  Telemetry *t = &M.tel;
  double w = 310, x = 15, iw = w - 30, yy = 14;
  char buf[96];
  ptitle(cr, x, yy, "System details");
  g_snprintf(buf, sizeof buf, "%d CPUS · %dS", t->ncores, cfg.system_refresh_s);
  text(cr, x + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, buf, AL_R, 0);
  yy = sep(cr, x, yy + 22, iw);
  text(cr, x, yy, MONO, 7.5, W_N, cfg.sec, 1, "CORES", AL_L, 0);
  g_snprintf(buf, sizeof buf, "%.2f GHz", t->freq);
  text(cr, x + iw, yy, MONO, 8, W_N, cfg.icon, 1, buf, AL_R, 0);
  yy += 16;
  int nc = MAX(1, t->ncores);
  double cw = (iw - (nc - 1) * 6) / nc;
  for (int i = 0; i < nc; i++) {
    seg_bar(cr, x + i * (cw + 6), yy, cw, 5, t->core[i] / 100, 10, cfg.icon, cfg.active);
    g_snprintf(buf, sizeof buf, "%d", (int)lround(t->core[i]));
    text(cr, x + i * (cw + 6), yy + 8, MONO, 7, W_N, cfg.sec, 1, buf, AL_L, 0);
  }
  yy += 28;
  g_snprintf(buf, sizeof buf, "%.1f of %.1f GiB available", t->mem_avail, t->mem_total);
  yy = kv(cr, x, yy, iw, "memory", buf);
  if (t->swap_total > 0) g_snprintf(buf, sizeof buf, "%.1f / %.1f GiB", t->swap_used, t->swap_total); else g_strlcpy(buf, "none", sizeof buf);
  yy = kv(cr, x, yy, iw, "swap", buf);
  g_snprintf(buf, sizeof buf, "↓ %.0f  ↑ %.0f KiB/s", t->rx, t->tx);
  yy = kv(cr, x, yy, iw, "network", buf);
  if (t->bat_ok) {
    if (t->bat_w > 0.05) g_snprintf(buf, sizeof buf, "%d%% · %s · %.1f W", t->bat, t->bat_state, t->bat_w);
    else g_snprintf(buf, sizeof buf, "%d%% · %s", t->bat, t->bat_state);
    yy = kv(cr, x, yy, iw, "battery", buf);
  }
  if (t->temp_ok) g_snprintf(buf, sizeof buf, "%.0f °C package", t->temp); else g_strlcpy(buf, "no sensor", sizeof buf);
  yy = kv(cr, x, yy, iw, "temperature", buf);
  for (int part = 0; part < 2; part++) {
    yy = sep(cr, x, yy + 2, iw);
    text(cr, x, yy, MONO, 7.5, W_N, cfg.sec, 1, part ? "TOP MEMORY" : "TOP CPU", AL_L, 0);
    text(cr, x + iw - 50, yy, MONO, 7, W_N, cfg.dim, 1, "CPU", AL_R, 0);
    text(cr, x + iw, yy, MONO, 7, W_N, cfg.dim, 1, "MEM", AL_R, 0);
    yy += 15;
    int n = part ? t->ntopm : t->ntop;
    if (!n || (!part && !t->top_ok)) { text(cr, x, yy, MONO, 7.5, W_N, cfg.dim, 1, "sampling…", AL_L, 0); yy += 14; if (!part) n = 0; }
    for (int i = 0; i < n; i++) {
      const char *nm = part ? t->topm[i].name : t->top[i].name;
      double c = part ? t->topm[i].cpu : t->top[i].cpu, m = part ? t->topm[i].mem : t->top[i].mem;
      text(cr, x, yy, MONO, 8, W_N, i == 0 ? cfg.text : cfg.icon, 1, nm, AL_L, 160);
      if (t->top_ok) g_snprintf(buf, sizeof buf, "%.0f%%", c); else g_strlcpy(buf, "—", sizeof buf); text(cr, x + iw - 50, yy, MONO, 8, W_N, cfg.support, 1, buf, AL_R, 0);
      g_snprintf(buf, sizeof buf, "%.0fM", m); text(cr, x + iw, yy, MONO, 8, W_N, cfg.sec, 1, buf, AL_R, 0);
      yy += 14;
    }
  }
  *ow = w; *oh = yy + 14;
}

static void P_sessions(cairo_t *cr, int unused, double *ow, double *oh) {
  (void)unused;
  double w = 400, x = 15, iw = w - 30, yy = 14, rh = 19;
  char buf[96];
  int act = 0, wait = 0; for (int i = 0; i < M.nsess; i++) { if (state_active(M.sess[i].st)) act++; if (M.sess[i].st == S_WAITING) wait++; }
  ptitle(cr, x, yy, "Agent sessions");
  g_snprintf(buf, sizeof buf, "%d ACTIVE · %d WAITING", act, wait);
  text(cr, x + iw, yy + 1, MONO, 7.5, W_N, cfg.sec, 1, buf, AL_R, 0);
  yy = sep(cr, x, yy + 22, iw);
  const char *hd[] = {"ST", "AGENT", "PROJECT", "STATE"}; double cx[] = {0, 18, 80, 220};
  for (int i = 0; i < 4; i++) text(cr, x + cx[i], yy, MONO, 7, W_N, cfg.dim, 1, hd[i], AL_L, 0);
  text(cr, x + iw - 60, yy, MONO, 7, W_N, cfg.dim, 1, "SOURCE", AL_R, 0);
  text(cr, x + iw, yy, MONO, 7, W_N, cfg.dim, 1, "T+", AL_R, 0);
  yy += 16;
  if (!M.nsess) { text(cr, x, yy + 2, MONO, 8, W_N, cfg.sec, 1, "no agent sessions are running", AL_L, 0); yy += rh; }
  for (int i = 0; i < M.nsess; i++) {
    Session *s = &M.sess[i];
    gboolean hv = hot(HK_PSESS, i);
    if (hv) fill(cr, x - 4, yy - 2, iw + 8, rh, cfg.surface2, 1);
    if (s->st == S_WAITING) fill(cr, x - 4, yy - 2, 2, rh, cfg.emph, 1);
    state_glyph(cr, x + 4, yy + 7, 3, s->st, 1);
    text(cr, x + 18, yy, MONO, 8, W_N, cfg.icon, 1, agent_short(s->kind), AL_L, 0);
    text(cr, x + 80, yy, MONO, 8, W_N, cfg.text, 1, s->project, AL_L, 134);
    char sn[24]; up(sn, state_name(s->st), sizeof sn);
    text(cr, x + 220, yy, MONO, 8, s->st == S_WAITING ? W_SB : W_N, s->st == S_WAITING ? cfg.emph : cfg.support, 1, sn, AL_L, 0);
    text(cr, x + iw - 60, yy + 1, MONO, 6.5, W_N, cfg.dim, 1, s->source, AL_R, 0);
    char d[16]; fmt_dur(now_s() - s->started, d, sizeof d);
    text(cr, x + iw, yy, MONO, 8, W_N, cfg.sec, 1, s->started ? d : "—", AL_R, 0);
    hit(x - 4, yy - 2, iw + 8, rh, HK_PSESS, i);
    yy += rh;
  }
  yy = sep(cr, x, yy + 4, iw);
  double bx = x;
  for (int i = 0; i < 3; i++) {
    gboolean hv = hot(HK_LAUNCH, i);
    char lb[16]; g_snprintf(lb, sizeof lb, "+ %s", agent_short(i));
    logo(cr, agent_logo(i), bx, yy + 1, 11, hv ? cfg.emph : cfg.support, 1);
    int tw = text(cr, bx + 16, yy, MONO, 8, W_M, hv ? cfg.emph : cfg.sec, 1, lb, AL_L, 0);
    hit(bx - 4, yy - 4, tw + 24, 20, HK_LAUNCH, i);
    bx += tw + 36;
  }
  text(cr, x + iw, yy + 1, MONO, 6.5, W_N, cfg.dim, 1, "new sessions open in ~", AL_R, 0);
  yy += 20;
  text(cr, x, yy, MONO, 6.5, W_N, cfg.dim, 1, "click a session to focus its terminal · no prompt is ever sent", AL_L, iw);
  *ow = w; *oh = yy + 22;
}

static const char *CTX[] = {"Open in IDE", "Open terminal", "Open in file manager", "Open GitHub", "-", "Launch Claude", "Launch Codex",
                            "Launch Antigravity", "-", "Git status", "Pin", NULL};
static int ctx_enabled(int i) {
  if (CTX[i][0] == '-') return 0;
  if (i == 3) { char *u = repo_github_url(&M.proj[pop_idx]); gboolean ok = u != NULL; g_free(u); return ok; }
  return 1;
}
static void P_menu(cairo_t *cr, int unused, double *ow, double *oh) {
  (void)unused;
  gboolean ctx = pop_kind == P_CTXMENU;
  double w = ctx ? 232 : 220, x = 15, iw = w - 30, yy = 13, rh = 22;
  char buf[96];
  g_snprintf(buf, sizeof buf, ctx ? "%s" : "LAUNCH IN %s", M.proj[pop_idx].name);
  char u[96]; up(u, buf, sizeof u);
  text_sp(cr, x, yy, MONO, 7.5, W_N, cfg.sec, 1, u, AL_L, 0.6);
  yy += 20;
  int n = ctx ? (int)G_N_ELEMENTS(CTX) - 1 : 3;
  for (int i = 0; i < n; i++) {
    if (ctx && CTX[i][0] == '-') { hl(cr, x, yy + 3, iw, cfg.active, 1); yy += 8; continue; }
    gboolean sel = menu_sel == i, en = !ctx || ctx_enabled(i);
    if (sel && en) { fill(cr, x - 8, yy, iw + 16, rh, cfg.active, 1); fill(cr, x - 8, yy, 2, rh, cfg.emph, 1); }
    const char *label = ctx ? CTX[i] : agent_name(i);
    if (ctx && i == 10) label = M.proj[pop_idx].pinned ? "Unpin" : "Pin";
    if (!ctx) logo(cr, agent_logo(i), x, yy + rh / 2 - 6, 12, sel ? cfg.emph : cfg.icon, 1);
    char lu[48]; up(lu, label, sizeof lu);
    text(cr, x + (ctx ? 0 : 20), yy + 4, MONO, 8.5, sel ? W_M : W_N, !en ? cfg.border : sel ? cfg.emph : cfg.text, 1, lu, AL_L, 0);
    if (ctx && i >= 5 && i <= 7) logo(cr, agent_logo(i - 5), x + iw - 12, yy + 5, 11, sel ? cfg.emph : cfg.dim, 1);
    if (en) hit(x - 8, yy, iw + 16, rh, HK_MENU, i);
    yy += rh;
  }
  text(cr, x, yy + 6, MONO, 6.5, W_N, cfg.dim, 1, ctx ? "↑↓ ↵ · esc" : "interactive session · no prompt is sent", AL_L, iw);
  *ow = w; *oh = yy + 26;
}

typedef void (*PopFn)(cairo_t *, int, double *, double *);
static PopFn pop_fn(int k) {
  switch (k) {
    case P_QUOTA: return P_quota; case P_REPO: return P_repo; case P_DAY: return P_day; case P_OVERVIEW: return P_overview;
    case P_SYSTEM: return P_system; case P_SESSIONS: return P_sessions; case P_AGENTMENU: case P_CTXMENU: return P_menu;
  }
  return NULL;
}
static void pop_draw(Surf *s, cairo_t *cr) {
  PopFn f = pop_fn(pop_kind);
  if (!f) return;
  double w = 0, h = 0;
  hit(0, 0, 4000, 4000, HK_POPBODY, 0);      /* first = bottom-most: content hits stay on top */
  cairo_push_group(cr);
  f(cr, pop_idx, &w, &h);
  cairo_pattern_t *pt = cairo_pop_group(cr);
  popover_bg(cr, w, h);
  cairo_set_source(cr, pt); cairo_paint(cr);
  cairo_pattern_destroy(pt);
  if ((int)ceil(w) != s->w || (int)ceil(h) != s->h) surf_place(s, s->x, s->y, (int)ceil(w), (int)ceil(h));
}
static void pop_measure(int kind, int idx, double *w, double *h) {
  cairo_surface_t *rs = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, NULL);
  cairo_t *cr = cairo_create(rs);
  Surf *prev = ui_cur; ui_cur = NULL;
  int ok = pop_kind, oi = pop_idx; pop_kind = kind; pop_idx = idx;
  pop_fn(kind)(cr, idx, w, h);
  pop_kind = ok; pop_idx = oi; ui_cur = prev;
  cairo_destroy(cr); cairo_surface_destroy(rs);
}

static void pop_hide(void) {
  if (!pop) return;
  int k = pop_kind;
  pop_kind = P_NONE; pop_pinned = FALSE;
  surf_show(pop, FALSE);
  if (k == P_AGENTMENU || k == P_CTXMENU) surf_redraw(m02);
  if (k == P_DAY) surf_redraw(m03);
}
/* anchor: a hit of surface s; side 0 right, 1 below, 2 above, 3 left (auto-flips on the right half) */
static gboolean top_followup(gpointer u) {
  (void)u;
  if (pop_kind == P_SYSTEM && pop->shown) { top_processes(0); surf_redraw(pop); }
  return G_SOURCE_REMOVE;
}
static void pop_show(int kind, int idx, Surf *s, const Hit *a, int side, gboolean pinned) {
  if (!a || !pop_fn(kind)) return;
  if (hide_src) { g_source_remove(hide_src); hide_src = 0; }
  double w, h;
  pop_measure(kind, idx, &w, &h);
  double sc = cfg.scale;
  double ax = s->x + a->x * sc, ay = s->y + a->y * sc, aw = a->w * sc, ah = a->h * sc, pw = w * sc, ph = h * sc;
  GdkRectangle scr = md_screen();
  if (side == 0 && ax > scr.x + scr.width / 2) side = 3;
  double x, y;
  if (side == 0) { x = ax + aw + 8; y = ay - 6; }
  else if (side == 1) { x = ax; y = ay + ah + 6; }
  else if (side == 2) { x = ax + aw / 2 - pw / 2; y = ay - ph - 6; }
  else { x = ax - pw - 8; y = ay - 6; }
  x = CLAMP(x, scr.x + 6, scr.x + scr.width - pw - 6);
  y = CLAMP(y, scr.y + cfg.panel_height + 4, scr.y + scr.height - ph - 6);
  gboolean was_menu = pop_kind == P_AGENTMENU || pop_kind == P_CTXMENU;
  pop_kind = kind; pop_idx = idx; pop_pinned = pinned;
  if (kind == P_AGENTMENU || kind == P_CTXMENU) { menu_sel = kind == P_CTXMENU ? 0 : 0; }
  pop->hk = 0; pop->hi = -1;
  surf_place(pop, (int)x, (int)y, (int)ceil(w), (int)ceil(h));
  surf_show(pop, TRUE);
  surf_redraw(pop);
  if (pinned && !pop->grabbed) surf_grab(pop);
  else if (!pinned && pop->grabbed) surf_ungrab(pop);
  if (was_menu || kind == P_AGENTMENU || kind == P_CTXMENU) surf_redraw(m02);
  if (kind == P_SYSTEM) { top_processes(0); g_timeout_add(500, top_followup, NULL); }
}

static void open_editor(const char *path) {
  int argc; char **argv = NULL;
  if (!g_shell_parse_argv(cfg.editor, &argc, &argv, NULL)) return;
  GPtrArray *a = g_ptr_array_new();
  for (int i = 0; i < argc; i++) g_ptr_array_add(a, argv[i]);
  g_ptr_array_add(a, (char *)path); g_ptr_array_add(a, NULL);
  md_spawn_argv(path, (const char *const *)a->pdata);
  g_ptr_array_free(a, TRUE); g_strfreev(argv);
}
static void ctx_run(int i) {
  Project *p = &M.proj[pop_idx];
  char path[256], name[40]; g_strlcpy(path, p->path, sizeof path); g_strlcpy(name, p->name, sizeof name);
  gboolean pinned = p->pinned;
  char *gh = repo_github_url(p);
  pop_hide();
  switch (i) {
    case 0: open_editor(path); break;
    case 1: md_spawn_in_dir(path, NULL); break;
    case 2: { const char *a[] = {"xdg-open", path, NULL}; if (strcmp(cfg.file_manager, "xdg-open")) a[0] = cfg.file_manager; md_spawn_argv(path, a); break; }
    case 3: if (gh) { const char *a[] = {"xdg-open", gh, NULL}; md_spawn_argv(NULL, a); } break;
    case 5: case 6: case 7: agent_launch(i - 5, path); break;
    case 9: md_spawn_in_dir(path, "sh -c \"git status; exec ${SHELL:-sh}\""); break;
    case 10: repo_pin(name, path, !pinned); break;
  }
  g_free(gh);
}
static void menu_activate(int i) {
  if (pop_kind == P_CTXMENU) ctx_run(i);
  else { char path[256]; g_strlcpy(path, M.proj[pop_idx].path, sizeof path); pop_hide(); agent_launch(i, path); }
}

static void pop_act(Surf *s, int kind, int idx, int button, guint32 t) {
  (void)s; (void)t;
  if (kind < 0) { pop_hide(); return; }                     /* click outside */
  if (kind == HK_MENU && button == 1) menu_activate(idx);
  else if (kind == HK_LAUNCH) { pop_hide(); agent_launch(idx, g_get_home_dir()); }
  else if (kind == HK_PSESS && idx < M.nsess) { Session se = M.sess[idx]; pop_hide(); agent_focus(&se); }
  else if (kind == HK_OVR && idx < act_src()->nrepo) {
    char p[256]; g_strlcpy(p, act_src()->repo_path[idx], sizeof p);
    pop_hide();
    if (!cfg.commits_github) open_editor(p);
    else if (g_str_has_prefix(p, "https://github.com/")) { const char *a[] = {"xdg-open", p, NULL}; md_spawn_argv(NULL, a); }
  }
  else if (kind == HK_POPBODY && pop_kind == P_QUOTA && button == 3) pop_hide();
}
static gboolean pop_key(Surf *s, GdkEventKey *e) {
  (void)s;
  if (e->keyval == GDK_KEY_Escape) { pop_hide(); return TRUE; }
  if (pop_kind != P_AGENTMENU && pop_kind != P_CTXMENU) return FALSE;
  int n = pop_kind == P_CTXMENU ? (int)G_N_ELEMENTS(CTX) - 1 : 3, d = 0;
  if (e->keyval == GDK_KEY_Down || e->keyval == GDK_KEY_Tab || e->keyval == GDK_KEY_j) d = 1;
  else if (e->keyval == GDK_KEY_Up || e->keyval == GDK_KEY_ISO_Left_Tab || e->keyval == GDK_KEY_k) d = -1;
  else if (e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter || e->keyval == GDK_KEY_space) { menu_activate(menu_sel); return TRUE; }
  if (d) {
    for (int k = 0; k < n; k++) { menu_sel = (menu_sel + d + n) % n; if (pop_kind != P_CTXMENU || ctx_enabled(menu_sel)) break; }
    surf_redraw(pop);
  }
  return TRUE;
}
static void pop_hover(Surf *s) { if (s->hk == HK_MENU) { menu_sel = s->hi; surf_redraw(s); } }

/* ================================================================== module interaction */
static int hover_pop_for(int kind) {
  switch (kind) { case HK_QUOTA: return P_QUOTA; case HK_REPO: return P_REPO; case HK_DAY: return P_DAY; default: return P_NONE; }
}
static gboolean hover_fire(gpointer u) {
  (void)u; hover_src = 0;
  if (!pend_surf || pend_surf->hk != pend_kind || pend_surf->hi != pend_idx) return G_SOURCE_REMOVE;
  int pk = hover_pop_for(pend_kind);
  const Hit *a = hit_find(pend_surf, pend_kind, pend_idx);
  pop_show(pk, pend_idx, pend_surf, a, pk == P_DAY ? 2 : pk == P_QUOTA ? 1 : 0, FALSE);
  return G_SOURCE_REMOVE;
}
static gboolean hide_fire(gpointer u) { (void)u; hide_src = 0; if (!pop_pinned) pop_hide(); return G_SOURCE_REMOVE; }
static void mod_hover(Surf *s) {
  if (pop_pinned) return;
  int pk = hover_pop_for(s->hk);
  if (hover_src) { g_source_remove(hover_src); hover_src = 0; }
  if (pk) {
    pend_surf = s; pend_kind = s->hk; pend_idx = s->hi;
    if (pop && pop->shown && pop_kind != P_NONE) hover_fire(NULL);      /* already showing: follow the pointer */
    else hover_src = g_timeout_add(320, hover_fire, NULL);
  } else if (pop && pop->shown && !hide_src) hide_src = g_timeout_add(120, hide_fire, NULL);
}

static void act_common(Surf *s, int kind, int idx, int button) {
  if (cc_is_open()) { cc_close(); return; }
  if (hover_src) { g_source_remove(hover_src); hover_src = 0; }
  const Hit *a = hit_find(s, kind, idx);
  switch (kind) {
    case HK_QLOGO:
      if (button == 1) { pop_hide(); agent_launch(idx, g_get_home_dir()); }
      else if (button == 3) pop_show(P_QUOTA, idx, s, a, 1, TRUE);
      else if (button == 2) quota_refresh_now();
      break;
    case HK_QUOTA:
      if (button == 1 || button == 3) pop_show(P_QUOTA, idx, s, a, 1, TRUE);
      else if (button == 2) quota_refresh_now();
      break;
    case HK_SESS:
      if (idx < M.nsess && button == 1) { if (!agent_focus(&M.sess[idx])) pop_show(P_SESSIONS, 0, s, hit_find(s, HK_SESSHDR, 0), 0, TRUE); else pop_hide(); }
      else if (button == 3) pop_show(P_SESSIONS, 0, s, hit_find(s, HK_SESSHDR, 0), 0, TRUE);
      break;
    case HK_SESSHDR: case HK_MOD01:
      pop_show(P_SESSIONS, 0, s, hit_find(s, HK_SESSHDR, 0), 0, TRUE); break;
    case HK_REPO:
      if (idx >= M.nproj) break;
      if (button == 1) { pop_hide(); open_editor(M.proj[idx].path); }
      else if (button == 2) pop_show(P_AGENTMENU, idx, s, a, 0, TRUE);
      else if (button == 3) pop_show(P_CTXMENU, idx, s, a, 0, TRUE);
      break;
    case HK_MOD02: if (button == 1) repos_refresh(); break;
    case HK_DAY: pop_show(P_DAY, idx, s, a, 2, TRUE); surf_redraw(m03); break;
    case HK_SRC:
      pop_hide();
      cfg.commits_github = !cfg.commits_github;
      md_config_set("commits", "source", cfg.commits_github ? "github" : "local", TRUE);
      if (cfg.commits_github && !M.gh.ready) github_refresh();
      surf_redraw(m03);
      break;
    case HK_STATS: case HK_MOD03:
      if (button == 2) { if (cfg.commits_github) github_refresh(); else git_refresh(); } else pop_show(P_OVERVIEW, 0, s, hit_find(s, HK_STATS, 0), 2, TRUE);
      break;
    case HK_MOD05:
      if (pop_kind == P_SYSTEM) pop_hide(); else pop_show(P_SYSTEM, 0, s, hit_find(s, HK_MOD05, 0), 3, TRUE);
      break;
    default: pop_hide(); break;
  }
}
static void mod_act(Surf *s, int kind, int idx, int button, guint32 t) { (void)t; if (button <= 3) act_common(s, kind, idx, button); }

/* ================================================================== layout + lifecycle */
static void place_all(void) {
  if (!m01) return;
  double sc = cfg.scale;
  GdkRectangle scr = md_screen();
  int top = top_y();
  double y01 = top - PAD;
  surf_place(m01, scr.x + (int)((LX - PAD) * sc), scr.y + (int)(y01 * sc), LW + 2 * PAD, H01_MAX + 2 * PAD);
  surf_active_height(m01, (int)(h01() + 2 * PAD));
  double y02 = cfg.quota_on ? top + h01() + 34 - PAD : top - PAD;
  surf_place(m02, scr.x + (int)((LX - PAD) * sc), scr.y + (int)(y02 * sc), LW + 2 * PAD, 25 + 16 + CLAMP(cfg.repos_rows, 1, MAXPROJ) * 18 + 2 * PAD);
  surf_active_height(m02, (int)(h02() + 2 * PAD));
  double yb = bottom_y() - PAD;
  surf_place(m03, scr.x + (int)((LX - PAD) * sc), scr.y + (int)(yb * sc), LW + 2 * PAD, 124 + 2 * PAD);
  surf_place(m05, scr.x + (int)((SW() - 40 - SYS_W - PAD) * sc), scr.y + (int)(yb * sc), SYS_W + 2 * PAD, 124 + 2 * PAD);
  GdkRectangle p = md_protected();
  if (scr.x + (LX + LW + PAD) * sc > p.x) md_log("board: left column (scale %.2f) reaches into the protected artwork area", sc);
}
static void show_all(void) {
  if (!m01) return;
  surf_show(m01, active && cfg.quota_on);
  surf_show(m02, active && cfg.repos_on);
  surf_show(m03, active && cfg.commits_on);
  surf_show(m05, active && cfg.system_on);
  if (!active) pop_hide();
}
void board_layout(void) { place_all(); show_all(); }
void board_set_active(gboolean on) {
  if (on == active && m01 && m01->shown == (on && cfg.quota_on)) return;
  active = on;
  show_all();
}
gboolean board_overlay_open(void) { return pop && pop->shown; }
void board_close_overlays(void) { pop_hide(); }

static double last_h01 = -1, last_h02 = -1;
void board_data_changed(int what) {
  if (!m01) return;
  if (h01() != last_h01 || h02() != last_h02) { last_h01 = h01(); last_h02 = h02(); place_all(); }
  if (what & (DATA_AGENTS | DATA_QUOTA)) surf_redraw(m01);
  if (what & (DATA_REPOS | DATA_AGENTS)) surf_redraw(m02);
  if (what & DATA_GIT) surf_redraw(m03);
  if (what & DATA_TELEM) {
    surf_redraw(m05);
    if (pop_kind == P_SYSTEM) { top_processes(cfg.system_refresh_s); surf_redraw(pop); }
  }
  if (pop && pop->shown) {
    if ((what & DATA_AGENTS) && (pop_kind == P_SESSIONS || pop_kind == P_QUOTA || pop_kind == P_REPO)) surf_redraw(pop);
    if ((what & DATA_QUOTA) && pop_kind == P_QUOTA) surf_redraw(pop);
    if ((what & DATA_REPOS) && (pop_kind == P_REPO || pop_kind == P_CTXMENU || pop_kind == P_AGENTMENU) && pop_idx >= M.nproj) pop_hide();
  }
}
/* quota exhaustion: one notification per provider and reset window */
static void on_quota(void) {
  static GHashTable *done;
  if (!done) done = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  for (int i = 0; i < 3 && cfg.notify_on && cfg.notify_quota; i++) {
    const MdQWin *q = quota_primary(i);
    if (!q || q->remaining > 0.5 || quota_stale(i)) continue;
    char key[96]; g_snprintf(key, sizeof key, "quota-%d-%" G_GINT64_FORMAT, i, q->resets_at);
    if (g_hash_table_contains(done, key)) continue;
    g_hash_table_add(done, g_strdup(key));
    char body[128], left[16]; fmt_left(q->resets_at - now_s(), left, sizeof left);
    g_snprintf(body, sizeof body, "%s · %s window · resets in %s", quota_provider(i)->name, quota_short_label(q), left);
    md_notify(key, "Quota exhausted", body);
  }
  board_data_changed(DATA_QUOTA);
}

void board_init(void) {
  m01 = surf_desktop("monodesk-agents", draw01, mod_act);
  m02 = surf_desktop("monodesk-repos", draw02, mod_act);
  m03 = surf_desktop("monodesk-commits", draw03, mod_act);
  m05 = surf_desktop("monodesk-system", draw05, mod_act);
  m01->hover = m02->hover = m03->hover = m05->hover = mod_hover;
  pop = surf_popup("monodesk-popover", pop_draw, pop_act);
  pop->key = pop_key; pop->hover = pop_hover;
  quota_changed_cb = on_quota;
  place_all();
}

/* ------------------------------------------------------------------ snapshot + visual QA */
void board_snapshot(cairo_t *cr) {
  Surf *s[] = {m01, m02, m03, m05, pop};
  for (guint i = 0; i < G_N_ELEMENTS(s); i++) surf_paint_to(s[i], cr);
}
/* monodesk-ctl qa quota:N | repo:N | menu:N | ctx:N | day | overview | system | sessions | off */
void board_qa(const char *w) {
  int n = 0;
  const char *c = strchr(w, ':'); if (c) n = atoi(c + 1);
  if (!strcmp(w, "off")) { pop_hide(); return; }
  if (g_str_has_prefix(w, "quota")) pop_show(P_QUOTA, n, m01, hit_find(m01, HK_QUOTA, n), 1, FALSE);
  else if (g_str_has_prefix(w, "repo")) pop_show(P_REPO, n, m02, hit_find(m02, HK_REPO, n), 0, FALSE);
  else if (g_str_has_prefix(w, "menu")) pop_show(P_AGENTMENU, n, m02, hit_find(m02, HK_REPO, n), 0, FALSE);
  else if (g_str_has_prefix(w, "ctx")) pop_show(P_CTXMENU, n, m02, hit_find(m02, HK_REPO, n), 0, FALSE);
  else if (!strcmp(w, "day")) { GitActivity *G = act_src(); int d = G->today_idx; for (int k = G->today_idx; k >= 0; k--) if (G->count[k]) { d = k; break; } pop_show(P_DAY, d, m03, hit_find(m03, HK_DAY, d), 2, FALSE); }
  else if (!strcmp(w, "source")) act_common(m03, HK_SRC, 0, 1);
  else if (!strcmp(w, "overview")) pop_show(P_OVERVIEW, 0, m03, hit_find(m03, HK_STATS, 0), 2, FALSE);
  else if (!strcmp(w, "system")) { pop_show(P_SYSTEM, 0, m05, hit_find(m05, HK_MOD05, 0), 3, FALSE); }
  else if (!strcmp(w, "sessions")) pop_show(P_SESSIONS, 0, m01, hit_find(m01, HK_SESSHDR, 0), 0, FALSE);
}
