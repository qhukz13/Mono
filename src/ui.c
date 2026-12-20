/* monodesk — MONO 2.0 drawing primitives and interactive surfaces.
 * A Surf is one transparent window drawn immediate-mode: the draw callback registers hit regions while it paints,
 * pointer events are resolved against them, and only the affected surface is redrawn. Ported from the Concept C
 * preview (preview/draw.c) with the production design tokens. */
#include "ui.h"
#include <gdk/gdkx.h>
#include <math.h>
#include <string.h>

Surf *ui_cur;

/* ------------------------------------------------------------------ hits */
void hit(double x, double y, double w, double h, int kind, int idx) {
  if (ui_cur && ui_cur->nh < (int)G_N_ELEMENTS(ui_cur->hits)) ui_cur->hits[ui_cur->nh++] = (Hit){x, y, w, h, kind, idx};
}
static const Hit *hit_at(Surf *s, double x, double y) {
  for (int i = s->nh - 1; i >= 0; i--) {
    const Hit *h = &s->hits[i];
    if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) return h;
  }
  return NULL;
}
const Hit *hit_find(Surf *s, int kind, int idx) {
  for (int i = 0; s && i < s->nh; i++) if (s->hits[i].kind == kind && s->hits[i].idx == idx) return &s->hits[i];
  return NULL;
}
gboolean hot(int kind, int idx) { return ui_cur && ui_cur->hk == kind && ui_cur->hi == idx; }

/* ------------------------------------------------------------------ surfaces */
void clear(cairo_t *cr) {
  cairo_save(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(cr, 0, 0, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
}
static gboolean painting_snapshot;
static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)w;
  gboolean cr_is_window = !painting_snapshot;
  Surf *s = u;
  clear(cr);
  cairo_save(cr);
  cairo_scale(cr, s->scale, s->scale);
  Surf *prev = ui_cur;
  if (cr_is_window) s->wait_draw = 0;
  ui_cur = s; s->nh = 0;
  s->draw(s, cr);
  ui_cur = prev;
  cairo_restore(cr);
  return TRUE;
}
static void set_hover(Surf *s, int k, int i) {
  if (s->hk == k && s->hi == i) return;
  s->hk = k; s->hi = i;
  gtk_widget_queue_draw(s->win);
  if (s->hover) s->hover(s);
}
static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u) {
  (void)w;
  Surf *s = u;
  const Hit *h = hit_at(s, e->x / s->scale, e->y / s->scale);
  set_hover(s, h ? h->kind : 0, h ? h->idx : -1);
  return FALSE;
}
static gboolean on_leave(GtkWidget *w, GdkEventCrossing *e, gpointer u) {
  (void)w;
  Surf *s = u;
  if (e->detail == GDK_NOTIFY_INFERIOR || s->grabbed) return FALSE;
  set_hover(s, 0, -1);
  return FALSE;
}
static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u) {
  (void)w;
  Surf *s = u;
  if (e->type != GDK_BUTTON_PRESS) return TRUE;
  if (s->grabbed && (e->x < 0 || e->y < 0 || e->x >= s->w * s->scale || e->y >= s->h * s->scale || e->window != gtk_widget_get_window(s->win))) {
    if (s->act) s->act(s, -1, -1, e->button, e->time);     /* click outside a grabbed popup */
    return TRUE;
  }
  const Hit *h = hit_at(s, e->x / s->scale, e->y / s->scale);
  if (s->act) s->act(s, h ? h->kind : 0, h ? h->idx : -1, e->button, e->time);
  return TRUE;
}
static gboolean on_scroll(GtkWidget *w, GdkEventScroll *e, gpointer u) {
  (void)w;
  Surf *s = u;
  const Hit *h = hit_at(s, e->x / s->scale, e->y / s->scale);
  int b = 0;
  if (e->direction == GDK_SCROLL_UP) b = 4; else if (e->direction == GDK_SCROLL_DOWN) b = 5;
  else if (e->direction == GDK_SCROLL_SMOOTH) b = e->delta_y < 0 ? 4 : e->delta_y > 0 ? 5 : 0;
  if (b && h && s->act) s->act(s, h->kind, h->idx, b, e->time);
  return TRUE;
}
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u) { (void)w; Surf *s = u; return s->key ? s->key(s, e) : FALSE; }
static gboolean on_broken(GtkWidget *w, GdkEvent *e, gpointer u) {
  (void)w; (void)e;
  Surf *s = u;
  if (s->grabbed) { s->grabbed = FALSE; if (s->act) s->act(s, -1, -1, 1, GDK_CURRENT_TIME); }
  return FALSE;
}

static Surf *surf_new(GtkWidget *win, const char *name, SurfDraw d, SurfAct a) {
  Surf *s = g_new0(Surf, 1);
  s->win = win; s->name = name; s->draw = d; s->act = a; s->hi = -1; s->scale = cfg.scale;
  gtk_widget_add_events(win, GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_BUTTON_PRESS_MASK |
                              GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_KEY_PRESS_MASK);
  g_signal_connect(win, "draw", G_CALLBACK(on_draw), s);
  g_signal_connect(win, "motion-notify-event", G_CALLBACK(on_motion), s);
  g_signal_connect(win, "leave-notify-event", G_CALLBACK(on_leave), s);
  g_signal_connect(win, "button-press-event", G_CALLBACK(on_press), s);
  g_signal_connect(win, "scroll-event", G_CALLBACK(on_scroll), s);
  g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), s);
  g_signal_connect(win, "grab-broken-event", G_CALLBACK(on_broken), s);
  return s;
}
Surf *surf_desktop(const char *name, SurfDraw d, SurfAct a) { return surf_new(md_desktop_window(name, FALSE), name, d, a); }
Surf *surf_popup(const char *name, SurfDraw d, SurfAct a) {
  GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP);
  gtk_widget_set_name(w, name);
  gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_TOOLTIP);
  GdkVisual *v = gdk_screen_get_rgba_visual(gtk_widget_get_screen(w));
  if (v) gtk_widget_set_visual(w, v);
  gtk_widget_set_app_paintable(w, TRUE);
  Surf *s = surf_new(w, name, d, a);
  s->popup = TRUE;
  return s;
}
void surf_place(Surf *s, int x, int y, int w, int h) {
  gboolean resized = s->w != w || s->h != h || s->scale != cfg.scale;
  s->scale = cfg.scale;
  int pw = (int)ceil(w * s->scale), ph = (int)ceil(h * s->scale);
  /* GTK stops painting a mapped toplevel after each resize request until the WM acknowledges it. xfwm4 can answer two
   * requests with one ConfigureNotify, which leaves the window frozen on its last frame for good. So desktop modules are
   * created at their maximum size and only their drawn area follows the data (surf_active_height). A real size change
   * (scale / row count edited in the config) gets a fresh X window. */
  gboolean remap = !s->popup && s->shown && resized;
  if (remap) { gtk_widget_hide(s->win); gtk_widget_unrealize(s->win); }
  if (resized) {
    s->w = w; s->h = h;
    gtk_widget_set_size_request(s->win, pw, ph);
    gtk_window_resize(GTK_WINDOW(s->win), pw, ph);
  }
  if (s->x != x || s->y != y || !gtk_widget_get_realized(s->win)) { s->x = x; s->y = y; gtk_window_move(GTK_WINDOW(s->win), x, y); }
  if (remap) { s->wait_draw = 0; gtk_widget_show(s->win); }
  gtk_widget_queue_draw(s->win);
}
void surf_active_height(Surf *s, int h) {
  cairo_region_t *r = cairo_region_create_rectangle(&(cairo_rectangle_int_t){0, 0, (int)ceil(s->w * s->scale), (int)ceil(h * s->scale)});
  gtk_widget_input_shape_combine_region(s->win, r);
  cairo_region_destroy(r);
}
void surf_show(Surf *s, gboolean on) {
  if (on == s->shown) return;
  s->shown = on; s->wait_draw = 0;
  if (on) gtk_widget_show(s->win);
  else { if (s->grabbed) surf_ungrab(s); gtk_widget_hide(s->win); s->hk = 0; s->hi = -1; }
}
void surf_redraw(Surf *s) {
  if (!s || !s->shown) return;
  gint64 now = g_get_monotonic_time();
  if (!s->wait_draw) s->wait_draw = now;
  else if (now - s->wait_draw > 3 * G_USEC_PER_SEC && !s->popup) {   /* safety net: never stay on a stale frame */
    md_log("%s: repaint stalled, window remapped", s->name);
    s->wait_draw = now;
    gtk_widget_hide(s->win); gtk_widget_show(s->win);
  }
  gtk_widget_queue_draw(s->win);
}

static gboolean grab_retry(gpointer u) {
  Surf *s = u;
  static int tries;
  if (!s->shown || s->grabbed) { tries = 0; return G_SOURCE_REMOVE; }
  if (surf_grab(s) || ++tries > 20) { tries = 0; return G_SOURCE_REMOVE; }
  return G_SOURCE_CONTINUE;
}
/* pointer + keyboard grab, as GTK menus do; a key shortcut may still hold the keyboard for a moment */
gboolean surf_grab(Surf *s) {
  GdkWindow *gw = gtk_widget_get_window(s->win);
  if (!gw) return FALSE;
  GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
  GdkGrabStatus r = gdk_seat_grab(seat, gw, GDK_SEAT_CAPABILITY_ALL, TRUE, NULL, NULL, NULL, NULL);
  if (r == GDK_GRAB_SUCCESS) { s->grabbed = TRUE; return TRUE; }
  g_timeout_add(50, grab_retry, s);
  return FALSE;
}
void surf_ungrab(Surf *s) {
  if (!s->grabbed) return;
  s->grabbed = FALSE;
  gdk_seat_ungrab(gdk_display_get_default_seat(gdk_display_get_default()));
}
void surf_paint_to(Surf *s, cairo_t *cr) {
  if (!s || !s->shown) return;
  cairo_save(cr);
  cairo_translate(cr, s->x, s->y);
  cairo_rectangle(cr, 0, 0, s->w * s->scale, s->h * s->scale); cairo_clip(cr);
  cairo_push_group(cr);
  painting_snapshot = TRUE; on_draw(s->win, cr, s); painting_snapshot = FALSE;
  cairo_pop_group_to_source(cr);
  cairo_paint(cr);
  cairo_restore(cr);
}

/* ------------------------------------------------------------------ colour + text */
void col(cairo_t *cr, MdRGB c, double a) { cairo_set_source_rgba(cr, c.r, c.g, c.b, a); }
MdRGB gray(int v) { return (MdRGB){v / 255.0, v / 255.0, v / 255.0}; }
void up(char *d, const char *s, size_t n) { g_strlcpy(d, s, n); for (char *c = d; *c; c++) *c = g_ascii_toupper(*c); }

static int show(cairo_t *cr, PangoLayout *l, double x, double y, MdRGB c, double a, int align, int maxw, PangoEllipsizeMode em) {
  if (maxw > 0) { pango_layout_set_width(l, maxw * PANGO_SCALE); pango_layout_set_ellipsize(l, em); pango_layout_set_single_paragraph_mode(l, TRUE); }
  PangoRectangle ink, lg; pango_layout_get_pixel_extents(l, &ink, &lg);
  int w = lg.width;
  double ox = align == AL_C ? -w / 2.0 : align == AL_R ? -w : 0;
  col(cr, c, a);
  cairo_move_to(cr, round(x + ox), round(y));
  pango_cairo_show_layout(cr, l);
  return w;
}
int text(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a, const char *s, int align, int maxw) {
  PangoLayout *l = md_layout(cr, fam, size, weight, s ? s : "");
  int w = show(cr, l, x, y, c, a, align, maxw, PANGO_ELLIPSIZE_END);
  g_object_unref(l);
  return w;
}
int text_mid(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a, const char *s, int align, int maxw) {
  PangoLayout *l = md_layout(cr, fam, size, weight, s ? s : "");
  int w = show(cr, l, x, y, c, a, align, maxw, PANGO_ELLIPSIZE_MIDDLE);
  g_object_unref(l);
  return w;
}
int text_w(cairo_t *cr, const char *fam, double size, int weight, const char *s) {
  PangoLayout *l = md_layout(cr, fam, size, weight, s); int w, h; pango_layout_get_pixel_size(l, &w, &h); g_object_unref(l); return w;
}
int text_sp(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a, const char *s, int align, double sp) {
  PangoLayout *l = md_layout(cr, fam, size, weight, s);
  PangoAttrList *al = pango_attr_list_new();
  pango_attr_list_insert(al, pango_attr_letter_spacing_new((int)(sp * PANGO_SCALE)));
  pango_layout_set_attributes(l, al);
  pango_attr_list_unref(al);
  int w = show(cr, l, x, y, c, a, align, 0, PANGO_ELLIPSIZE_NONE);
  g_object_unref(l);
  return w;
}

/* ------------------------------------------------------------------ geometry */
void fill(cairo_t *cr, double x, double y, double w, double h, MdRGB c, double a) { col(cr, c, a); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
void box(cairo_t *cr, double x, double y, double w, double h, MdRGB c, double a) {
  col(cr, c, a); cairo_set_line_width(cr, 1); cairo_rectangle(cr, floor(x) + .5, floor(y) + .5, floor(w) - 1, floor(h) - 1); cairo_stroke(cr);
}
void hl(cairo_t *cr, double x, double y, double w, MdRGB c, double a) { fill(cr, floor(x), floor(y), floor(w), 1, c, a); }
void vl(cairo_t *cr, double x, double y, double h, MdRGB c, double a) { fill(cr, floor(x), floor(y), 1, floor(h), c, a); }
void corners(cairo_t *cr, double x, double y, double w, double h, double n, MdRGB c, double a) {
  x = floor(x); y = floor(y); w = floor(w); h = floor(h);
  col(cr, c, a);
  cairo_rectangle(cr, x, y, n, 1); cairo_rectangle(cr, x, y, 1, n);
  cairo_rectangle(cr, x + w - n, y, n, 1); cairo_rectangle(cr, x + w - 1, y, 1, n);
  cairo_rectangle(cr, x, y + h - 1, n, 1); cairo_rectangle(cr, x, y + h - n, 1, n);
  cairo_rectangle(cr, x + w - n, y + h - 1, n, 1); cairo_rectangle(cr, x + w - 1, y + h - n, 1, n);
  cairo_fill(cr);
}
/* dotted rule: 1 px on, 2 px off — the wallpaper's dither, not a solid line */
void dotted(cairo_t *cr, double x, double y, double w, MdRGB c) {
  col(cr, c, 1);
  for (double i = 0; i < w; i += 3) cairo_rectangle(cr, floor(x + i), floor(y), 1, 1);
  cairo_fill(cr);
}

void logo(cairo_t *cr, const char *name, double x, double y, int px, MdRGB c, double a) {
  static GHashTable *cache;
  if (!cache) cache = g_hash_table_new(g_str_hash, g_str_equal);
  char key[64]; g_snprintf(key, sizeof key, "%s@%d", name, px);
  cairo_surface_t *s = g_hash_table_lookup(cache, key);
  if (!s) {
    s = md_logo_mask(name, px);
    if (!s) return;
    g_hash_table_insert(cache, g_strdup(key), s);
  }
  col(cr, c, a);
  cairo_mask_surface(cr, s, round(x), round(y));
}

/* 1.25 px line icons on a 16 px grid */
void icon(cairo_t *cr, const char *n, double cx, double cy, double s, MdRGB c, double a) {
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
  } else if (!strcmp(n, "layers")) {
    cairo_move_to(cr, 0, -6); cairo_line_to(cr, 7, -2.5); cairo_line_to(cr, 0, 1); cairo_line_to(cr, -7, -2.5); cairo_close_path(cr); cairo_stroke(cr);
    cairo_move_to(cr, -7, 1.5); cairo_line_to(cr, 0, 5); cairo_line_to(cr, 7, 1.5); cairo_stroke(cr);
  } else if (!strcmp(n, "gear")) {
    cairo_arc(cr, 0, 0, 2.6, 0, 2 * G_PI); cairo_stroke(cr);
    for (int i = 0; i < 6; i++) { double t = i * G_PI / 3; cairo_move_to(cr, cos(t) * 4.6, sin(t) * 4.6); cairo_line_to(cr, cos(t) * 7, sin(t) * 7); }
    cairo_stroke(cr); cairo_arc(cr, 0, 0, 5.2, 0, 2 * G_PI); cairo_stroke(cr);
  } else if (!strcmp(n, "power")) {
    cairo_arc(cr, 0, 0.8, 6, -G_PI * 0.32, G_PI * 1.32); cairo_stroke(cr); cairo_move_to(cr, 0, -7); cairo_line_to(cr, 0, -1); cairo_stroke(cr);
  } else if (!strcmp(n, "back")) {
    cairo_move_to(cr, 2, -4.5); cairo_line_to(cr, -2.5, 0); cairo_line_to(cr, 2, 4.5); cairo_stroke(cr);
  } else if (!strcmp(n, "chev")) {
    cairo_move_to(cr, -2, -4.5); cairo_line_to(cr, 2.5, 0); cairo_line_to(cr, -2, 4.5); cairo_stroke(cr);
  } else if (!strcmp(n, "prev") || !strcmp(n, "next")) {
    double d = !strcmp(n, "prev") ? -1 : 1;
    cairo_move_to(cr, -3.5 * d, -4.5); cairo_line_to(cr, 2.5 * d, 0); cairo_line_to(cr, -3.5 * d, 4.5); cairo_close_path(cr); cairo_fill(cr);
    cairo_rectangle(cr, d < 0 ? -4.5 : 3, -4.5, 1.4, 9); cairo_fill(cr);
  } else if (!strcmp(n, "play")) {
    cairo_move_to(cr, -3.5, -5.5); cairo_line_to(cr, 5, 0); cairo_line_to(cr, -3.5, 5.5); cairo_close_path(cr); cairo_fill(cr);
  } else if (!strcmp(n, "pause")) {
    cairo_rectangle(cr, -4, -5, 2.6, 10); cairo_rectangle(cr, 1.4, -5, 2.6, 10); cairo_fill(cr);
  } else if (!strcmp(n, "branch")) {
    cairo_arc(cr, -3, -5, 1.8, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, -3, 5, 1.8, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, 4, -3, 1.8, 0, 2 * G_PI); cairo_stroke(cr);
    cairo_move_to(cr, -3, -3.2); cairo_line_to(cr, -3, 3.2); cairo_move_to(cr, 4, -1.2); cairo_curve_to(cr, 4, 2, -3, 1, -3, 3.2); cairo_stroke(cr);
  } else if (!strcmp(n, "lock")) {
    cairo_rectangle(cr, -5, -1, 10, 8); cairo_stroke(cr); cairo_arc(cr, 0, -2, 3.4, G_PI, 0); cairo_stroke(cr);
  } else if (!strcmp(n, "moon")) {
    cairo_arc(cr, 0, 0, 6.5, G_PI * 0.15, G_PI * 1.85); cairo_arc_negative(cr, 3.2, -1.6, 4.8, G_PI * 1.55, G_PI * 0.45); cairo_close_path(cr); cairo_stroke(cr);
  } else if (!strcmp(n, "restart")) {
    cairo_arc(cr, 0, 0, 6, -G_PI * 0.2, G_PI * 1.5); cairo_stroke(cr);
    cairo_move_to(cr, 0, -9); cairo_line_to(cr, 2.5, -6); cairo_line_to(cr, -0.5, -3.5); cairo_stroke(cr);
  } else if (!strcmp(n, "logout")) {
    cairo_move_to(cr, 1, -7); cairo_line_to(cr, -6, -7); cairo_line_to(cr, -6, 7); cairo_line_to(cr, 1, 7); cairo_stroke(cr);
    cairo_move_to(cr, -2, 0); cairo_line_to(cr, 7, 0); cairo_move_to(cr, 4, -3); cairo_line_to(cr, 7, 0); cairo_line_to(cr, 4, 3); cairo_stroke(cr);
  } else if (!strcmp(n, "plus")) {
    cairo_move_to(cr, -5, 0); cairo_line_to(cr, 5, 0); cairo_move_to(cr, 0, -5); cairo_line_to(cr, 0, 5); cairo_stroke(cr);
  }
  cairo_restore(cr);
}

/* agent state glyphs: brightness + shape, never colour */
void state_glyph(cairo_t *cr, double cx, double cy, double r, AState s, double a) {
  cairo_new_path(cr);
  cairo_set_line_width(cr, 1);
  switch (s) {
    case S_IDLE: col(cr, cfg.dim, a); cairo_arc(cr, cx, cy, r, 0, 2 * G_PI); cairo_fill(cr); break;
    case S_WAITING: col(cr, cfg.emph, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr); break;
    case S_UNKNOWN: case S_RUNNING:
      if (s == S_UNKNOWN) { col(cr, cfg.sec, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr); cairo_arc(cr, cx, cy, r * 0.35, 0, 2 * G_PI); cairo_fill(cr); }
      else { col(cr, cfg.emph, a); cairo_arc(cr, cx, cy, r, 0, 2 * G_PI); cairo_fill(cr); }
      break;
    case S_ERROR: col(cr, cfg.emph, a); cairo_rectangle(cr, cx - .8, cy - r, 1.6, r * 1.3); cairo_rectangle(cr, cx - .8, cy + r * 0.55, 1.6, 1.6); cairo_fill(cr); break;
    case S_DONE: col(cr, cfg.support, a); cairo_set_line_width(cr, 1.3);
      cairo_move_to(cr, cx - r, cy); cairo_line_to(cr, cx - r * 0.3, cy + r * 0.7); cairo_line_to(cr, cx + r, cy - r * 0.7); cairo_stroke(cr); break;
    case S_OFFLINE: col(cr, cfg.border, a); cairo_arc(cr, cx, cy, r - .5, 0, 2 * G_PI); cairo_stroke(cr); break;
    default: col(cr, cfg.emph, a); cairo_arc(cr, cx, cy, r, 0, 2 * G_PI); cairo_fill(cr); break;   /* working */
  }
}

/* stepped columns (industrial) — the last n of HIST samples */
void sparkline_steps(cairo_t *cr, double x, double y, double w, double h, const double *v, int n, double max, MdRGB c) {
  if (n < 1) return;
  int start = HIST - n;
  double bw = w / HIST;
  cairo_new_path(cr);
  for (int i = 0; i < n; i++) {
    double py = y + h - h * CLAMP(v[start + i] / max, 0, 1);
    double px = x + w - (n - i) * bw;
    cairo_rectangle(cr, floor(px), floor(py), MAX(1, floor(bw) - 1), y + h - floor(py));
  }
  col(cr, c, 1); cairo_fill(cr);
}
void seg_bar(cairo_t *cr, double x, double y, double w, double h, double frac, int segs, MdRGB on, MdRGB off) {
  double sw = (w + 1) / segs;
  int lit = (int)lround(CLAMP(frac, 0, 1) * segs);
  col(cr, off, 1);
  for (int i = lit; i < segs; i++) cairo_rectangle(cr, floor(x + i * sw), y, MAX(1, floor(sw) - 1), h);
  cairo_fill(cr);
  col(cr, on, 1);
  for (int i = 0; i < lit; i++) cairo_rectangle(cr, floor(x + i * sw), y, MAX(1, floor(sw) - 1), h);
  cairo_fill(cr);
}
/* popover chrome: opaque surface, hairline border, corner markers 2 px outside it (window is 3 px larger) */
void popover_bg(cairo_t *cr, double w, double h) {
  fill(cr, 3, 3, w - 6, h - 6, cfg.bg, 1);
  box(cr, 3, 3, w - 6, h - 6, cfg.border, 1);
  corners(cr, 1, 1, w - 2, h - 2, 6, cfg.support, 1);
}
/* ordered 4×4 Bayer dither: density instead of grey levels — echoes the wallpaper */
void dither_cell(cairo_t *cr, double x, double y, int n, int level) {
  static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  int thr = level == 1 ? 4 : level == 2 ? 8 : level == 3 ? 12 : 16;
  for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) if (bayer[j & 3][i & 3] < thr) cairo_rectangle(cr, x + i, y + j, 1, 1);
}

/* module: corner markers + numbered header + dotted rule; returns content top */
double module_frame(cairo_t *cr, double x, double y, double w, double h, const char *num, const char *name, const char *status, int hk) {
  gboolean hv = hk && hot(hk, 0);
  corners(cr, x - 8, y - 8, w + 16, h + 16, 5, hv ? cfg.sec : cfg.inactive, 1);
  text(cr, x, y, MONO, 7.5, W_N, cfg.dim, 1, num, AL_L, 0);
  text_sp(cr, x + 20, y, MONO, 7.5, W_M, hv ? cfg.emph : cfg.support, 1, name, AL_L, 1.0);
  if (status) text(cr, x + w, y, MONO, 7.5, W_N, cfg.sec, 1, status, AL_R, 0);
  dotted(cr, x, y + 16, w, cfg.border);
  if (hk) hit(x - 8, y - 8, w + 16, 22, hk, 0);
  return y + 25;
}
