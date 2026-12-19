/* monodesk — lightweight monochrome desktop widgets for Xfce (GTK3 + Cairo). */
#pragma once
#include <gtk/gtk.h>

typedef struct { double r, g, b; } MdRGB;

typedef struct {
  /* design tokens */
  MdRGB bg, surface, surface2, active, border, inactive, secondary, support, icon, text, emph;
  char font_sans[64], font_mono[64];
  double fs_small, fs_body, fs_title, fs_value;
  /* layout */
  int margin_x, margin_top, margin_bottom, panel_height;
  double protect_x0, protect_x1, protect_y0, protect_y1; /* fractions of wallpaper */
  int protect_pad;
  char wallpaper[512];
  /* components */
  gboolean quota_on, notes_on, music_on;
  int quota_w, notes_w, notes_h, music_w_pct;
  /* quota */
  int quota_refresh_s;
  char quota_window[16];          /* tightest | 5h | weekly */
  char agy_group[64];
  char terminal[128];
  char cmd_claude[128], cmd_codex[128], cmd_agy[128];
  char claude_capture[512];
  int quota_stale_s;
  /* music */
  int bars, spec_h, fps, hide_after_s;
  char preferred_player[64];
  double gain;
  /* notes */
  char notes_path[512];
  /* clipboard */
  gboolean clip_on, clip_skip_secrets;
  int clip_max;
} MdConfig;

extern MdConfig cfg;
extern GtkApplication *md_app;
extern gboolean md_focus_mode;   /* widgets hidden */
extern gboolean md_obscured;     /* desktop fully covered / locked */

/* main.c helpers */
void md_config_load(void);
GtkWidget *md_desktop_window(const char *name, gboolean focusable);
void md_set_rgb(cairo_t *cr, MdRGB c, double a);
PangoLayout *md_layout(cairo_t *cr, const char *family, double size, int weight, const char *text);
void md_text_size(PangoLayout *l, int *w, int *h);
GdkRectangle md_screen(void);
GdkRectangle md_protected(void);
cairo_surface_t *md_logo_mask(const char *name, int px);
void md_log(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
void md_spawn_in_terminal(const char *cmd);
char *md_hex(MdRGB c);

/* components */
void quota_init(void);  void quota_layout(void);  void quota_set_active(gboolean on);  GtkWidget *quota_window(void);
void quota_refresh_now(void); void quota_wake(void); void quota_debug_pop(int i); void music_debug_hover(gboolean on);
void notes_init(void);  void notes_layout(void);  void notes_set_active(gboolean on);  GtkWidget *notes_window(void);
void notes_toggle_popup(void); void notes_restyle(void);
void clip_init(void); void clip_toggle(void); void clip_restyle(void);
void music_init(void);  void music_layout(void);  void music_set_active(gboolean on);  GtkWidget *music_window(void);
