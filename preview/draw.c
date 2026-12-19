/* MONO 2.0 preview — shared drawing primitives (same rules as monodesk: grayscale AA, no shadows/blur/colour). */
#include "m2.h"
#include <math.h>
#include <string.h>

UI U;

/* ------------------------------------------------------------------ hit regions (rebuilt every frame) */
static Hit hits[768]; static int nhits;
int cc_order[96], cc_norder;
void hits_reset(void) { nhits = 0; cc_norder = 0; }
void hit(double x, double y, double w, double h, int kind, int idx) {
  if (nhits < (int)G_N_ELEMENTS(hits)) hits[nhits++] = (Hit){x, y, w, h, kind, idx};
}
const Hit *hit_at(double x, double y) {
  for (int i = nhits - 1; i >= 0; i--)          /* last registered = top-most */
    if (x >= hits[i].x && x < hits[i].x + hits[i].w && y >= hits[i].y && y < hits[i].y + hits[i].h) return &hits[i];
  return NULL;
}
const Hit *hit_find(int kind, int idx) {
  for (int i = 0; i < nhits; i++) if (hits[i].kind == kind && hits[i].idx == idx) return &hits[i];
  return NULL;
}
void cc_item(int id, double x, double y, double w, double h) { hit(x, y, w, h, HK_CC, id); if (cc_norder < 96) cc_order[cc_norder++] = id; }
gboolean cc_focused(int id) { return U.cc_open && U.cc_focus == id; }
gboolean cc_hot(int id) { return cc_focused(id) || (U.hk == HK_CC && U.hi == id); }

/* ------------------------------------------------------------------ colour + text */
void col(cairo_t *cr, RGB c, double a) { cairo_set_source_rgba(cr, c.r, c.g, c.b, a); }
RGB gray(int v) { return (RGB){v / 255.0, v / 255.0, v / 255.0}; }

PangoLayout *lay(cairo_t *cr, const char *fam, double size, int weight, const char *s) {
  static cairo_font_options_t *fo;
  if (!fo) {
    fo = cairo_font_options_create();
    cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_ON);
  }
  PangoLayout *l = pango_cairo_create_layout(cr);
  pango_cairo_context_set_font_options(pango_layout_get_context(l), fo);
  pango_layout_context_changed(l);
  PangoFontDescription *d = pango_font_description_new();
  pango_font_description_set_family(d, fam);
  pango_font_description_set_size(d, (int)(size * PANGO_SCALE));
  pango_font_description_set_weight(d, weight);
  pango_layout_set_font_description(l, d);
  pango_font_description_free(d);
  pango_layout_set_text(l, s, -1);
  return l;
}

static int show(cairo_t *cr, PangoLayout *l, double x, double y, RGB c, double a, int align, int maxw) {
  if (maxw > 0) { pango_layout_set_width(l, maxw * PANGO_SCALE); pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END); pango_layout_set_single_paragraph_mode(l, TRUE); }
  int w, h; pango_layout_get_pixel_size(l, &w, &h);
  if (maxw > 0) { PangoRectangle ink, log; pango_layout_get_pixel_extents(l, &ink, &log); w = log.width; }
  double ox = align == AL_C ? -w / 2.0 : align == AL_R ? -w : 0;
  col(cr, c, a);
  cairo_move_to(cr, round(x + ox), round(y));
  pango_cairo_show_layout(cr, l);
  return w;
}
int text(cairo_t *cr, double x, double y, const char *fam, double size, int weight, RGB c, double a, const char *s, int align, int maxw) {
  PangoLayout *l = lay(cr, fam, size, weight, s);
  int w = show(cr, l, x, y, c, a, align, maxw);
  g_object_unref(l);
  return w;
}
int text_w(cairo_t *cr, const char *fam, double size, int weight, const char *s) {
  PangoLayout *l = lay(cr, fam, size, weight, s); int w, h; pango_layout_get_pixel_size(l, &w, &h); g_object_unref(l); return w;
}
int text_sp(cairo_t *cr, double x, double y, const char *fam, double size, int weight, RGB c, double a, const char *s, int align, double sp) {
  PangoLayout *l = lay(cr, fam, size, weight, s);
  PangoAttrList *al = pango_attr_list_new();
  pango_attr_list_insert(al, pango_attr_letter_spacing_new((int)(sp * PANGO_SCALE)));
  pango_layout_set_attributes(l, al);
  pango_attr_list_unref(al);
  int w = show(cr, l, x, y, c, a, align, 0);
  g_object_unref(l);
  return w;
}

/* ------------------------------------------------------------------ geometry */
void fill(cairo_t *cr, double x, double y, double w, double h, RGB c, double a) { col(cr, c, a); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
void box(cairo_t *cr, double x, double y, double w, double h, RGB c, double a) {
  col(cr, c, a); cairo_set_line_width(cr, 1); cairo_rectangle(cr, floor(x) + .5, floor(y) + .5, floor(w) - 1, floor(h) - 1); cairo_stroke(cr);
}
void hl(cairo_t *cr, double x, double y, double w, RGB c, double a) { fill(cr, floor(x), floor(y), floor(w), 1, c, a); }
void vl(cairo_t *cr, double x, double y, double h, RGB c, double a) { fill(cr, floor(x), floor(y), 1, floor(h), c, a); }
void corners(cairo_t *cr, double x, double y, double w, double h, double n, RGB c, double a) {
  x = floor(x); y = floor(y); w = floor(w); h = floor(h);
  col(cr, c, a);
  cairo_rectangle(cr, x, y, n, 1); cairo_rectangle(cr, x, y, 1, n);
  cairo_rectangle(cr, x + w - n, y, n, 1); cairo_rectangle(cr, x + w - 1, y, 1, n);
  cairo_rectangle(cr, x, y + h - 1, n, 1); cairo_rectangle(cr, x, y + h - n, 1, n);
  cairo_rectangle(cr, x + w - n, y + h - 1, n, 1); cairo_rectangle(cr, x + w - 1, y + h - n, 1, n);
  cairo_fill(cr);
}

void logo(cairo_t *cr, const char *name, double x, double y, int px, RGB c, double a) {
  static GHashTable *cache;
  if (!cache) cache = g_hash_table_new(g_str_hash, g_str_equal);
  char key[64]; g_snprintf(key, sizeof key, "%s@%d", name, px);
  cairo_surface_t *s = g_hash_table_lookup(cache, key);
  if (!s) {
    char *f = g_strdup_printf("%s.svg", name);
    char *p = g_build_filename(g_get_user_data_dir(), "monodesk", "logos", f, NULL);
    GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_size(p, px, px, NULL);
    if (!pb) { g_free(p); p = g_build_filename("..", "assets", "logos", f, NULL); pb = gdk_pixbuf_new_from_file_at_size(p, px, px, NULL); }
    g_free(f); g_free(p);
    if (!pb) return;
    s = gdk_cairo_surface_create_from_pixbuf(pb, 1, NULL);
    g_object_unref(pb);
    g_hash_table_insert(cache, g_strdup(key), s);
  }
  col(cr, c, a);
  cairo_mask_surface(cr, s, round(x), round(y));
}

/* ------------------------------------------------------------------ wallpaper + protected region */
static double wp_sc, wp_ox, wp_oy; static int wp_w, wp_h;
GdkRectangle protected_rect(void) {
  if (!wp_w) { if (!gdk_pixbuf_get_file_info(T.wallpaper, &wp_w, &wp_h)) { wp_w = U.W; wp_h = U.H; } }
  wp_sc = MAX((double)U.W / wp_w, (double)U.H / wp_h);
  wp_ox = (U.W - wp_w * wp_sc) / 2; wp_oy = (U.H - wp_h * wp_sc) / 2;
  GdkRectangle p;
  p.x = wp_ox + T.px0 * wp_w * wp_sc - T.ppad; p.y = wp_oy + T.py0 * wp_h * wp_sc - T.ppad;
  p.width = (T.px1 - T.px0) * wp_w * wp_sc + 2 * T.ppad; p.height = (T.py1 - T.py0) * wp_h * wp_sc + 2 * T.ppad;
  return p;
}
void draw_wallpaper(cairo_t *cr) {
  static cairo_surface_t *s; static int sw, sh;
  protected_rect();
  if (!s || sw != U.W || sh != U.H) {
    if (s) cairo_surface_destroy(s);
    GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(T.wallpaper, wp_w * wp_sc + .5, wp_h * wp_sc + .5, TRUE, NULL);
    s = pb ? gdk_cairo_surface_create_from_pixbuf(pb, 1, NULL) : NULL;
    if (pb) g_object_unref(pb);
    sw = U.W; sh = U.H;
  }
  cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr);
  if (s) { cairo_set_source_surface(cr, s, round(wp_ox), round(wp_oy)); cairo_paint(cr); }
}

/* ------------------------------------------------------------------ icons (1.2 px line drawings) */
void icon(cairo_t *cr, const char *n, double cx, double cy, double s, RGB c, double a) {
  cairo_new_path(cr);
  col(cr, c, a);
  cairo_save(cr);
  cairo_translate(cr, cx, cy);
  cairo_scale(cr, s / 16.0, s / 16.0);
  cairo_set_line_width(cr, 1.25 * 16.0 / s);
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND); cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
  if (!strcmp(n, "wifi")) {
    for (int i = 1; i <= 3; i++) { cairo_new_sub_path(cr); cairo_arc(cr, 0, 5, i * 3.6, -G_PI * 0.75, -G_PI * 0.25); }
    cairo_stroke(cr); cairo_arc(cr, 0, 5, 1.2, 0, 2 * G_PI); cairo_fill(cr);
  } else if (!strcmp(n, "bt")) {
    cairo_move_to(cr, -4, -3.5); cairo_line_to(cr, 4, 3.5); cairo_line_to(cr, 0, 7); cairo_line_to(cr, 0, -7); cairo_line_to(cr, 4, -3.5); cairo_line_to(cr, -4, 3.5); cairo_stroke(cr);
  } else if (!strcmp(n, "vol") || !strcmp(n, "mute")) {
    cairo_move_to(cr, -7, -2.5); cairo_line_to(cr, -4, -2.5); cairo_line_to(cr, 0, -6); cairo_line_to(cr, 0, 6); cairo_line_to(cr, -4, 2.5); cairo_line_to(cr, -7, 2.5); cairo_close_path(cr); cairo_fill(cr);
    if (!strcmp(n, "vol")) { cairo_arc(cr, 0, 0, 4, -G_PI / 3.5, G_PI / 3.5); cairo_stroke(cr); cairo_arc(cr, 0, 0, 7, -G_PI / 3.5, G_PI / 3.5); cairo_stroke(cr); }
    else { cairo_move_to(cr, 3, -3); cairo_line_to(cr, 8, 3); cairo_move_to(cr, 8, -3); cairo_line_to(cr, 3, 3); cairo_stroke(cr); }
  } else if (!strcmp(n, "mic") || !strcmp(n, "micoff")) {
    cairo_rectangle(cr, -2.5, -7, 5, 9); cairo_stroke(cr);
    cairo_arc(cr, 0, 0, 5.5, 0, G_PI); cairo_stroke(cr); cairo_move_to(cr, 0, 5.5); cairo_line_to(cr, 0, 8); cairo_stroke(cr);
    if (!strcmp(n, "micoff")) { cairo_move_to(cr, -7, -7); cairo_line_to(cr, 7, 7); cairo_stroke(cr); }
  } else if (!strcmp(n, "sun")) {
    cairo_arc(cr, 0, 0, 3.4, 0, 2 * G_PI); cairo_stroke(cr);
    for (int i = 0; i < 8; i++) { double t = i * G_PI / 4; cairo_move_to(cr, cos(t) * 5.8, sin(t) * 5.8); cairo_line_to(cr, cos(t) * 7.6, sin(t) * 7.6); }
    cairo_stroke(cr);
  } else if (!strcmp(n, "moon")) {
    cairo_arc(cr, 0, 0, 6.5, G_PI * 0.15, G_PI * 1.85); cairo_arc_negative(cr, 3.2, -1.6, 4.8, G_PI * 1.55, G_PI * 0.45); cairo_close_path(cr); cairo_stroke(cr);
  } else if (!strcmp(n, "bat")) {
    cairo_rectangle(cr, -7.5, -4, 13, 8); cairo_stroke(cr); cairo_rectangle(cr, 6.2, -1.8, 1.6, 3.6); cairo_fill(cr);
    double f = M.sys.bat_ok ? M.sys.bat / 100.0 : 1; cairo_rectangle(cr, -5.8, -2.3, 9.6 * f, 4.6); cairo_fill(cr);
  } else if (!strcmp(n, "power")) {
    cairo_arc(cr, 0, 0.8, 6, -G_PI * 0.32, G_PI * 1.32); cairo_stroke(cr); cairo_move_to(cr, 0, -7); cairo_line_to(cr, 0, -1); cairo_stroke(cr);
  } else if (!strcmp(n, "grid")) {
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) cairo_rectangle(cr, i * 5 - 1.2, j * 5 - 1.2, 2.4, 2.4);
    cairo_fill(cr);
  } else if (!strcmp(n, "sliders")) {   /* Command Center trigger */
    cairo_move_to(cr, -7, -3.5); cairo_line_to(cr, 7, -3.5); cairo_move_to(cr, -7, 3.5); cairo_line_to(cr, 7, 3.5); cairo_stroke(cr);
    cairo_arc(cr, 2.5, -3.5, 2.2, 0, 2 * G_PI); cairo_fill(cr); cairo_arc(cr, -2.5, 3.5, 2.2, 0, 2 * G_PI); cairo_fill(cr);
  } else if (!strcmp(n, "layers")) {
    cairo_move_to(cr, 0, -6); cairo_line_to(cr, 7, -2.5); cairo_line_to(cr, 0, 1); cairo_line_to(cr, -7, -2.5); cairo_close_path(cr); cairo_stroke(cr);
    cairo_move_to(cr, -7, 1.5); cairo_line_to(cr, 0, 5); cairo_line_to(cr, 7, 1.5); cairo_stroke(cr);
  } else if (!strcmp(n, "gear")) {
    cairo_arc(cr, 0, 0, 2.6, 0, 2 * G_PI); cairo_stroke(cr);
    for (int i = 0; i < 6; i++) { double t = i * G_PI / 3; cairo_move_to(cr, cos(t) * 4.6, sin(t) * 4.6); cairo_line_to(cr, cos(t) * 7, sin(t) * 7); }
    cairo_stroke(cr); cairo_arc(cr, 0, 0, 5.2, 0, 2 * G_PI); cairo_stroke(cr);
  } else if (!strcmp(n, "chev")) {
    cairo_move_to(cr, -2, -4.5); cairo_line_to(cr, 2.5, 0); cairo_line_to(cr, -2, 4.5); cairo_stroke(cr);
  } else if (!strcmp(n, "back")) {
    cairo_move_to(cr, 2, -4.5); cairo_line_to(cr, -2.5, 0); cairo_line_to(cr, 2, 4.5); cairo_stroke(cr);
  } else if (!strcmp(n, "prev") || !strcmp(n, "next")) {
    double d = !strcmp(n, "prev") ? -1 : 1;
    cairo_move_to(cr, -3.5 * d, -4.5); cairo_line_to(cr, 2.5 * d, 0); cairo_line_to(cr, -3.5 * d, 4.5); cairo_close_path(cr); cairo_fill(cr);
    cairo_rectangle(cr, d < 0 ? -4.5 : 3, -4.5, 1.4, 9); cairo_fill(cr);
  } else if (!strcmp(n, "play")) {
    cairo_move_to(cr, -3.5, -5.5); cairo_line_to(cr, 5, 0); cairo_line_to(cr, -3.5, 5.5); cairo_close_path(cr); cairo_fill(cr);
  } else if (!strcmp(n, "pause")) {
    cairo_rectangle(cr, -4, -5, 2.6, 10); cairo_rectangle(cr, 1.4, -5, 2.6, 10); cairo_fill(cr);
  } else if (!strcmp(n, "term")) {
    cairo_move_to(cr, -6, -4); cairo_line_to(cr, -2, 0); cairo_line_to(cr, -6, 4); cairo_stroke(cr); cairo_move_to(cr, 0, 5); cairo_line_to(cr, 6, 5); cairo_stroke(cr);
  } else if (!strcmp(n, "plus")) {
    cairo_move_to(cr, -5, 0); cairo_line_to(cr, 5, 0); cairo_move_to(cr, 0, -5); cairo_line_to(cr, 0, 5); cairo_stroke(cr);
  } else if (!strcmp(n, "branch")) {
    cairo_arc(cr, -3, -5, 1.8, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, -3, 5, 1.8, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, 4, -3, 1.8, 0, 2 * G_PI); cairo_stroke(cr);
    cairo_move_to(cr, -3, -3.2); cairo_line_to(cr, -3, 3.2); cairo_move_to(cr, 4, -1.2); cairo_curve_to(cr, 4, 2, -3, 1, -3, 3.2); cairo_stroke(cr);
  } else if (!strcmp(n, "dnd")) {
    cairo_arc(cr, 0, 0, 6.5, 0, 2 * G_PI); cairo_stroke(cr); cairo_move_to(cr, -3.5, 0); cairo_line_to(cr, 3.5, 0); cairo_stroke(cr);
  } else if (!strcmp(n, "bolt")) {
    cairo_move_to(cr, 1.5, -7); cairo_line_to(cr, -4, 1); cairo_line_to(cr, 0, 1); cairo_line_to(cr, -1.5, 7); cairo_line_to(cr, 4, -1); cairo_line_to(cr, 0, -1); cairo_close_path(cr); cairo_fill(cr);
  } else if (!strcmp(n, "check")) {
    cairo_move_to(cr, -5, 0); cairo_line_to(cr, -1.5, 3.5); cairo_line_to(cr, 5.5, -4); cairo_stroke(cr);
  } else if (!strcmp(n, "speaker")) {
    cairo_rectangle(cr, -5, -7, 10, 14); cairo_stroke(cr); cairo_arc(cr, 0, 2, 2.6, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, 0, -3.5, 1, 0, 2 * G_PI); cairo_fill(cr);
  } else if (!strcmp(n, "phones")) {
    cairo_arc(cr, 0, 1, 6, G_PI, 0); cairo_stroke(cr); cairo_rectangle(cr, -7, 1, 3, 6); cairo_rectangle(cr, 4, 1, 3, 6); cairo_fill(cr);
  }
  cairo_restore(cr);
}

/* ------------------------------------------------------------------ top bar (re-drawn faithfully; no live capture) */
static void island(cairo_t *cr, double x, double w, double h) {
  double r = 5;
  cairo_new_path(cr);
  cairo_move_to(cr, x, 0); cairo_line_to(cr, x + w, 0); cairo_line_to(cr, x + w, h - r);
  cairo_arc(cr, x + w - r, h - r, r, 0, G_PI / 2); cairo_line_to(cr, x + r, h);
  cairo_arc(cr, x + r, h - r, r, G_PI / 2, G_PI); cairo_close_path(cr);
  col(cr, T.bg, 1); cairo_fill_preserve(cr);
  cairo_set_line_width(cr, 1); col(cr, gray(0x1e), 1);
  cairo_save(cr); cairo_translate(cr, .5, -.5); cairo_stroke(cr); cairo_restore(cr);
}
void draw_panel(cairo_t *cr) {
  int h = 28;
  /* left: launcher + workspaces */
  island(cr, 0, 148, h);
  fill(cr, 0, 0, 28, h - 1, gray(0x06), 1);
  icon(cr, "grid", 14, 14, 11, T.support, 1);
  const char *ws[] = {"01", "02", "03", "04"};
  for (int i = 0; i < 4; i++) {
    gboolean cur = i == 1;
    text(cr, 43 + i * 30, 6, T.mono, 8, PANGO_WEIGHT_NORMAL, cur ? T.text : T.inactive, 1, ws[i], AL_C, 0);
    if (cur) hl(cr, 34 + i * 30, h - 2, 18, T.text, 1);
  }
  /* centre: date · time */
  GDateTime *now = g_date_time_new_now_local();
  char *clock = U.shot ? g_strdup("20 Dec · 10:42") : g_date_time_format(now, "%d %b · %H:%M");
  g_date_time_unref(now);
  int cw = text_w(cr, T.mono, 8.5, PANGO_WEIGHT_NORMAL, clock) + 24;
  island(cr, (U.W - cw) / 2.0, cw, h);
  text(cr, U.W / 2.0, 6, T.mono, 8.5, PANGO_WEIGHT_NORMAL, T.text, 1, clock, AL_C, 0);
  g_free(clock);
  /* right: bluetooth, network, layout, volume, battery, [command center], power */
  double rw = 196, rx = U.W - rw;
  island(cr, rx, rw, h);
  double x = rx + 14;
  icon(cr, "bt", x, 14, 12, T.icon, 1); x += 22;
  icon(cr, "wifi", x, 14, 13, T.icon, 1); x += 20;
  text(cr, x, 7, T.mono, 8, PANGO_WEIGHT_NORMAL, T.support, 1, "US", AL_L, 0); x += 24;
  icon(cr, "vol", x, 14, 13, T.icon, 1); x += 18;
  icon(cr, "bat", x + 2, 14, 13, T.icon, 1); x += 13;
  text(cr, x, 7, T.mono, 8, PANGO_WEIGHT_NORMAL, T.support, 1, "100%", AL_L, 0); x += 38;
  /* Command Center trigger (new): same weight as the other indicators, brighter when open */
  gboolean on = U.cc_open, hv = U.hk == HK_CCBTN;
  if (on) fill(cr, x - 10, 0, 21, h - 1, gray(0x18), 1);
  icon(cr, "sliders", x, 14, 12, on || hv ? T.emph : T.icon, 1);
  hit(x - 10, 0, 21, h, HK_CCBTN, 0);
  x += 20;
  icon(cr, "power", x, 14, 11, T.secondary, 1);
}

/* ------------------------------------------------------------------ agent state glyphs (monochrome) */
void state_glyph(cairo_t *cr, double cx, double cy, double r, AState s, double a) {
  cairo_new_path(cr);
  cairo_set_line_width(cr, 1);
  switch (s) {
    case S_IDLE: col(cr, T.inactive, a); cairo_arc(cr, cx, cy, r, 0, 2 * G_PI); cairo_fill(cr); break;
    case S_WAITING: col(cr, T.emph, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr); break;
    case S_UNKNOWN: col(cr, T.secondary, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr);
      cairo_arc(cr, cx, cy, r * 0.35, 0, 2 * G_PI); cairo_fill(cr); break;
    case S_ERROR: col(cr, T.emph, a); cairo_rectangle(cr, cx - .8, cy - r, 1.6, r * 1.3); cairo_rectangle(cr, cx - .8, cy + r * 0.55, 1.6, 1.6); cairo_fill(cr); break;
    case S_DONE: col(cr, T.support, a); cairo_set_line_width(cr, 1.3);
      cairo_move_to(cr, cx - r, cy); cairo_line_to(cr, cx - r * 0.3, cy + r * 0.7); cairo_line_to(cr, cx + r, cy - r * 0.7); cairo_stroke(cr); break;
    case S_OFFLINE: col(cr, T.border, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr); break;
    default: col(cr, T.emph, a); cairo_arc(cr, cx, cy, r, 0, 2 * G_PI); cairo_fill(cr); break;   /* working */
  }
}

/* ------------------------------------------------------------------ music (existing visual direction) */
void spectrum(cairo_t *cr, double x, double y, double w, double h, gboolean playing, int style) {
  int n = M.nbars; if (!n) return;
  double slot = w / n; int rows = h / 3;
  double base = y + h;
  for (int c = 0; c < rows; c++) {
    gboolean any = FALSE;
    for (int b = 0; b < n; b++) {
      double v = playing ? M.bars[b] : 0;
      if (v < 0.004 || (int)ceil(v * h / 3.0) <= c) continue;
      cairo_rectangle(cr, (int)(x + b * slot + slot / 2 - 1), base - 2 - c * 3, 2, 2);
      any = TRUE;
    }
    if (!any) break;
    col(cr, T.support, 0.30 + 0.55 * (1 - (double)c / rows));
    cairo_fill(cr);
  }
  if (!playing) {   /* paused: a single resting row of cells keeps the composition anchored */
    for (int b = 0; b < n; b++) cairo_rectangle(cr, (int)(x + b * slot + slot / 2 - 1), base - 2, 2, 2);
    col(cr, T.support, style == 2 ? 0.22 : 0.16); cairo_fill(cr);
  }
}
void music_block(cairo_t *cr, double cx, double y, double w, int style) {
  if (!M.music.present) return;
  gboolean pl = M.music.playing;
  text(cr, cx, y, T.sans, 11.0, PANGO_WEIGHT_MEDIUM, T.text, pl ? 0.92 : 0.55, M.music.title, AL_C, w * 0.86);
  text(cr, cx, y + 19, T.sans, 8.5, PANGO_WEIGHT_NORMAL, T.secondary, pl ? 1 : 0.8, M.music.artist, AL_C, w * 0.7);
  spectrum(cr, cx - w / 2, y + 44, w, 40, pl, style);
  hit(cx - w / 2, y, w, 116, HK_MUSIC, 0);
  if (U.hk == HK_MUSIC || !pl) {    /* hover (or paused): progress + controls, as in monodesk */
    double py = y + 44 + 40 + 5;
    hl(cr, cx - w / 2, py, w, T.active, 1);
    hl(cr, cx - w / 2, py, w * M.music.pos / M.music.len, T.support, 1);
    const char *ic[] = {"prev", pl ? "pause" : "play", "next"};
    for (int i = 0; i < 3; i++) icon(cr, ic[i], cx + (i - 1) * 30, py + 15, 13, i == 1 ? T.text : T.support, U.hk == HK_MUSIC || i == 1 ? 1 : 0.7);
  }
}

/* ------------------------------------------------------------------ notes (existing behaviour; preview text is simulated) */
int notes_block(cairo_t *cr, double x, double y, double w, int style) {
  const char *t = M.notes;
  double ty = y + 4;
  if (!*t) {
    text(cr, x + 12, ty, T.mono, 8, PANGO_WEIGHT_NORMAL, T.inactive, 1, "+ note", AL_L, 0);
    if (style != 1) vl(cr, x, y, 22, T.active, 1);
    hit(x, y, w, 24, HK_NOTES, 0);
    return 24;
  }
  char **lines = g_strsplit(t, "\n", -1);
  for (char **l = lines; *l; l++) {
    const char *s = *l;
    gboolean head = s[0] == '#', done = g_str_has_prefix(s, "- [x]"), box = g_str_has_prefix(s, "- [ ]") || done;
    double fs = 9.5;
    if (head) {
      text(cr, x + 12, ty, T.sans, fs, PANGO_WEIGHT_SEMIBOLD, T.emph, 1, s, AL_L, w - 18);
    } else if (box) {
      int bw = text(cr, x + 12, ty, T.mono, fs - 1, PANGO_WEIGHT_NORMAL, T.secondary, 1, done ? "- [x]" : "- [ ]", AL_L, 0);
      int tw = text(cr, x + 12 + bw + 5, ty, T.sans, fs, PANGO_WEIGHT_NORMAL, done ? T.secondary : T.text, 1, s + 6, AL_L, w - 24 - bw);
      if (done) hl(cr, x + 12 + bw + 5, ty + 8, tw, T.secondary, 1);
    } else text(cr, x + 12, ty, T.sans, fs, PANGO_WEIGHT_NORMAL, T.text, 1, s, AL_L, w - 18);
    ty += 20.5;
  }
  g_strfreev(lines);
  int h = ty - y + 6;
  if (style != 1) vl(cr, x, y, h, T.active, 1);
  hit(x, y, w, h, HK_NOTES, 0);
  return h;
}

/* ------------------------------------------------------------------ charts + controls */
void sparkline(cairo_t *cr, double x, double y, double w, double h, const double *v, int n, double max, RGB c, double a, int style) {
  if (n < 2) return;
  int start = HIST - n;
  cairo_new_path(cr);
  cairo_move_to(cr, x, y);
  cairo_new_path(cr);
  for (int i = 0; i < n; i++) {
    double px = x + w * i / (n - 1), py = y + h - h * CLAMP(v[start + i] / max, 0, 1);
    if (style == 2) {   /* stepped columns (industrial) */
      double bw = w / n;
      cairo_rectangle(cr, floor(x + bw * i), floor(py), MAX(1, floor(bw) - 1), y + h - floor(py));
      continue;
    }
    if (!i) cairo_move_to(cr, px, py); else cairo_line_to(cr, px, py);
  }
  if (style == 2) { col(cr, c, a); cairo_fill(cr); return; }
  if (style == 1) {   /* line + faint area */
    cairo_path_t *p = cairo_copy_path(cr);
    cairo_line_to(cr, x + w, y + h); cairo_line_to(cr, x, y + h); cairo_close_path(cr);
    col(cr, c, a * 0.10); cairo_fill(cr);
    cairo_append_path(cr, p); cairo_path_destroy(p);
  }
  col(cr, c, a); cairo_set_line_width(cr, 1); cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND); cairo_stroke(cr);
}
void seg_bar(cairo_t *cr, double x, double y, double w, double h, double frac, int segs, RGB on, RGB off) {
  double sw = (w + 1) / segs;
  int lit = (int)lround(CLAMP(frac, 0, 1) * segs);
  for (int i = 0; i < segs; i++) fill(cr, floor(x + i * sw), y, MAX(1, floor(sw) - 1), h, i < lit ? on : off, 1);
}
void slider(cairo_t *cr, double x, double y, double w, double f, int style, gboolean focus) {
  f = CLAMP(f, 0, 1);
  if (style == 0) {         /* hairline + small square knob */
    hl(cr, x, y, w, T.border, 1); hl(cr, x, y, w * f, T.text, 1);
    fill(cr, floor(x + w * f) - 3, y - 3, 7, 7, focus ? T.emph : T.text, 1);
  } else if (style == 1) {  /* 4 px track */
    fill(cr, x, y - 2, w, 4, T.active, 1); fill(cr, x, y - 2, w * f, 4, focus ? T.emph : T.icon, 1);
    fill(cr, floor(x + w * f) - 1, y - 6, 3, 12, focus ? T.emph : T.text, 1);
  } else seg_bar(cr, x, y - 3, w, 6, f, 24, focus ? T.emph : T.icon, T.active);
}
void toggle(cairo_t *cr, double x, double y, gboolean on, int style) {
  if (style == 0) { box(cr, x, y, 22, 12, on ? T.text : T.border, 1); fill(cr, on ? x + 12 : x + 2, y + 2, 8, 8, on ? T.text : T.inactive, 1); }
  else { fill(cr, x, y, 24, 12, on ? T.icon : T.active, 1); fill(cr, on ? x + 13 : x + 1, y + 1, 10, 10, on ? T.bg : T.inactive, 1); }
}
void popover_bg(cairo_t *cr, double x, double y, double w, double h, int style) {
  fill(cr, x, y, w, h, T.bg, 1);
  box(cr, x, y, w, h, style == 0 ? gray(0x2a) : T.border, 1);
  if (style == 2) corners(cr, x - 2, y - 2, w + 4, h + 4, 6, T.support, 1);
}
void toast_draw(cairo_t *cr) {
  if (!U.toast[0] || (U.toast_until && g_get_monotonic_time() > U.toast_until)) return;
  int w = text_w(cr, T.mono, 8.5, PANGO_WEIGHT_NORMAL, U.toast) + 28;
  double x = (U.W - w) / 2.0, y = U.H - 34;
  popover_bg(cr, x, y, w, 24, 1);
  text(cr, U.W / 2.0, y + 5, T.mono, 8.5, PANGO_WEIGHT_NORMAL, T.support, 1, U.toast, AL_C, 0);
}
