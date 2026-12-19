/* MONO 2.0 preview — components shared by the concepts, each with three visual styles:
 *   0 = A Pure Minimal · 1 = B Developer Workstation · 2 = C Industrial Terminal */
#include "m2.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define FAM(st) ((st) == 2 ? T.mono : T.sans)

/* ------------------------------------------------------------------ contribution heatmap */
static const int LV[3][5] = {
  {0x151515, 0x3a3a3a, 0x666666, 0x9c9c9c, 0xdedede},   /* A: barely-there empties */
  {0x1c1c1c, 0x424242, 0x737373, 0xa9a9a9, 0xe8e8e8},   /* B */
  {0x2a2a2a, 0xc8c8c8, 0xc8c8c8, 0xc8c8c8, 0xe8e8e8},   /* C: density by dithering, not by grey */
};
static RGB hex(int v) { return (RGB){((v >> 16) & 255) / 255.0, ((v >> 8) & 255) / 255.0, (v & 255) / 255.0}; }

/* dithered cell: ordered 4×4 Bayer threshold per pixel — echoes the wallpaper's digital dithering */
static void dither_cell(cairo_t *cr, double x, double y, int n, int level) {
  static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  int thr = level == 1 ? 4 : level == 2 ? 8 : level == 3 ? 12 : 16;
  for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) if (bayer[j & 3][i & 3] < thr) cairo_rectangle(cr, x + i, y + j, 1, 1);
}

int heatmap(cairo_t *cr, double x, double y, int weeks, int cell, int gap, int style, gboolean months, gboolean days) {
  GitActivity *G = &M.git;
  int pitch = cell + gap;
  int first = G->today_idx - (weeks - 1) * 7 - (G->today_idx % 7);   /* Monday of the first shown week */
  double ox = x + (days ? (style == 2 ? 16 : 14) : 0), oy = y + (months ? 14 : 0);
  if (days) {
    const char *dn[] = {"M", "", "W", "", "F", "", ""};
    for (int r = 0; r < 7; r++) if (*dn[r])
      text(cr, x, oy + r * pitch + cell / 2.0 - 5.5, style == 2 ? T.mono : T.sans, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, dn[r], AL_L, 0);
  }
  int lastm = -1;
  for (int w = 0; w < weeks; w++) {
    int d0 = first + w * 7;
    if (months && d0 >= 0) {
      char buf[16]; day_date(d0, buf, sizeof buf, FALSE);
      int mm = atoi(buf);   /* day-of-month: a new month starts within this week */
      char *sp = strchr(buf, ' ');
      if (sp && mm <= 7) {
        int m = (sp[1] << 16) | (sp[2] << 8) | sp[3];
        if (m != lastm && w < weeks - 2) {
          lastm = m;
          char lbl[8]; g_strlcpy(lbl, sp + 1, sizeof lbl);
          if (style == 2) for (char *c = lbl; *c; c++) *c = g_ascii_toupper(*c);
          text(cr, ox + w * pitch, y - 1, style == 2 ? T.mono : T.sans, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, lbl, AL_L, 0);
        }
      }
    }
    for (int r = 0; r < 7; r++) {
      int d = d0 + r;
      if (d < 0 || d > G->today_idx) continue;
      int lv = heat_level(G->count[d]);
      double cx = ox + w * pitch, cy = oy + r * pitch;
      if (style == 2) {
        if (lv == 0) fill(cr, cx + cell / 2 - 1, cy + cell / 2 - 1, 2, 2, hex(LV[2][0]), 1);
        else { col(cr, hex(LV[2][lv]), 1); dither_cell(cr, cx, cy, cell, lv); cairo_fill(cr); }
      } else fill(cr, cx, cy, cell, cell, hex(LV[style][lv]), 1);
      if (d == G->today_idx) box(cr, cx - 1, cy - 1, cell + 2, cell + 2, style == 0 ? T.secondary : T.support, 1);
      if (U.hk == HK_GITDAY && U.hi == d) box(cr, cx - 2, cy - 2, cell + 4, cell + 4, T.emph, 1);
      hit(cx - gap / 2.0, cy - gap / 2.0, pitch, pitch, HK_GITDAY, d);
    }
  }
  return (int)(ox - x) + weeks * pitch - gap;
}

/* legend "less ▪▪▪▪▪ more" */
void heat_legend(cairo_t *cr, double x, double y, int cell, int style) {
  for (int l = 0; l < 5; l++) {
    double cx = x + l * (cell + 2);
    if (style == 2) { if (!l) fill(cr, cx + cell / 2 - 1, y + cell / 2 - 1, 2, 2, hex(LV[2][0]), 1); else { col(cr, hex(LV[2][l]), 1); dither_cell(cr, cx, y, cell, l); cairo_fill(cr); } }
    else fill(cr, cx, y, cell, cell, hex(LV[style][l]), 1);
  }
}

/* ------------------------------------------------------------------ popover placement */
static void place(double *x, double *y, double w, double h, const Hit *a, int pref) {
  /* pref: 0 right of anchor, 1 below, 2 above, 3 left */
  if (!a) { *x = 100; *y = 100; return; }
  if (pref == 0 && a->x > U.W / 2) pref = 3;      /* right-hand widgets open their details to the left */
  if (pref == 0) { *x = a->x + a->w + 10; *y = a->y - 6; }
  else if (pref == 1) { *x = a->x; *y = a->y + a->h + 8; }
  else if (pref == 2) { *x = a->x + a->w / 2 - w / 2; *y = a->y - h - 8; }
  else { *x = a->x - w - 10; *y = a->y - 6; }
  *x = CLAMP(*x, 8, U.W - w - 8); *y = CLAMP(*y, 34, U.H - h - 8);
}
static void title(cairo_t *cr, double x, double y, const char *s, int st) {
  if (st == 2) {
    char *u = g_ascii_strup(s, -1);
    text_sp(cr, x, y, T.mono, 8, PANGO_WEIGHT_MEDIUM, T.text, 1, u, AL_L, 0.8);
    g_free(u);
  } else text(cr, x, y, T.sans, st == 0 ? 9.5 : 10.5, PANGO_WEIGHT_MEDIUM, T.text, 1, s, AL_L, 0);
}
static double kv_row(cairo_t *cr, double x, double y, double w, const char *k, const char *v, int st) {
  text(cr, x, y, FAM(st), st == 2 ? 7.5 : 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, k, AL_L, 0);
  text(cr, x + w, y, T.mono, st == 2 ? 7.5 : 8, PANGO_WEIGHT_NORMAL, T.icon, 1, v, AL_R, w - 76);
  return y + (st == 2 ? 15 : 17);
}

/* ------------------------------------------------------------------ git day */
void pop_gitday(cairo_t *cr, int st) {
  if (U.hk != HK_GITDAY) return;
  int d = U.hi; GitActivity *G = &M.git;
  const Hit *a = hit_find(HK_GITDAY, d);
  int nr = 0; for (int i = 0; i < G->nrepo; i++) if (G->repos[d] & (1u << i)) nr++;
  double w = st == 0 ? 200 : 230, h = (st == 0 ? 60 : 62) + MIN(nr, 4) * (st == 2 ? 15 : 16) + (nr ? 6 : 0), x, y;
  place(&x, &y, w, h, a, 2);
  popover_bg(cr, x, y, w, h, st);
  char date[48], buf[64]; day_date(d, date, sizeof date, TRUE);
  title(cr, x + 12, y + 10, date, st);
  g_snprintf(buf, sizeof buf, G->count[d] == 1 ? "1 local commit" : "%d local commits", G->count[d]);
  if (!G->count[d]) g_strlcpy(buf, "no local commits", sizeof buf);
  text(cr, x + 12, y + (st == 0 ? 28 : 30), T.mono, 8, PANGO_WEIGHT_NORMAL, G->count[d] ? T.text : T.secondary, 1, buf, AL_L, 0);
  double yy = y + (st == 0 ? 46 : 50);
  if (nr && st != 0) { hl(cr, x + 12, yy - 4, w - 24, T.active, 1); yy += 4; }
  int shown = 0;
  for (int i = 0; i < G->nrepo && shown < 4; i++) if (G->repos[d] & (1u << i)) {
    if (st == 2) fill(cr, x + 12, yy + 4, 4, 4, T.support, 1); else fill(cr, x + 13, yy + 5, 3, 3, T.secondary, 1);
    text(cr, x + 22, yy, FAM(st), st == 2 ? 7.5 : 8.5, PANGO_WEIGHT_NORMAL, T.icon, 1, G->repo[i], AL_L, w - 40);
    yy += st == 2 ? 15 : 16; shown++;
  }
  text(cr, x + w - 12, y + h - 16, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "local git · not GitHub", AL_R, 0);
}

/* ------------------------------------------------------------------ project hover */
void pop_project(cairo_t *cr, int st) {
  if (U.hk != HK_PROJECT || U.menu_proj >= 0) return;
  Project *p = &M.proj[U.hi];
  const Hit *a = hit_find(HK_PROJECT, U.hi);
  int nag = 0; for (int i = 0; i < M.nsess; i++) if (!strcmp(M.sess[i].project, p->name)) nag++;
  double w = 300, h = 150 + nag * 17 + (nag ? 8 : 0), x, y;
  place(&x, &y, w, h, a, 0);
  popover_bg(cr, x, y, w, h, st);
  double yy = y + 10, iw = w - 24;
  title(cr, x + 12, yy, p->name, st);
  char buf[160];
  text(cr, x + w - 12, yy + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, p->modified || p->untracked || p->staged ? "dirty" : "clean", AL_R, 0);
  yy += 22;
  icon(cr, "branch", x + 17, yy + 7, 11, T.support, 1);
  text(cr, x + 28, yy, T.mono, 8, PANGO_WEIGHT_NORMAL, T.text, 1, p->branch, AL_L, iw - 20);
  yy += 18;
  hl(cr, x + 12, yy, iw, T.active, 1); yy += 8;
  buf[0] = 0;
  if (p->modified) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%d modified", p->modified);
  if (p->staged) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%s%d staged", buf[0] ? " · " : "", p->staged);
  if (p->untracked) g_snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%s%d untracked", buf[0] ? " · " : "", p->untracked);
  if (!buf[0]) g_strlcpy(buf, "clean", sizeof buf);
  yy = kv_row(cr, x + 12, yy, iw, "status", buf, st);
  if (!p->has_upstream) g_strlcpy(buf, "no upstream", sizeof buf);
  else if (!p->ahead && !p->behind) g_strlcpy(buf, "up to date", sizeof buf);
  else g_snprintf(buf, sizeof buf, "%d ahead · %d behind", p->ahead, p->behind);
  yy = kv_row(cr, x + 12, yy, iw, "remote", buf, st);
  char ago[16]; fmt_ago(p->last_commit, ago, sizeof ago);
  g_snprintf(buf, sizeof buf, "%s ago", ago);
  yy = kv_row(cr, x + 12, yy, iw, "last commit", buf, st);
  text(cr, x + 12, yy, T.sans, 8.5, PANGO_WEIGHT_NORMAL, T.support, 1, p->last_subject, AL_L, iw);
  yy += 18;
  char *home = g_strdup(p->path);
  if (g_str_has_prefix(p->path, g_get_home_dir())) { g_free(home); home = g_strconcat("~", p->path + strlen(g_get_home_dir()), NULL); }
  text(cr, x + 12, yy, T.mono, 7, PANGO_WEIGHT_NORMAL, T.inactive, 1, home, AL_L, iw);
  g_free(home);
  yy += 16;
  if (nag) {
    hl(cr, x + 12, yy, iw, T.active, 1); yy += 6;
    for (int i = 0; i < M.nsess; i++) if (!strcmp(M.sess[i].project, p->name)) {
      Session *s = &M.sess[i];
      state_glyph(cr, x + 15, yy + 7, 3, s->st, 1);
      g_snprintf(buf, sizeof buf, "%s · %s", agent_name(s->kind), state_name(s->st));
      text(cr, x + 24, yy, FAM(st), 8, PANGO_WEIGHT_NORMAL, T.icon, 1, buf, AL_L, 0);
      yy += 17;
    }
  }
  text(cr, x + w - 12, y + h - 15, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "L editor · R terminal · M agent", AL_R, 0);
}

/* ------------------------------------------------------------------ agent selection menu (middle click) */
void pop_menu(cairo_t *cr, int st) {
  if (U.menu_proj < 0) return;
  const Hit *a = hit_find(HK_PROJECT, U.menu_proj);
  double w = 212, rh = st == 2 ? 24 : 28, h = 36 + 3 * rh + 22, x, y;
  place(&x, &y, w, h, a, 0);
  popover_bg(cr, x, y, w, h, st);
  char buf[96]; g_snprintf(buf, sizeof buf, st == 2 ? "LAUNCH IN %s" : "Open agent in %s", M.proj[U.menu_proj].name);
  text(cr, x + 12, y + 10, FAM(st), st == 2 ? 7.5 : 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_L, w - 24);
  for (int i = 0; i < 3; i++) {
    double ry = y + 32 + i * rh;
    gboolean sel = U.menu_sel == i;
    if (sel) fill(cr, x + 4, ry, w - 8, rh, st == 2 ? T.active : T.surface2, 1);
    if (sel && st == 2) fill(cr, x + 4, ry, 2, rh, T.emph, 1);
    logo(cr, agent_logo(i), x + 14, ry + rh / 2 - 6, 12, sel ? T.emph : T.icon, 1);
    text(cr, x + 34, ry + rh / 2 - 8, FAM(st), 9, sel ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL, sel ? T.emph : T.text, 1, agent_name(i), AL_L, 0);
    if (sel) text(cr, x + w - 14, ry + rh / 2 - 7, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, "↵", AL_R, 0);
    hit(x + 4, ry, w - 8, rh, HK_MENU, i);
  }
  text(cr, x + 12, y + h - 17, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "interactive session · no prompt is sent", AL_L, 0);
}

/* ------------------------------------------------------------------ all agent sessions */
void pop_agents(cairo_t *cr, int st, double ax, double ay) {
  if (U.detail_k != HK_AGENTS) return;
  double rh = st == 2 ? 20 : 34, w = st == 2 ? 360 : 320, h = 44 + MAX(1, M.nsess) * rh + 40, x = ax, y = ay;
  x = CLAMP(x, 8, U.W - w - 8);
  popover_bg(cr, x, y, w, h, st);
  char buf[96];
  int act = 0, wait = 0; for (int i = 0; i < M.nsess; i++) { if (state_active(M.sess[i].st)) act++; if (M.sess[i].st == S_WAITING) wait++; }
  title(cr, x + 12, y + 10, "Agent sessions", st);
  g_snprintf(buf, sizeof buf, "%d active%s", act, wait ? " · 1 waiting" : "");
  if (wait > 1) g_snprintf(buf, sizeof buf, "%d active · %d waiting", act, wait);
  text(cr, x + w - 12, y + 12, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_R, 0);
  double yy = y + 36;
  hl(cr, x + 12, yy - 2, w - 24, T.active, 1);
  if (st == 2) {
    const char *hd[] = {"ST", "AGENT", "PROJECT", "STATE", "T+"};
    double cx[] = {12, 34, 110, 236, 0};
    for (int i = 0; i < 4; i++) text(cr, x + cx[i], yy + 3, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, hd[i], AL_L, 0);
    text(cr, x + w - 12, yy + 3, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, hd[4], AL_R, 0);
    yy += 18;
  } else yy += 4;
  if (!M.nsess) { text(cr, x + 12, yy + 6, FAM(st), 8.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, "No agent sessions are running.", AL_L, 0); yy += rh; }
  for (int i = 0; i < M.nsess; i++) {
    Session *s = &M.sess[i];
    char dur[16]; fmt_dur(now_s() - s->started, dur, sizeof dur);
    if (U.hk == HK_AGENT && U.hi == i) fill(cr, x + 4, yy, w - 8, rh, T.surface2, 1);
    if (st == 2) {
      state_glyph(cr, x + 17, yy + rh / 2, 3, s->st, 1);
      char *nm = g_ascii_strup(s->kind == AG_CLAUDE ? "claude" : s->kind == AG_CODEX ? "codex" : "agy", -1);
      text(cr, x + 34, yy + 4, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.icon, 1, nm, AL_L, 0); g_free(nm);
      text(cr, x + 110, yy + 4, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.text, 1, s->project, AL_L, 120);
      char *sn = g_ascii_strup(state_name(s->st), -1);
      text(cr, x + 236, yy + 4, T.mono, 7.5, s->st == S_WAITING ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL, s->st == S_WAITING ? T.emph : T.support, 1, sn, AL_L, 0); g_free(sn);
      text(cr, x + w - 12, yy + 4, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, dur, AL_R, 0);
    } else {
      state_glyph(cr, x + 17, yy + 11, 3.5, s->st, 1);
      logo(cr, agent_logo(s->kind), x + 28, yy + 5, 12, T.icon, 1);
      text(cr, x + 46, yy + 3, T.sans, 9, PANGO_WEIGHT_MEDIUM, T.text, 1, s->project, AL_L, 150);
      text(cr, x + w - 12, yy + 4, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, dur, AL_R, 0);
      g_snprintf(buf, sizeof buf, "%s · %s", agent_name(s->kind), state_name(s->st));
      text(cr, x + 46, yy + 18, T.sans, 7.5, PANGO_WEIGHT_NORMAL, s->st == S_WAITING ? T.emph : T.secondary, 1, buf, AL_L, 0);
      text(cr, x + w - 12, yy + 19, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, s->real ? "live" : "preview", AL_R, 0);
    }
    hit(x + 4, yy, w - 8, rh, HK_AGENT, i);
    yy += rh;
  }
  hl(cr, x + 12, yy + 4, w - 24, T.active, 1);
  /* launch a new session separately */
  double bx = x + 12;
  for (int i = 0; i < 3; i++) {
    gboolean hv = U.hk == HK_CC && U.hi == CC_AG0 + i;
    logo(cr, agent_logo(i), bx, yy + 15, 11, hv ? T.emph : T.support, 1);
    int tw = text(cr, bx + 16, yy + 13, FAM(st), 7.5, PANGO_WEIGHT_NORMAL, hv ? T.emph : T.secondary, 1, st == 2 ? (i == 0 ? "+CLAUDE" : i == 1 ? "+CODEX" : "+AGY") : (i == 0 ? "New Claude" : i == 1 ? "New Codex" : "New Antigravity"), AL_L, 0);
    cc_item(CC_AG0 + i, bx - 4, yy + 8, tw + 24, 24);
    bx += tw + 34;
  }
  hit(x, y, w, h, HK_AGENTS, 1);   /* keeps clicks inside from closing it */
  for (int i = 0; i < M.nsess; i++) { const Hit *hh = hit_find(HK_AGENT, i); if (hh) hit(hh->x, hh->y, hh->w, hh->h, HK_AGENT, i); }
  for (int i = 0; i < 3; i++) { const Hit *hh = hit_find(HK_CC, CC_AG0 + i); if (hh) hit(hh->x, hh->y, hh->w, hh->h, HK_CC, CC_AG0 + i); }
}

/* ------------------------------------------------------------------ telemetry details */
void pop_telem(cairo_t *cr, int st, double rx, double by) {
  if (U.detail_k != HK_TELEM) return;
  Telemetry *t = &M.tel;
  double w = 300, h = 36 + 6 + 42 + 5 * (st == 2 ? 15 : 17) + 10 + 15 + t->ntop * 14 + 10, x = rx - w, y = by - h;
  popover_bg(cr, x, y, w, h, st);
  char buf[96];
  title(cr, x + 12, y + 10, "System details", st);
  text(cr, x + w - 12, y + 12, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, "i5-4210M · 2 s", AL_R, 0);
  double yy = y + 36, iw = w - 24;
  hl(cr, x + 12, yy - 2, iw, T.active, 1); yy += 6;
  /* per-core bars */
  text(cr, x + 12, yy, FAM(st), 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, st == 2 ? "CORES" : "Per core", AL_L, 0);
  g_snprintf(buf, sizeof buf, "%.2f GHz", t->freq);
  text(cr, x + w - 12, yy, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.icon, 1, buf, AL_R, 0);
  yy += 16;
  int nc = MAX(1, t->ncores);
  double cw = (iw - (nc - 1) * 6) / nc;
  for (int i = 0; i < nc; i++) {
    if (st == 2) seg_bar(cr, x + 12 + i * (cw + 6), yy, cw, 5, t->core[i] / 100, 10, T.icon, T.active);
    else { fill(cr, x + 12 + i * (cw + 6), yy, cw, 4, T.active, 1); fill(cr, x + 12 + i * (cw + 6), yy, cw * t->core[i] / 100, 4, T.icon, 1); }
    g_snprintf(buf, sizeof buf, "%d", (int)t->core[i]);
    text(cr, x + 12 + i * (cw + 6), yy + 7, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_L, 0);
  }
  yy += 26;
  g_snprintf(buf, sizeof buf, "%.1f of %.1f GiB free", t->mem_avail, t->mem_total);
  yy = kv_row(cr, x + 12, yy, iw, "memory", buf, st);
  g_snprintf(buf, sizeof buf, "%.1f / %.1f GiB", t->swap_used, t->swap_total);
  yy = kv_row(cr, x + 12, yy, iw, "swap", buf, st);
  g_snprintf(buf, sizeof buf, "↓ %.0f  ↑ %.0f KiB/s", t->rx, t->tx);
  yy = kv_row(cr, x + 12, yy, iw, "network", buf, st);
  if (M.sys.bat_ok) { g_snprintf(buf, sizeof buf, "%d%% · %s%s", M.sys.bat, M.sys.bat_state, M.sys.bat_w > 0.05 ? "" : ""); yy = kv_row(cr, x + 12, yy, iw, "battery", buf, st); }
  if (t->temp_ok) { g_snprintf(buf, sizeof buf, "%.0f °C package", t->temp); yy = kv_row(cr, x + 12, yy, iw, "temperature", buf, st); }
  else yy = kv_row(cr, x + 12, yy, iw, "temperature", "no sensor", st);
  hl(cr, x + 12, yy + 2, iw, T.active, 1); yy += 10;
  text(cr, x + 12, yy, FAM(st), 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, st == 2 ? "TOP PROCESSES" : "Top processes", AL_L, 0);
  text(cr, x + w - 60, yy, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "CPU", AL_R, 0);
  text(cr, x + w - 12, yy, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "MEM", AL_R, 0);
  yy += 15;
  for (int i = 0; i < t->ntop; i++) {
    text(cr, x + 12, yy, T.mono, 7.5, PANGO_WEIGHT_NORMAL, i == 0 ? T.text : T.icon, 1, t->top[i].name, AL_L, 150);
    g_snprintf(buf, sizeof buf, "%.0f%%", t->top[i].cpu); text(cr, x + w - 60, yy, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.support, 1, buf, AL_R, 0);
    g_snprintf(buf, sizeof buf, "%.0fM", t->top[i].mem); text(cr, x + w - 12, yy, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_R, 0);
    yy += 14;
  }
  hit(x, y, w, h, HK_TELEM, 1);
}

/* ------------------------------------------------------------------ quota hover (existing detail, restyled) */
void pop_quota(cairo_t *cr, int st) {
  int i = U.hk == HK_QUOTA ? U.hi : U.detail_k == HK_QUOTA ? U.detail_i : -1;
  if (i < 0) return;
  const Hit *a = hit_find(HK_QUOTA, i);
  Quota *q = &M.quota[i];
  int ns = 0; for (int k = 0; k < M.nsess; k++) if ((int)M.sess[k].kind == i) ns++;
  double w = 252, h = 104 + ns * 16, x, y;
  place(&x, &y, w, h, a, 1);
  popover_bg(cr, x, y, w, h, st);
  title(cr, x + 12, y + 10, agent_name(i), st);
  char buf[64];
  g_snprintf(buf, sizeof buf, "%d%% left · %s window", (int)q->remaining, q->win);
  text(cr, x + 12, y + 32, T.mono, 8, PANGO_WEIGHT_NORMAL, T.text, 1, buf, AL_L, 0);
  seg_bar(cr, x + 12, y + 50, w - 24, 2, q->remaining / 100, (int)((w - 24) / 4), T.icon, T.active);
  char left[16]; fmt_left(q->resets - now_s(), left, sizeof left);
  g_snprintf(buf, sizeof buf, "resets in %s", left);
  text(cr, x + 12, y + 58, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.secondary, 1, buf, AL_L, 0);
  double yy = y + 80;
  hl(cr, x + 12, yy - 4, w - 24, T.active, 1);
  if (!ns) text(cr, x + 12, yy, FAM(st), 8, PANGO_WEIGHT_NORMAL, T.secondary, 1, "no running sessions", AL_L, 0);
  for (int k = 0; k < M.nsess; k++) if ((int)M.sess[k].kind == i) {
    state_glyph(cr, x + 15, yy + 7, 3, M.sess[k].st, 1);
    g_snprintf(buf, sizeof buf, "%s · %s", M.sess[k].project, state_name(M.sess[k].st));
    text(cr, x + 24, yy, FAM(st), 8, PANGO_WEIGHT_NORMAL, T.icon, 1, buf, AL_L, w - 40);
    yy += 16;
  }
}

/* ------------------------------------------------------------------ Command Center secondary pages (shared) */
static double page_head(cairo_t *cr, int st, double x, double y, double w, const char *t) {
  gboolean hot = cc_hot(CC_BACK);
  icon(cr, "back", x + 5, y + 8, 11, hot ? T.emph : T.support, 1);
  if (st == 2) { char *u = g_ascii_strup(t, -1); text_sp(cr, x + 18, y + 2, T.mono, 8, PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, u, AL_L, 0.8); g_free(u); }
  else text(cr, x + 18, y, T.sans, 10.5, PANGO_WEIGHT_MEDIUM, hot ? T.emph : T.text, 1, t, AL_L, 0);
  cc_item(CC_BACK, x - 4, y - 4, 150, 24);
  hl(cr, x, y + 24, w, T.active, 1);
  return y + 34;
}
static void radio(cairo_t *cr, double x, double y, gboolean on, int st) {
  if (st == 2) { box(cr, x, y, 9, 9, on ? T.text : T.border, 1); if (on) fill(cr, x + 2, y + 2, 5, 5, T.emph, 1); }
  else { cairo_new_path(cr); col(cr, on ? T.text : T.border, 1); cairo_set_line_width(cr, 1); cairo_arc(cr, x + 4.5, y + 4.5, 4.5, 0, 2 * G_PI); cairo_stroke(cr);
         if (on) { cairo_arc(cr, x + 4.5, y + 4.5, 2.2, 0, 2 * G_PI); cairo_fill(cr); } }
}
static double label(cairo_t *cr, int st, double x, double y, const char *t) {
  if (st == 2) { char *u = g_ascii_strup(t, -1); text_sp(cr, x, y, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, u, AL_L, 0.8); g_free(u); }
  else text_sp(cr, x, y, T.sans, 7, PANGO_WEIGHT_SEMIBOLD, T.secondary, 1, t, AL_L, st == 0 ? 0.6 : 1.2);
  return y + 18;
}
double cc_page_audio(cairo_t *cr, int st, double x, double y, double w) {
  y = page_head(cr, st, x, y, w, "Sound");
  y = label(cr, st, x, y, st == 0 ? "Output" : "OUTPUT");
  for (int i = 0; i < M.sys.noutputs; i++) {
    gboolean on = i == M.sys.cur_output, hot = cc_hot(CC_OUT0 + i);
    if (hot) fill(cr, x - 4, y - 3, w + 8, 24, T.surface2, 1);
    radio(cr, x + 2, y + 4, on, st);
    icon(cr, strstr(M.sys.outputs[i], "Headphone") || strstr(M.sys.outputs[i], "Bluetooth") ? "phones" : "speaker", x + 26, y + 8, 12, on ? T.text : T.secondary, 1);
    text(cr, x + 40, y + 1, FAM(st), 8.5, on ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL, on ? T.text : T.icon, 1, M.sys.outputs[i], AL_L, w - 50);
    cc_item(CC_OUT0 + i, x - 4, y - 3, w + 8, 24);
    y += 26;
  }
  y += 6;
  char buf[32]; g_snprintf(buf, sizeof buf, "%d%%", M.sys.vol);
  icon(cr, M.sys.muted ? "mute" : "vol", x + 8, y + 8, 13, T.icon, 1);
  slider(cr, x + 28, y + 8, w - 72, M.sys.vol / 100.0, st, cc_focused(CC_VOL));
  cc_item(CC_VOL, x + 28, y - 2, w - 72, 20);
  text(cr, x + w, y + 1, T.mono, 8, PANGO_WEIGHT_NORMAL, T.support, 1, buf, AL_R, 0);
  y += 30;
  y = label(cr, st, x, y, st == 0 ? "Input" : "INPUT");
  icon(cr, M.sys.mic_muted ? "micoff" : "mic", x + 8, y + 8, 12, T.icon, 1);
  text(cr, x + 28, y + 1, FAM(st), 8.5, PANGO_WEIGHT_NORMAL, T.icon, 1, M.sys.mic_muted ? "Microphone muted" : "Built-in microphone · live", AL_L, w - 80);
  toggle(cr, x + w - 26, y + 2, !M.sys.mic_muted, st == 1 ? 1 : 0);
  cc_item(CC_MIC, x + w - 30, y - 2, 34, 20);
  y += 28;
  text(cr, x, y, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "devices: pactl (read-only) · switching is simulated in the preview", AL_L, w);
  return y + 14;
}
double cc_page_widgets(cairo_t *cr, int st, double x, double y, double w) {
  y = page_head(cr, st, x, y, w, "Desktop widgets");
  for (int i = 0; i < 6; i++) {
    gboolean hot = cc_hot(CC_W0 + i);
    if (hot) fill(cr, x - 4, y - 4, w + 8, 26, T.surface2, 1);
    text(cr, x, y, FAM(st), 9, PANGO_WEIGHT_NORMAL, U.widgets[i] ? T.text : T.secondary, 1, WIDGET_NAMES[i], AL_L, 0);
    toggle(cr, x + w - 24, y + 2, U.widgets[i], st == 1 ? 1 : 0);
    cc_item(CC_W0 + i, x - 4, y - 4, w + 8, 26);
    y += 28;
  }
  hl(cr, x, y, w, T.active, 1); y += 10;
  gboolean hot = cc_hot(CC_FOCUS);
  if (hot) fill(cr, x - 4, y - 4, w + 8, 26, T.surface2, 1);
  text(cr, x, y, FAM(st), 9, PANGO_WEIGHT_MEDIUM, T.text, 1, "Focus mode", AL_L, 0);
  text(cr, x + 80, y + 1, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "Super+Shift+F", AL_L, 0);
  toggle(cr, x + w - 24, y + 2, U.focus_mode, st == 1 ? 1 : 0);
  cc_item(CC_FOCUS, x - 4, y - 4, w + 8, 26);
  y += 30;
  text(cr, x, y, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "hidden widgets stop all their sampling and refreshes", AL_L, w);
  return y + 14;
}
double cc_page_network(cairo_t *cr, int st, double x, double y, double w) {
  y = page_head(cr, st, x, y, w, "Network");
  gboolean hot = cc_hot(CC_WIFI);
  text(cr, x, y, FAM(st), 9, PANGO_WEIGHT_MEDIUM, T.text, 1, st == 2 ? "WLAN" : "Wi-Fi", AL_L, 0);
  toggle(cr, x + w - 24, y + 2, M.sys.wifi_on, st == 1 ? 1 : 0);
  if (hot) box(cr, x + w - 28, y - 2, 32, 20, T.support, 1);
  cc_item(CC_WIFI, x + w - 30, y - 4, 34, 22);
  y += 26;
  for (int i = 0; i < M.sys.nwifi && M.sys.wifi_on; i++) {
    gboolean cur = i == 0, h = cc_hot(CC_NET0 + i);
    if (h) fill(cr, x - 4, y - 3, w + 8, 24, T.surface2, 1);
    int bars = M.sys.wifi_sig[i] / 25 + 1;
    for (int b = 0; b < 4; b++) fill(cr, x + b * 4, y + 12 - b * 3, 3, 3 + b * 3, b < bars ? (cur ? T.text : T.support) : T.active, 1);
    text(cr, x + 26, y + 1, FAM(st), 8.5, cur ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL, cur ? T.text : T.icon, 1, M.sys.wifi_list[i], AL_L, w - 120);
    char buf[32]; g_snprintf(buf, sizeof buf, cur ? "connected · %d%%" : "%d%%", M.sys.wifi_sig[i]);
    text(cr, x + w, y + 2, T.mono, 7.5, PANGO_WEIGHT_NORMAL, cur ? T.support : T.inactive, 1, buf, AL_R, 0);
    cc_item(CC_NET0 + i, x - 4, y - 3, w + 8, 24);
    y += 26;
  }
  hl(cr, x, y + 2, w, T.active, 1); y += 12;
  text(cr, x, y, FAM(st), 9, PANGO_WEIGHT_MEDIUM, T.text, 1, st == 2 ? "BLUETOOTH" : "Bluetooth", AL_L, 0);
  text(cr, x + 90, y + 1, T.mono, 7.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, M.sys.bt_on ? "on · no paired device connected" : "off", AL_L, 0);
  toggle(cr, x + w - 24, y + 2, M.sys.bt_on, st == 1 ? 1 : 0);
  cc_item(CC_BT, x + w - 30, y - 4, 34, 22);
  y += 28;
  text(cr, x, y, T.mono, 6.5, PANGO_WEIGHT_NORMAL, T.inactive, 1, "network names are sanitized in the preview · actions simulated", AL_L, w);
  return y + 14;
}
