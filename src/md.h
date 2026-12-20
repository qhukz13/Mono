/* monodesk — lightweight monochrome desktop widgets for Xfce (GTK3 + Cairo). MONO 2.0: Industrial Terminal. */
#pragma once
#include <gtk/gtk.h>

typedef struct { double r, g, b; } MdRGB;

typedef struct {
  /* design tokens */
  MdRGB bg, surface, surface2, active, border, inactive, secondary, support, icon, text, emph;
  MdRGB dim, sec;                 /* board label colours: inactive/secondary × ui.secondary_brightness */
  char font_sans[64], font_mono[64];
  double fs_small, fs_body, fs_title, fs_value;
  double scale;                   /* ui.scale */
  int sec_pct;                    /* ui.secondary_brightness (%) */
  /* layout */
  int margin_x, margin_top, margin_bottom, panel_height;
  double protect_x0, protect_x1, protect_y0, protect_y1; /* fractions of wallpaper */
  int protect_pad;
  char wallpaper[512];
  /* components */
  gboolean quota_on, notes_on, music_on, repos_on, commits_on, system_on;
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
  /* repositories + git activity */
  char repos_pinned[2048];        /* "Name=path; Name=path" — display order */
  int repos_rows, repos_refresh_s;
  char editor[128], file_manager[128];
  char projects_dir[512], git_identities[512];
  int git_refresh_min;
  gboolean github_on, commits_github;   /* GitHub data allowed · module 03 shows GitHub instead of local history */
  int github_refresh_min;
  /* system */
  int system_refresh_s;
  /* agents */
  gboolean notify_on, notify_done, notify_error, notify_approval, notify_quota, panel_indicator;
  int panel_indicator_right;
  /* focus mode */
  gboolean focus_hide_music, focus_dnd;
} MdConfig;

extern MdConfig cfg;
extern GtkApplication *md_app;
extern gboolean md_focus_mode;   /* widgets hidden */
extern gboolean md_obscured;     /* desktop fully covered / locked */

/* main.c helpers */
void md_config_load(void);
const char *md_config_path(void);
gboolean md_config_set(const char *section, const char *key, const char *value, gboolean quote);
gboolean md_config_reset(void);
GtkWidget *md_desktop_window(const char *name, gboolean focusable);
void md_set_rgb(cairo_t *cr, MdRGB c, double a);
PangoLayout *md_layout(cairo_t *cr, const char *family, double size, int weight, const char *text);
void md_text_size(PangoLayout *l, int *w, int *h);
GdkRectangle md_screen(void);
GdkRectangle md_protected(void);
cairo_surface_t *md_logo_mask(const char *name, int px);
void md_log(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
void md_spawn_in_terminal(const char *cmd);
void md_spawn_in_dir(const char *dir, const char *cmd);      /* kitty --directory DIR [cmd] */
void md_spawn_argv(const char *dir, const char *const *argv);
void md_spawn_line(const char *line);
char *md_hex(MdRGB c);
char *md_expand(const char *p);
void md_toggle_focus(void);
void md_apply_activity(void);

/* components */
void quota_init(void);  void quota_set_active(gboolean on);
void quota_refresh_now(void); void quota_wake(void);
void notes_init(void);  void notes_layout(void);  void notes_set_active(gboolean on);  GtkWidget *notes_window(void);
void notes_toggle_popup(void); void notes_restyle(void);
void clip_init(void); void clip_toggle(void); void clip_restyle(void);
void music_init(void);  void music_layout(void);  void music_set_active(gboolean on);  GtkWidget *music_window(void);
void music_debug_hover(gboolean on);

/* quota model (quota.c) */
#define MD_MAXW 8
typedef struct { char label[40]; char group[40]; double remaining; gint64 resets_at; int minutes; } MdQWin;
enum { QST_NEVER, QST_OK, QST_ERROR };
typedef struct {
  const char *id, *name, *logo;
  MdQWin win[MD_MAXW]; int nwin;
  gint64 updated; int status; char err[200]; char account[64];
  int fails; gint64 next_try; gboolean busy;
} MdProvider;
const MdProvider *quota_provider(int i);
const MdQWin *quota_primary(int i);
gboolean quota_stale(int i);
const char *quota_state(int i);
const char *quota_short_label(const MdQWin *w);
extern void (*quota_changed_cb)(void);

/* music (music.c) — for the Command Center */
typedef struct { gboolean present, playing; char title[128], artist[128]; double pos, len; gboolean pos_ok; } MdMedia;
void music_media(MdMedia *m);
void music_cmd(const char *method);

/* board (board.c): modules 01 02 03 05 + popovers + menus */
void board_init(void);
void board_layout(void);
void board_set_active(gboolean on);
void board_data_changed(int what);   /* DATA_* bits */
void board_snapshot(cairo_t *cr);
void board_qa(const char *what);
void board_close_overlays(void);
gboolean board_overlay_open(void);

/* command center (cc.c) */
void cc_init(void);
void cc_toggle(void);
gboolean cc_is_open(void);
void cc_close(void);
void cc_snapshot(cairo_t *cr);
void cc_qa(const char *what);
