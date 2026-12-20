/* monodesk — MONO 2.0 drawing primitives and interactive surfaces (ui.c). Ported from the Concept C preview. */
#pragma once
#include "md.h"
#include "data.h"

enum { AL_L, AL_C, AL_R };
#define MONO cfg.font_mono
#define SANS cfg.font_sans
#define W_N PANGO_WEIGHT_NORMAL
#define W_M PANGO_WEIGHT_MEDIUM
#define W_SB PANGO_WEIGHT_SEMIBOLD

typedef struct { double x, y, w, h; int kind, idx; } Hit;
typedef struct Surf Surf;
typedef void (*SurfDraw)(Surf *s, cairo_t *cr);
typedef void (*SurfAct)(Surf *s, int kind, int idx, int button, guint32 time);
typedef void (*SurfHover)(Surf *s);
typedef gboolean (*SurfKey)(Surf *s, GdkEventKey *e);
struct Surf {
  GtkWidget *win;
  const char *name;
  int x, y, w, h;          /* screen position / size in device pixels */
  SurfDraw draw; SurfAct act; SurfHover hover; SurfKey key;
  Hit hits[512]; int nh;
  gint64 wait_draw;      /* oldest repaint request not yet answered by a draw (monotonic us) */
  int hk, hi;              /* hovered hit */
  gboolean popup, grabbed, shown;
  double scale;
  void *data;
};

/* surfaces */
Surf *surf_desktop(const char *name, SurfDraw d, SurfAct a);
Surf *surf_popup(const char *name, SurfDraw d, SurfAct a);
void surf_place(Surf *s, int x, int y, int w, int h);
void surf_active_height(Surf *s, int h_base);   /* clicks below this height pass through to the desktop */
void surf_show(Surf *s, gboolean on);
void surf_redraw(Surf *s);
gboolean surf_grab(Surf *s);
void surf_ungrab(Surf *s);
void surf_paint_to(Surf *s, cairo_t *cr);     /* snapshot: draw at its screen position */
extern Surf *ui_cur;                          /* surface being drawn (hits go here) */

void hit(double x, double y, double w, double h, int kind, int idx);
const Hit *hit_find(Surf *s, int kind, int idx);
gboolean hot(int kind, int idx);

/* colour + text */
void col(cairo_t *cr, MdRGB c, double a);
MdRGB gray(int v);
int text(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a,
         const char *s, int align, int maxw);
int text_mid(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a,
             const char *s, int align, int maxw);    /* ellipsize in the middle (branch names) */
int text_w(cairo_t *cr, const char *fam, double size, int weight, const char *s);
int text_sp(cairo_t *cr, double x, double y, const char *fam, double size, int weight, MdRGB c, double a,
            const char *s, int align, double spacing);
void up(char *d, const char *s, size_t n);

/* geometry */
void fill(cairo_t *cr, double x, double y, double w, double h, MdRGB c, double a);
void box(cairo_t *cr, double x, double y, double w, double h, MdRGB c, double a);
void hl(cairo_t *cr, double x, double y, double w, MdRGB c, double a);
void vl(cairo_t *cr, double x, double y, double h, MdRGB c, double a);
void corners(cairo_t *cr, double x, double y, double w, double h, double len, MdRGB c, double a);
void dotted(cairo_t *cr, double x, double y, double w, MdRGB c);
void logo(cairo_t *cr, const char *name, double x, double y, int px, MdRGB c, double a);
void icon(cairo_t *cr, const char *name, double cx, double cy, double s, MdRGB c, double a);
void state_glyph(cairo_t *cr, double cx, double cy, double r, AState s, double a);
void sparkline_steps(cairo_t *cr, double x, double y, double w, double h, const double *v, int n, double max, MdRGB c);
void seg_bar(cairo_t *cr, double x, double y, double w, double h, double frac, int segs, MdRGB on, MdRGB off);
void popover_bg(cairo_t *cr, double w, double h);
void dither_cell(cairo_t *cr, double x, double y, int n, int level);
double module_frame(cairo_t *cr, double x, double y, double w, double h, const char *num, const char *name, const char *status, int hk);
void clear(cairo_t *cr);
