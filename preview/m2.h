/* MONO 2.0 design preview — shared model, UI state and drawing helpers.
 *
 * This is a design-exploration prototype, NOT part of the production monodesk runtime.
 * It renders the whole desktop (wallpaper + panel + widgets + overlays) into one Cairo surface,
 * either into an isolated fullscreen preview window or straight to a PNG (--shot).
 * Data providers (data.c) are written so they can later move into src/ as monodesk modules. */
#pragma once
#include <gtk/gtk.h>

typedef struct { double r, g, b; } RGB;

/* ------------------------------------------------------------------ design tokens (from monodesk.toml) */
typedef struct {
  RGB bg, surface, surface2, active, border, inactive, secondary, support, icon, text, emph;
  char sans[64], mono[64];
  char wallpaper[512];
  double px0, px1, py0, py1; int ppad;     /* protected artwork region (fractions of the image) */
} Tokens;
extern Tokens T;

/* ------------------------------------------------------------------ model */
#define GIT_WEEKS 53
#define GIT_DAYS (GIT_WEEKS * 7)
#define MAXREPO 32
typedef struct {
  int count[GIT_DAYS];        /* index 0 = oldest day (a Monday); today is at today_idx */
  guint32 repos[GIT_DAYS];    /* bitmask into repo[] */
  char repo[MAXREPO][40]; int nrepo;
  int today_idx;
  int total_year, total_26w, streak, longest, active_days, week_total, max;
  int nrepos_scanned, ncommits_dedup_dropped;
  gint64 scanned_at; double scan_ms; gboolean from_cache, simulated, ready;
} GitActivity;

#define MAXPROJ 9
typedef struct {
  char name[40], path[256], branch[128], last_subject[96];
  int modified, untracked, staged, ahead, behind;
  gint64 last_commit;
  gboolean pinned, ok, has_upstream;
} Project;

typedef enum { AG_CLAUDE, AG_CODEX, AG_AGY } AgentKind;
typedef enum { S_OFFLINE, S_IDLE, S_RUNNING, S_THINKING, S_READING, S_EDITING, S_BUILDING, S_TESTING,
               S_WAITING, S_DONE, S_ERROR, S_UNKNOWN } AState;
#define MAXSESS 8
typedef struct {
  AgentKind kind; AState st;
  char project[40];
  gint64 started;          /* unix seconds */
  int pid;
  gboolean real;           /* TRUE = read from the live system, FALSE = deterministic preview data */
  char source[40];         /* where the state came from (shown in details) */
} Session;

typedef struct { double remaining; char win[8]; gint64 resets; gboolean ok, stale; } Quota;

#define HIST 30            /* 30 samples × 2 s = 60 s of history */
typedef struct {
  double cpu, mem, temp;
  double cpu_h[HIST], mem_h[HIST], temp_h[HIST]; int nh;
  int ncores; double core[16];
  double mem_total, mem_avail, swap_used, swap_total;   /* GiB */
  double freq;                                          /* GHz, average */
  double rx, tx;                                        /* KiB/s */
  struct { char name[24]; double cpu, mem; } top[5]; int ntop;
  gboolean temp_ok;
} Telemetry;

typedef struct {
  int vol; gboolean muted; char sink[64];
  char outputs[4][48]; int noutputs, cur_output;
  gboolean mic_muted;
  int bright; gboolean bright_ok;
  gboolean wifi_on; char wifi[48]; int wifi_signal; char wifi_list[4][32]; int wifi_sig[4]; int nwifi;
  gboolean bt_on; char bt_dev[48];
  int bat; char bat_state[16]; double bat_w; gboolean bat_ok;
  char profile[16];
} SysState;

typedef struct { char title[96], artist[96]; gboolean present, playing; double pos, len; } Music;

typedef struct {
  GitActivity git;
  Project proj[MAXPROJ]; int nproj;
  Session sess[MAXSESS]; int nsess;
  Quota quota[3];
  Telemetry tel;
  SysState sys;
  Music music;
  char notes[1024];
  double bars[96]; int nbars;
} Model;
extern Model M;

/* ------------------------------------------------------------------ UI state */
enum { HK_NONE, HK_GITDAY, HK_PROJECT, HK_AGENT, HK_AGENTS, HK_QUOTA, HK_TELEM, HK_MUSIC, HK_CCBTN,
       HK_CC, HK_MENU, HK_NOTES, HK_GIT };
enum { CCP_MAIN, CCP_AUDIO, CCP_WIDGETS, CCP_NETWORK };
typedef struct { double x, y, w, h; int kind, idx; } Hit;
typedef struct {
  char concept;                  /* 'A' 'B' 'C' */
  gboolean cc_open; int cc_page, cc_focus, cc_nitems;
  int hk, hi;                    /* hovered hit */
  int detail_k, detail_i;        /* pinned/forced popover (screenshots, right click) */
  int menu_proj;                 /* agent selection menu for project (-1 = closed) */
  int menu_sel;
  double mx, my;
  gboolean widgets[6];           /* quota, agents, projects, git, telemetry, notes */
  gboolean focus_mode, dnd;
  char toast[160]; gint64 toast_until;
  gboolean shot;                 /* rendering a screenshot */
  gboolean live_actions;         /* --live: really launch editors/terminals/agents */
  int W, H;
} UI;
extern UI U;

/* ------------------------------------------------------------------ data.c */
void tokens_load(void);
void data_init(gboolean shot);
void data_mock_busy(void);
void data_mock_light(void);
void data_bars_step(void);
void data_mock_idle(void);
void data_mock_paused(void);
void telemetry_sample(void);
void sys_refresh(void);
void git_scan_blocking(void);
void projects_refresh_blocking(void);
void agents_scan_real(void);
const char *agent_name(AgentKind k);
const char *agent_logo(AgentKind k);
const char *state_name(AState s);
gboolean state_active(AState s);
void day_date(int idx, char *buf, size_t n, gboolean longfmt);
void fmt_ago(gint64 t, char *b, size_t n);
void fmt_dur(gint64 secs, char *b, size_t n);
void fmt_left(gint64 secs, char *b, size_t n);
gint64 now_s(void);

/* ------------------------------------------------------------------ draw.c (shared primitives) */
enum { AL_L, AL_C, AL_R };
void hits_reset(void);
void hit(double x, double y, double w, double h, int kind, int idx);
const Hit *hit_at(double x, double y);
const Hit *hit_find(int kind, int idx);
void col(cairo_t *cr, RGB c, double a);
RGB gray(int v);
PangoLayout *lay(cairo_t *cr, const char *fam, double size, int weight, const char *s);
int text(cairo_t *cr, double x, double y, const char *fam, double size, int weight, RGB c, double a,
         const char *s, int align, int maxw);
int text_w(cairo_t *cr, const char *fam, double size, int weight, const char *s);
int text_sp(cairo_t *cr, double x, double y, const char *fam, double size, int weight, RGB c, double a,
            const char *s, int align, double spacing);
void fill(cairo_t *cr, double x, double y, double w, double h, RGB c, double a);
void box(cairo_t *cr, double x, double y, double w, double h, RGB c, double a);
void hl(cairo_t *cr, double x, double y, double w, RGB c, double a);
void vl(cairo_t *cr, double x, double y, double h, RGB c, double a);
void corners(cairo_t *cr, double x, double y, double w, double h, double len, RGB c, double a);
void logo(cairo_t *cr, const char *name, double x, double y, int px, RGB c, double a);
GdkRectangle protected_rect(void);
void draw_wallpaper(cairo_t *cr);
void draw_panel(cairo_t *cr);
void state_glyph(cairo_t *cr, double cx, double cy, double r, AState s, double a);
int heat_level(int count);
void spectrum(cairo_t *cr, double x, double y, double w, double h, gboolean playing, int style);
void music_block(cairo_t *cr, double cx, double y, double w, int style);
int notes_block(cairo_t *cr, double x, double y, double w, int style);
void sparkline(cairo_t *cr, double x, double y, double w, double h, const double *v, int n, double max,
               RGB c, double a, int style);
void seg_bar(cairo_t *cr, double x, double y, double w, double h, double frac, int segs, RGB on, RGB off);
void slider(cairo_t *cr, double x, double y, double w, double frac, int style, gboolean focus);
void toggle(cairo_t *cr, double x, double y, gboolean on, int style);
void icon(cairo_t *cr, const char *name, double cx, double cy, double s, RGB c, double a);
void popover_bg(cairo_t *cr, double x, double y, double w, double h, int style);
void toast_draw(cairo_t *cr);
void cc_item(int id, double x, double y, double w, double h);
gboolean cc_focused(int id);
gboolean cc_hot(int id);
extern int cc_order[96], cc_norder;
/* Command Center item ids (shared by all concepts so actions and keyboard navigation are common) */
enum { CC_NONE, CC_WIFI, CC_BT, CC_MIC, CC_FOCUS, CC_DND, CC_VOL, CC_BRIGHT, CC_OUTPUT, CC_WIDGETS, CC_NETWORK,
       CC_PREV, CC_PLAY, CC_NEXT, CC_SETTINGS, CC_PROFILE, CC_BACK, CC_POWER, CC_AGENTS,
       CC_W0, CC_W1, CC_W2, CC_W3, CC_W4, CC_W5,
       CC_OUT0, CC_OUT1, CC_OUT2, CC_OUT3, CC_NET0, CC_NET1, CC_NET2, CC_NET3,
       CC_AG0, CC_AG1, CC_AG2, CC_PJ0, CC_PJ1, CC_PJ2, CC_PJ3, CC_PJ4, CC_PJ5, CC_MAX };
extern const char *WIDGET_NAMES[6];
void data_tick(void);

/* ------------------------------------------------------------------ pop.c (components, style 0 A / 1 B / 2 C) */
int heatmap(cairo_t *cr, double x, double y, int weeks, int cell, int gap, int style, gboolean months, gboolean days);
void heat_legend(cairo_t *cr, double x, double y, int cell, int style);
void pop_gitday(cairo_t *cr, int st);
void pop_project(cairo_t *cr, int st);
void pop_menu(cairo_t *cr, int st);
void pop_agents(cairo_t *cr, int st, double x, double y);
void pop_telem(cairo_t *cr, int st, double right_x, double bottom_y);
void pop_quota(cairo_t *cr, int st);

/* ------------------------------------------------------------------ concepts */
void concept_a(cairo_t *cr);
void concept_b(cairo_t *cr);
void concept_c(cairo_t *cr);
void scene_draw(cairo_t *cr);
void ui_action(int kind, int idx, int button);
