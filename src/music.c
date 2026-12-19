/* monodesk — ambient music widget: MPRIS metadata + audio spectrum.
 *
 * Media:    event-driven MPRIS over D-Bus (NameOwnerChanged + PropertiesChanged); no polling.
 * Spectrum: when (and only when) the selected player is Playing, the desktop is visible and focus
 *           mode is off, a capture thread reads the default sink monitor through libpulse-simple
 *           (pipewire-pulse), runs a 4096-point FFT at the configured FPS and maps it to log-spaced
 *           bars with CAVA-style auto-sensitivity and gravity fall-off. Read-only: audio output is
 *           never touched. libpulse-simple is loaded with dlopen (runtime library already present). */
#include "md.h"
#include <dlfcn.h>
#include <math.h>
#include <string.h>
#include <complex.h>

/* ------------------------------------------------------------------ pulse simple (dlopen) */
typedef struct pa_simple pa_simple;
typedef struct { int format; guint32 rate; guint8 channels; } pa_sample_spec;
typedef struct { guint32 maxlength, tlength, prebuf, minreq, fragsize; } pa_buffer_attr;
static pa_simple *(*p_new)(const char *, const char *, int, const char *, const char *, const pa_sample_spec *,
                           const void *, const pa_buffer_attr *, int *);
static int (*p_read)(pa_simple *, void *, size_t, int *);
static void (*p_free)(pa_simple *);
#define PA_STREAM_RECORD 2
#define PA_SAMPLE_FLOAT32LE 5
#define RATE 44100
#define NFFT 4096
#define MAXBARS 128

/* ------------------------------------------------------------------ state */
typedef struct {
  char *unique, *bus;
  char status[16];
  char *title, *artist;
  gint64 length;    /* µs */
  gint64 seen_playing;
} Player;

static GDBusConnection *bus;
static GHashTable *players;   /* unique name -> Player* */
static Player *cur;
static GtkWidget *win;
static int W, H, spec_y;
static gboolean active, hovered, shown;
static double opacity;
static guint fade_src, hide_src, pos_src;
static int hot = -1;              /* hovered control: 0 prev, 1 play, 2 next */
static gint64 pos_us, pos_at;     /* last known position and when */
static gint64 last_raw = -1; static int pos_stuck;   /* some players never update Position */

/* shared with capture thread */
static GMutex mx;
static float bars_shared[MAXBARS];
static float bars[MAXBARS];
static gboolean silent = TRUE;
static volatile gint stop_flag;
static volatile gint idle_pending;
static GThread *cap_thread;
static int nbars_thread, fps_thread;

GtkWidget *music_window(void) { return win; }

/* ------------------------------------------------------------------ FFT (iterative radix-2) */
/* Real-input FFT of NFFT samples via one complex FFT of NFFT/2 points + split (halves the work). */
#define NH (NFFT / 2)
static float complex twiddle[NH / 2], split_w[NH];
static void fft_init(void) {
  for (int i = 0; i < NH / 2; i++) twiddle[i] = cosf(-2 * (float)M_PI * i / NH) + I * sinf(-2 * (float)M_PI * i / NH);
  for (int k = 0; k < NH; k++) split_w[k] = cosf(-2 * (float)M_PI * k / NFFT) + I * sinf(-2 * (float)M_PI * k / NFFT);
}
static void fft(float complex *a, int n) {
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { float complex t = a[i]; a[i] = a[j]; a[j] = t; }
  }
  for (int len = 2; len <= n; len <<= 1) {
    int step = n / len;
    for (int i = 0; i < n; i += len)
      for (int j = 0; j < len / 2; j++) {
        float complex u = a[i + j], v = a[i + j + len / 2] * twiddle[j * step];
        a[i + j] = u + v; a[i + j + len / 2] = u - v;
      }
  }
}

static gboolean frame_ready(gpointer u);
static double sens_saved = 4.0;

static gpointer capture(gpointer u) {
  (void)u;
  int nb = nbars_thread, hop = RATE / fps_thread;
  float *ring = g_new0(float, NFFT), *hopbuf = g_new0(float, hop), win_fn[NFFT];
  float complex *buf = g_new(float complex, NH);
  float prev[MAXBARS] = {0}, fall[MAXBARS] = {0}, mem[MAXBARS] = {0};
  int lo[MAXBARS], hi[MAXBARS];
  float weight[MAXBARS];
  double sens = sens_saved;   /* carried over between capture sessions */
  int quiet_frames = 0;
  fft_init();
  for (int i = 0; i < NFFT; i++) win_fn[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / (NFFT - 1));
  /* log-spaced bar edges 50 Hz .. 12 kHz */
  double fmin = 50, fmax = 12000;
  for (int b = 0; b < nb; b++) {
    double f0 = fmin * pow(fmax / fmin, (double)b / nb), f1 = fmin * pow(fmax / fmin, (double)(b + 1) / nb);
    lo[b] = (int)floor(f0 * NFFT / RATE); hi[b] = (int)ceil(f1 * NFFT / RATE);
    if (hi[b] <= lo[b]) hi[b] = lo[b] + 1;
    weight[b] = (float)pow((f0 + f1) / 2 / 1000.0, 0.30);   /* tilt: lift highs so the field looks even */
    if (weight[b] < 0.55f) weight[b] = 0.55f;
  }
  pa_sample_spec ss = {PA_SAMPLE_FLOAT32LE, RATE, 1};
  pa_buffer_attr ba = {(guint32)-1, (guint32)-1, (guint32)-1, (guint32)-1, (guint32)(hop * sizeof(float))};
  pa_simple *s = NULL;
  while (!g_atomic_int_get(&stop_flag)) {
    int err = 0;
    if (!s) {
      s = p_new(NULL, "monodesk", PA_STREAM_RECORD, "@DEFAULT_MONITOR@", "spectrum", &ss, NULL, &ba, &err);
      if (!s) { md_log("audio: connect failed (%d)", err); g_usleep(1000000); continue; }
    }
    if (p_read(s, hopbuf, hop * sizeof(float), &err) < 0) {
      md_log("audio: read failed (%d), reconnecting", err);
      p_free(s); s = NULL; g_usleep(300000); continue;
    }
    if (hop < NFFT) {
      memmove(ring, ring + hop, (NFFT - hop) * sizeof(float));
      memcpy(ring + NFFT - hop, hopbuf, hop * sizeof(float));
    } else {   /* low FPS: one read is longer than the FFT window, keep its newest NFFT samples */
      memcpy(ring, hopbuf + (hop - NFFT), NFFT * sizeof(float));
    }
    double energy = 0;
    for (int i = 0; i < hop; i++) energy += hopbuf[i] * hopbuf[i];
    if (energy / hop < 1e-9) quiet_frames++; else quiet_frames = 0;
    gboolean is_silent = quiet_frames > fps_thread;   /* ~1 s of digital silence */
    float out[MAXBARS];
    if (!is_silent) {
      for (int i = 0; i < NH; i++) buf[i] = ring[2 * i] * win_fn[2 * i] + I * (ring[2 * i + 1] * win_fn[2 * i + 1]);
      fft(buf, NH);
      /* split: X[k] = (Z[k] + conj Z[N/2-k])/2 + W^k (Z[k] - conj Z[N/2-k])/(2i), k < N/2 */
      static float complex spec[NH];
      for (int k = 0; k < NH; k++) {
        float complex zk = buf[k], zc = conjf(buf[(NH - k) & (NH - 1)]);
        spec[k] = 0.5f * (zk + zc) - 0.5f * I * split_w[k] * (zk - zc);
      }
      float peak = 0;
      for (int b = 0; b < nb; b++) {
        float m = 0;
        for (int k = lo[b]; k < hi[b] && k < NH; k++) { float re = crealf(spec[k]), im = cimagf(spec[k]), a = re * re + im * im; if (a > m) m = a; }
        float v = sqrtf(sqrtf(m)) * weight[b] * (float)(sens * cfg.gain) * 0.035f;
        /* integral smoothing (CAVA "noise reduction") */
        v = mem[b] * 0.55f + v * 0.45f; mem[b] = v;
        v = powf(v, 1.2f);
        if (v > peak) peak = v;
        if (v > 1.0f) v = 1.0f;
        /* gravity fall-off */
        if (v < prev[b]) { fall[b] += 0.012f; v = MAX(v, prev[b] - fall[b] * fall[b] * 6); }
        else fall[b] = 0;
        prev[b] = v; out[b] = v;
      }
      /* auto-sensitivity: keep the loudest bar around 0.75-0.9 of the height */
      if (peak > 0.92f) sens *= 0.96; else if (peak < 0.70f && peak > 1e-4f) sens *= 1.025;
      sens = CLAMP(sens, 0.02, 2000.0);   /* monitor is post-volume: quiet output needs a lot of gain */
      /* gentle neighbour smoothing for a restrained silhouette */
      float tmp[MAXBARS];
      for (int b = 0; b < nb; b++) {
        float l = out[MAX(b - 1, 0)], r = out[MIN(b + 1, nb - 1)];
        tmp[b] = MAX(out[b], 0.25f * (l + r));
      }
      memcpy(out, tmp, nb * sizeof(float));
    } else {
      for (int b = 0; b < nb; b++) { prev[b] *= 0.7f; out[b] = prev[b] < 0.01f ? 0 : prev[b]; mem[b] = 0; }
    }
    g_mutex_lock(&mx);
    memcpy(bars_shared, out, nb * sizeof(float));
    silent = is_silent;
    g_mutex_unlock(&mx);
    if (g_atomic_int_compare_and_exchange(&idle_pending, 0, 1)) g_idle_add(frame_ready, NULL);
  }
  sens_saved = sens;
  if (s) p_free(s);
  g_free(ring); g_free(hopbuf); g_free(buf);
  return NULL;
}

static gboolean audio_lib(void) {
  static int ok = -1;
  if (ok >= 0) return ok;
  void *h = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
  if (h) {
    p_new = dlsym(h, "pa_simple_new"); p_read = dlsym(h, "pa_simple_read"); p_free = dlsym(h, "pa_simple_free");
  }
  ok = h && p_new && p_read && p_free;
  if (!ok) md_log("audio: libpulse-simple not available, spectrum disabled");
  return ok;
}

static void capture_start(void) {
  if (cap_thread || !audio_lib()) return;
  g_atomic_int_set(&stop_flag, 0);
  nbars_thread = cfg.bars;
  fps_thread = cfg.fps;
  cap_thread = g_thread_new("monodesk-audio", capture, NULL);
  md_log("audio capture started");
}
static void capture_stop(void) {
  if (!cap_thread) return;
  g_atomic_int_set(&stop_flag, 1);
  g_thread_join(cap_thread);   /* returns within one hop (~45 ms) */
  cap_thread = NULL;
  memset(bars, 0, sizeof bars);
  md_log("audio capture stopped");
}

/* ------------------------------------------------------------------ drawing */
static void spec_rect(GdkRectangle *r) { r->x = 0; r->y = spec_y - 1; r->width = W; r->height = cfg.spec_h + 8; }

static gboolean frame_ready(gpointer u) {
  (void)u;
  g_atomic_int_set(&idle_pending, 0);
  if (!win || !shown) return G_SOURCE_REMOVE;
  /* redraw only when the quantised picture (cells per bar) actually changes */
  static int last_cells[MAXBARS];
  gboolean changed = FALSE;
  g_mutex_lock(&mx);
  for (int b = 0; b < cfg.bars; b++) {
    bars[b] = bars_shared[b];
    int c = bars[b] < 0.004f ? 0 : (int)ceil(bars[b] * cfg.spec_h / 3.0);
    if (c != last_cells[b]) { last_cells[b] = c; changed = TRUE; }
  }
  g_mutex_unlock(&mx);
  if (!changed) return G_SOURCE_REMOVE;
  GdkRectangle r; spec_rect(&r);
  gtk_widget_queue_draw_area(win, r.x, r.y, r.width, r.height);
  return G_SOURCE_REMOVE;
}

static void draw_icon(cairo_t *cr, int which, double cx, double cy, gboolean playing) {
  if (which == 0 || which == 2) {
    double d = which == 0 ? -1 : 1;
    cairo_move_to(cr, cx - 3.5 * d, cy - 4); cairo_line_to(cr, cx + 2.5 * d, cy); cairo_line_to(cr, cx - 3.5 * d, cy + 4); cairo_close_path(cr);
    cairo_fill(cr);
    cairo_rectangle(cr, which == 0 ? cx - 4 : cx + 3, cy - 4, 1.2, 8); cairo_fill(cr);
  } else if (playing) {
    cairo_rectangle(cr, cx - 3.5, cy - 4.5, 2.2, 9); cairo_rectangle(cr, cx + 1.3, cy - 4.5, 2.2, 9); cairo_fill(cr);
  } else {
    cairo_move_to(cr, cx - 3, cy - 5); cairo_line_to(cr, cx + 4.5, cy); cairo_line_to(cr, cx - 3, cy + 5); cairo_close_path(cr); cairo_fill(cr);
  }
}

static gint64 cur_pos(void) {
  if (!cur) return 0;
  gint64 p = pos_us;
  if (!strcmp(cur->status, "Playing")) p += g_get_monotonic_time() - pos_at;
  return CLAMP(p, 0, cur->length > 0 ? cur->length : p);
}

static gboolean draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)w; (void)u;
  cairo_save(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(cr, 0, 0, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
  if (!cur) return TRUE;
  gboolean playing = !strcmp(cur->status, "Playing");
  int tw, th;
  double cx1, cy1, cx2, cy2;
  cairo_clip_extents(cr, &cx1, &cy1, &cx2, &cy2);
  if (cy1 < spec_y - 2) {   /* spectrum-only frames skip text layout entirely */
  const char *title = cur->title && *cur->title ? cur->title : "Unknown track";
  PangoLayout *l = md_layout(cr, cfg.font_sans, cfg.fs_title + 0.5, PANGO_WEIGHT_MEDIUM, title);
  pango_layout_set_width(l, (int)(W * 0.86) * PANGO_SCALE);
  pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
  pango_layout_set_single_paragraph_mode(l, TRUE);
  md_text_size(l, &tw, &th);
  md_set_rgb(cr, cfg.text, playing ? 0.92 : 0.55);
  cairo_move_to(cr, (W - tw) / 2.0, 0); pango_cairo_show_layout(cr, l);
  g_object_unref(l);
  if (cur->artist && *cur->artist) {
    l = md_layout(cr, cfg.font_sans, cfg.fs_small + 0.5, PANGO_WEIGHT_NORMAL, cur->artist);
    pango_layout_set_width(l, (int)(W * 0.7) * PANGO_SCALE);
    pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
    pango_layout_set_single_paragraph_mode(l, TRUE);
    int aw, ah; md_text_size(l, &aw, &ah);
    md_set_rgb(cr, cfg.secondary, 1);
    cairo_move_to(cr, (W - aw) / 2.0, th + 2); pango_cairo_show_layout(cr, l);
    g_object_unref(l);
  }
  }
  /* spectrum: thin bars built from 2px cells with 1px gaps (echoes the wallpaper's dither) */
  int n = cfg.bars;
  double slot = (double)W / n;
  int base = spec_y + cfg.spec_h;
  int rows = cfg.spec_h / 3;
  for (int c = 0; c < rows; c++) {          /* one fill per row: all cells of equal density together */
    gboolean anyc = FALSE;
    for (int b = 0; b < n; b++) {
      if (bars[b] < 0.004 || (int)ceil(bars[b] * cfg.spec_h / 3.0) <= c) continue;
      cairo_rectangle(cr, (int)(b * slot + slot / 2 - 1), base - 2 - c * 3, 2, 2);
      anyc = TRUE;
    }
    if (!anyc) break;
    md_set_rgb(cr, cfg.support, 0.30 + 0.55 * (1 - (double)c / rows));   /* cells fade upwards: density, no glow */
    cairo_fill(cr);
  }
  /* hover: progress + controls */
  if (hovered) {
    double py = base + 5;
    md_set_rgb(cr, cfg.active, 1); cairo_rectangle(cr, 0, py, W, 1); cairo_fill(cr);
    if (cur->length > 0 && pos_stuck < 1) {   /* hide progress if the player reports a frozen position */
      double f = (double)cur_pos() / cur->length;
      md_set_rgb(cr, cfg.support, 1); cairo_rectangle(cr, 0, py, W * CLAMP(f, 0, 1), 1); cairo_fill(cr);
    }
    double cy = base + 20;
    for (int i = 0; i < 3; i++) {
      md_set_rgb(cr, hot == i ? cfg.emph : cfg.support, 1);
      draw_icon(cr, i, W / 2.0 + (i - 1) * 30, cy, playing);
    }
  }
  return TRUE;
}

/* ------------------------------------------------------------------ show / hide */
static gboolean fade_step(gpointer u) {
  (void)u;
  double target = shown ? 1.0 : 0.0;
  opacity += (target > opacity ? 1 : -1) * 0.12;
  if ((shown && opacity >= 1) || (!shown && opacity <= 0)) {
    opacity = target;
    fade_src = 0;
    gtk_widget_set_opacity(win, opacity);
    if (!shown) gtk_widget_hide(win);
    return G_SOURCE_REMOVE;
  }
  gtk_widget_set_opacity(win, opacity);
  return G_SOURCE_CONTINUE;
}
static void set_shown(gboolean s) {
  if (s == shown) return;
  shown = s;
  if (s) { gtk_widget_set_opacity(win, opacity); gtk_widget_show(win); }
  if (!fade_src) fade_src = g_timeout_add(30, fade_step, NULL);
}

static gboolean hide_timeout(gpointer u) { (void)u; hide_src = 0; set_shown(FALSE); return G_SOURCE_REMOVE; }

static void update_state(void) {
  /* choose player: any Playing (preferred name first, then most recent), else keep current if paused */
  Player *best = NULL;
  GHashTableIter it; gpointer k, v;
  g_hash_table_iter_init(&it, players);
  while (g_hash_table_iter_next(&it, &k, &v)) {
    Player *p = v;
    if (strcmp(p->status, "Playing")) continue;
    gboolean pref = cfg.preferred_player[0] && strstr(p->bus, cfg.preferred_player);
    gboolean bpref = best && cfg.preferred_player[0] && strstr(best->bus, cfg.preferred_player);
    if (!best || (pref && !bpref) || (pref == bpref && p->seen_playing > best->seen_playing)) best = p;
  }
  if (best) cur = best;
  else if (cur && !g_hash_table_contains(players, cur->unique)) cur = NULL;

  gboolean playing = cur && !strcmp(cur->status, "Playing");
  if (hide_src) { g_source_remove(hide_src); hide_src = 0; }
  if (!active || !cur) { set_shown(FALSE); capture_stop(); }
  else if (playing) { set_shown(TRUE); capture_start(); }
  else { capture_stop(); if (shown) hide_src = g_timeout_add_seconds(MAX(1, cfg.hide_after_s), hide_timeout, NULL); }
  if (win) gtk_widget_queue_draw(win);
}

/* ------------------------------------------------------------------ MPRIS */
static void player_free(gpointer d) {
  Player *p = d;
  if (p == cur) cur = NULL;
  g_free(p->unique); g_free(p->bus); g_free(p->title); g_free(p->artist); g_free(p);
}

static void apply_props(Player *p, GVariant *dict) {
  GVariantIter it; const char *key; GVariant *val;
  g_variant_iter_init(&it, dict);
  while (g_variant_iter_next(&it, "{&sv}", &key, &val)) {
    if (!strcmp(key, "PlaybackStatus")) {
      g_strlcpy(p->status, g_variant_get_string(val, NULL), sizeof p->status);
      if (!strcmp(p->status, "Playing")) p->seen_playing = g_get_monotonic_time();
    } else if (!strcmp(key, "Metadata")) {
      g_clear_pointer(&p->title, g_free); g_clear_pointer(&p->artist, g_free); p->length = 0;
      GVariantIter mi; const char *mk; GVariant *mv;
      g_variant_iter_init(&mi, val);
      while (g_variant_iter_next(&mi, "{&sv}", &mk, &mv)) {
        if (!strcmp(mk, "xesam:title") && g_variant_is_of_type(mv, G_VARIANT_TYPE_STRING)) p->title = g_variant_dup_string(mv, NULL);
        else if (!strcmp(mk, "xesam:artist")) {
          if (g_variant_is_of_type(mv, G_VARIANT_TYPE_STRING_ARRAY)) {
            const char **a = g_variant_get_strv(mv, NULL);
            p->artist = g_strjoinv(", ", (char **)a); g_free(a);
          } else if (g_variant_is_of_type(mv, G_VARIANT_TYPE_STRING)) p->artist = g_variant_dup_string(mv, NULL);
        } else if (!strcmp(mk, "mpris:length")) {
          if (g_variant_is_of_type(mv, G_VARIANT_TYPE_INT64)) p->length = g_variant_get_int64(mv);
          else if (g_variant_is_of_type(mv, G_VARIANT_TYPE_UINT64)) p->length = g_variant_get_uint64(mv);
          else if (g_variant_is_of_type(mv, G_VARIANT_TYPE_INT32)) p->length = g_variant_get_int32(mv);
        }
        g_variant_unref(mv);
      }
      if (p == cur) { pos_us = 0; pos_at = g_get_monotonic_time(); }
    } else if (!strcmp(key, "Position") && p == cur) {
      pos_us = g_variant_get_int64(val); pos_at = g_get_monotonic_time();
    }
    g_variant_unref(val);
  }
}

static void getall_done(GObject *src, GAsyncResult *res, gpointer u) {
  char *unique = u;
  GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
  Player *p = g_hash_table_lookup(players, unique);
  if (r && p) { GVariant *d = g_variant_get_child_value(r, 0); apply_props(p, d); g_variant_unref(d); update_state(); }
  if (r) g_variant_unref(r);
  g_free(unique);
}

static void add_player(const char *busname, const char *unique) {
  if (g_hash_table_contains(players, unique)) return;
  Player *p = g_new0(Player, 1);
  p->unique = g_strdup(unique); p->bus = g_strdup(busname);
  g_strlcpy(p->status, "Stopped", sizeof p->status);
  g_hash_table_insert(players, p->unique, p);
  g_dbus_connection_call(bus, unique, "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "GetAll",
                         g_variant_new("(s)", "org.mpris.MediaPlayer2.Player"), G_VARIANT_TYPE("(a{sv})"),
                         G_DBUS_CALL_FLAGS_NONE, 3000, NULL, getall_done, g_strdup(unique));
}

static void owner_done(GObject *src, GAsyncResult *res, gpointer u) {
  char *name = u;
  GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
  if (r) { const char *own; g_variant_get(r, "(&s)", &own); add_player(name, own); g_variant_unref(r); }
  g_free(name);
}

static void on_owner(GDBusConnection *c, const char *s, const char *p, const char *i, const char *sig, GVariant *par, gpointer u) {
  (void)c; (void)s; (void)p; (void)i; (void)sig; (void)u;
  const char *name, *old, *new;
  g_variant_get(par, "(&s&s&s)", &name, &old, &new);
  if (!g_str_has_prefix(name, "org.mpris.MediaPlayer2.")) return;
  if (*old) g_hash_table_remove(players, old);
  if (*new) add_player(name, new);
  update_state();
}

static void on_props(GDBusConnection *c, const char *sender, const char *p, const char *i, const char *sig, GVariant *par, gpointer u) {
  (void)c; (void)p; (void)i; (void)sig; (void)u;
  Player *pl = g_hash_table_lookup(players, sender);
  if (!pl) return;
  const char *iface; GVariant *changed, *inval;
  g_variant_get(par, "(&s@a{sv}@as)", &iface, &changed, &inval);
  if (!strcmp(iface, "org.mpris.MediaPlayer2.Player")) { apply_props(pl, changed); update_state(); }
  g_variant_unref(changed); g_variant_unref(inval);
}

static void on_seeked(GDBusConnection *c, const char *sender, const char *p, const char *i, const char *sig, GVariant *par, gpointer u) {
  (void)c; (void)p; (void)i; (void)sig; (void)u;
  if (cur && !strcmp(sender, cur->unique)) { g_variant_get(par, "(x)", &pos_us); pos_at = g_get_monotonic_time(); }
}

static void list_done(GObject *src, GAsyncResult *res, gpointer u) {
  (void)u;
  GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
  if (!r) return;
  GVariantIter *it; const char *n;
  g_variant_get(r, "(as)", &it);
  while (g_variant_iter_next(it, "&s", &n))
    if (g_str_has_prefix(n, "org.mpris.MediaPlayer2."))
      g_dbus_connection_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
                             g_variant_new("(s)", n), G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 2000, NULL, owner_done, g_strdup(n));
  g_variant_iter_free(it);
  g_variant_unref(r);
}

static void pos_done(GObject *src, GAsyncResult *res, gpointer u) {
  (void)u;
  GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
  if (!r) return;
  GVariant *v; g_variant_get(r, "(v)", &v);
  if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64)) {
    gint64 raw = g_variant_get_int64(v);
    if (cur && !strcmp(cur->status, "Playing")) pos_stuck = raw == last_raw ? pos_stuck + 1 : 0;
    last_raw = raw;
    pos_us = raw; pos_at = g_get_monotonic_time();
  }
  g_variant_unref(v); g_variant_unref(r);
  if (win) gtk_widget_queue_draw(win);
}
static gboolean pos_tick(gpointer u) {
  (void)u;
  if (!cur) return G_SOURCE_CONTINUE;
  g_dbus_connection_call(bus, cur->unique, "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
                         g_variant_new("(ss)", "org.mpris.MediaPlayer2.Player", "Position"), G_VARIANT_TYPE("(v)"),
                         G_DBUS_CALL_FLAGS_NONE, 1000, NULL, pos_done, NULL);
  return G_SOURCE_CONTINUE;
}

static void control(const char *method) {
  if (!cur) return;
  g_dbus_connection_call(bus, cur->unique, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", method,
                         NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL, NULL);
}

void music_cmd(const char *method) { control(method); }
void music_media(MdMedia *m) {
  memset(m, 0, sizeof *m);
  if (!cur) return;
  m->present = TRUE;
  m->playing = !strcmp(cur->status, "Playing");
  g_strlcpy(m->title, cur->title ? cur->title : "", sizeof m->title);
  g_strlcpy(m->artist, cur->artist ? cur->artist : "", sizeof m->artist);
  m->len = cur->length / 1e6; m->pos = cur_pos() / 1e6;
  m->pos_ok = cur->length > 0 && pos_stuck < 1;
}

/* ------------------------------------------------------------------ input */
static int control_at(double x, double y) {
  double cy = spec_y + cfg.spec_h + 20;
  if (fabs(y - cy) > 10) return -1;
  for (int i = 0; i < 3; i++) if (fabs(x - (W / 2.0 + (i - 1) * 30)) <= 11) return i;
  return -1;
}
static gboolean on_enter(GtkWidget *w, GdkEventCrossing *e, gpointer u) {
  (void)w; (void)e; (void)u;
  hovered = TRUE;
  pos_tick(NULL);
  if (!pos_src) pos_src = g_timeout_add_seconds(1, pos_tick, NULL);
  if (hide_src) { g_source_remove(hide_src); hide_src = 0; }
  gtk_widget_queue_draw(win);
  return FALSE;
}
static gboolean on_leave(GtkWidget *w, GdkEventCrossing *e, gpointer u) {
  (void)w; (void)u;
  if (e->detail == GDK_NOTIFY_INFERIOR) return FALSE;
  hovered = FALSE; hot = -1;
  if (pos_src) { g_source_remove(pos_src); pos_src = 0; }
  update_state();
  return FALSE;
}
static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u) {
  (void)u;
  if (!hovered) on_enter(w, NULL, NULL);   /* enter may be missed when the window appears under the pointer */
  int h = control_at(e->x, e->y);
  if (h != hot) { hot = h; gtk_widget_queue_draw(win); }
  return FALSE;
}
static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u) {
  (void)w; (void)u;
  if (e->button != 1 || e->type != GDK_BUTTON_PRESS) return FALSE;
  int c = control_at(e->x, e->y);
  if (c == 0) control("Previous"); else if (c == 1) control("PlayPause"); else if (c == 2) control("Next");
  return TRUE;
}

/* ------------------------------------------------------------------ lifecycle */
void music_layout(void) {
  GdkRectangle s = md_screen();
  W = s.width * cfg.music_w_pct / 100;
  spec_y = 44;
  H = spec_y + cfg.spec_h + 32;
  gtk_widget_set_size_request(win, W, H);
  gtk_window_resize(GTK_WINDOW(win), W, H);
  int y = s.y + s.height - cfg.margin_bottom - H;
  GdkRectangle p = md_protected();
  if (y < p.y + p.height) md_log("music widget overlaps protected artwork area (y=%d < %d)", y, p.y + p.height);
  gtk_window_move(GTK_WINDOW(win), s.x + (s.width - W) / 2, y);
  if (cap_thread && (nbars_thread != cfg.bars || fps_thread != cfg.fps)) { capture_stop(); update_state(); }
}

void music_set_active(gboolean on) {
  if (on == active) return;
  active = on;
  update_state();
}

void music_init(void) {
  win = md_desktop_window("monodesk-music", FALSE);
  gtk_widget_add_events(win, GDK_POINTER_MOTION_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_BUTTON_PRESS_MASK);
  g_signal_connect(win, "draw", G_CALLBACK(draw), NULL);
  g_signal_connect(win, "enter-notify-event", G_CALLBACK(on_enter), NULL);
  g_signal_connect(win, "leave-notify-event", G_CALLBACK(on_leave), NULL);
  g_signal_connect(win, "motion-notify-event", G_CALLBACK(on_motion), NULL);
  g_signal_connect(win, "button-press-event", G_CALLBACK(on_press), NULL);
  gtk_widget_realize(win);
  players = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, player_free);
  bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
  if (!bus) { md_log("music: no session bus"); return; }
  g_dbus_connection_signal_subscribe(bus, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus",
                                     "org.mpris.MediaPlayer2", G_DBUS_SIGNAL_FLAGS_MATCH_ARG0_NAMESPACE, on_owner, NULL, NULL);
  g_dbus_connection_signal_subscribe(bus, NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", "/org/mpris/MediaPlayer2",
                                     "org.mpris.MediaPlayer2.Player", G_DBUS_SIGNAL_FLAGS_NONE, on_props, NULL, NULL);
  g_dbus_connection_signal_subscribe(bus, NULL, "org.mpris.MediaPlayer2.Player", "Seeked", "/org/mpris/MediaPlayer2",
                                     NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_seeked, NULL, NULL);
  g_dbus_connection_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames",
                         NULL, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 2000, NULL, list_done, NULL);
}

/* visual QA: force the hover state (monodesk-ctl qa music) */
void music_debug_hover(gboolean on) { hovered = on; hot = on ? 1 : -1; if (on) pos_tick(NULL); if (win) gtk_widget_queue_draw(win); }
