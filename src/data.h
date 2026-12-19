/* monodesk — MONO 2.0 data providers (data.c, agents.c, sys.c). All read-only, no model tokens. */
#pragma once
#include "md.h"

/* ------------------------------------------------------------------ git activity (local commits only) */
#define GIT_WEEKS 53
#define GIT_DAYS (GIT_WEEKS * 7)
#define MAXREPO 32
typedef struct {
  int count[GIT_DAYS];        /* index 0 = oldest day (a Monday); today at today_idx */
  guint32 repos[GIT_DAYS];    /* bitmask into repo[] */
  char repo[MAXREPO][40]; char repo_path[MAXREPO][256]; gint64 repo_last[MAXREPO]; int repo_year[MAXREPO], repo_30d[MAXREPO]; int nrepo;
  int today_idx;
  int total_year, streak, longest, active_days, week_total, max;
  int nrepos_scanned;
  gint64 scanned_at; double scan_ms; gboolean ready, scanning;
  int q[3];                   /* heat level thresholds */
  char grid_start[16];        /* YYYY-MM-DD of index 0 */
} GitActivity;

/* ------------------------------------------------------------------ repositories */
#define MAXPROJ 10
typedef struct {
  char name[40], path[256], branch[128], last_subject[96], remote_url[256];
  int modified, untracked, staged, ahead, behind;
  gint64 last_commit;
  gboolean pinned, ok, has_upstream, detached;
} Project;

/* ------------------------------------------------------------------ agents */
typedef enum { AG_CLAUDE, AG_CODEX, AG_AGY } AgentKind;
typedef enum { S_OFFLINE, S_IDLE, S_RUNNING, S_THINKING, S_READING, S_EDITING, S_BUILDING, S_TESTING,
               S_WAITING, S_DONE, S_ERROR, S_UNKNOWN } AState;
#define MAXSESS 12
typedef struct {
  AgentKind kind; AState st;
  char id[64];             /* session id (claude/codex) or pid string */
  char project[40], cwd[256];
  gint64 started, state_at;
  int pid;
  char tmux[32];           /* tmux pane target when known */
  char source[48];         /* where the state comes from */
} Session;

/* ------------------------------------------------------------------ telemetry */
#define HIST 30            /* 30 samples × 2 s ≈ 60 s */
typedef struct {
  double cpu, mem, temp;
  double cpu_h[HIST]; int nh;
  int ncores; double core[16];
  double mem_total, mem_avail, swap_used, swap_total;   /* GiB */
  double freq;                                          /* GHz average */
  double rx, tx;                                        /* KiB/s */
  struct { char name[24]; double cpu, mem; } top[5], topm[5]; gboolean top_ok; int ntop, ntopm;
  gboolean temp_ok;
  int bat; char bat_state[16]; double bat_w; gboolean bat_ok;
} Telemetry;

typedef struct {
  GitActivity git;
  Project proj[MAXPROJ]; int nproj;
  Session sess[MAXSESS]; int nsess;
  Telemetry tel;
} Model;
extern Model M;

enum { DATA_GIT = 1, DATA_REPOS = 2, DATA_AGENTS = 4, DATA_TELEM = 8, DATA_QUOTA = 16 };

/* data.c */
void data_init(void);
void data_set_visible(gboolean board_visible);
void git_refresh(void);                 /* async */
void repos_refresh(void);               /* async */
void telemetry_sample(void);
void top_processes(double interval);
int heat_level(int count);
void day_date(int idx, char *buf, size_t n, gboolean longfmt);
void fmt_ago(gint64 t, char *b, size_t n);
void fmt_dur(gint64 secs, char *b, size_t n);
void fmt_left(gint64 secs, char *b, size_t n);
gint64 now_s(void);
void repo_pin(const char *name, const char *path, gboolean pin);
char *repo_github_url(const Project *p);
char *path_home(const char *p);

/* agents.c */
void agents_init(void);
void agents_scan(void);
const char *agent_name(AgentKind k);
const char *agent_short(AgentKind k);
const char *agent_logo(AgentKind k);
const char *state_name(AState s);
gboolean state_active(AState s);
void agent_launch(AgentKind k, const char *dir);
gboolean agent_focus(const Session *s);
int agents_waiting(void);
void agents_panel_update(void);
void md_notify(const char *key, const char *title, const char *body);
