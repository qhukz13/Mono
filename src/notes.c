/* monodesk — quick notes scratchpad.
 * One GtkTextBuffer is shared by the transparent desktop view and the Super+N popup editor.
 * Plain Markdown file; debounced atomic writes (temp + fsync + rename); external edits are detected
 * through a file monitor and never silently overwritten (a conflict copy is kept). */
#include "ui.h"
#include <gdk/gdkx.h>
#include <glib/gstdio.h>
#include <string.h>

static GtkWidget *win, *view, *scroll, *popup, *pview;
static GtkTextBuffer *buf;
static GtkCssProvider *css;
static GFileMonitor *mon;
static guint save_src, tag_src;
static gboolean dirty, loading, active, editing;
static gint64 known_mtime = -1;
static goffset known_size = -1;
static int W;

GtkWidget *notes_window(void) { return win; }

/* ------------------------------------------------------------------ file io */
static gboolean file_stat(gint64 *mt, goffset *sz) {
  GStatBuf st;
  if (g_stat(cfg.notes_path, &st) != 0) return FALSE;
  *mt = (gint64)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
  *sz = st.st_size;
  return TRUE;
}

static void retag(void);

static void load_file(void) {
  char *text = NULL; gsize len = 0;
  if (!g_file_get_contents(cfg.notes_path, &text, &len, NULL)) { text = g_strdup(""); len = 0; }
  if (!g_utf8_validate(text, len, NULL)) { md_log("notes: file is not valid UTF-8, not loaded"); g_free(text); return; }
  GtkTextIter it;
  gtk_text_buffer_get_iter_at_mark(buf, &it, gtk_text_buffer_get_insert(buf));
  int off = gtk_text_iter_get_offset(&it);
  loading = TRUE;
  gtk_text_buffer_set_text(buf, text, len);
  loading = FALSE;
  gtk_text_buffer_get_iter_at_offset(buf, &it, off);
  gtk_text_buffer_place_cursor(buf, &it);
  gtk_text_buffer_set_modified(buf, FALSE);
  dirty = FALSE;
  file_stat(&known_mtime, &known_size);
  g_free(text);
  retag();
}

static void save_conflict_copy(const char *text) {
  GDateTime *d = g_date_time_new_now_local();
  char *ts = g_date_time_format(d, "%Y%m%d-%H%M%S");
  char *path = g_strdup_printf("%s.conflict-%s", cfg.notes_path, ts);
  g_file_set_contents_full(path, text, -1, G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, NULL);
  md_log("notes: external edit while dirty; local version kept at %s", path);
  GNotification *n = g_notification_new("Notes changed on disk");
  char *body = g_strdup_printf("Your unsaved text was kept in %s", path);
  g_notification_set_body(n, body);
  g_application_send_notification(G_APPLICATION(md_app), "notes-conflict", n);
  g_object_unref(n); g_free(body); g_free(path); g_free(ts); g_date_time_unref(d);
}

static gboolean save_now(gpointer u) {
  (void)u;
  if (save_src) { g_source_remove(save_src); save_src = 0; }
  if (!dirty) return G_SOURCE_REMOVE;
  GtkTextIter a, b;
  gtk_text_buffer_get_bounds(buf, &a, &b);
  char *text = gtk_text_buffer_get_text(buf, &a, &b, FALSE);
  gint64 mt; goffset sz;
  if (file_stat(&mt, &sz) && known_mtime >= 0 && (mt != known_mtime || sz != known_size)) {
    /* someone else wrote the file since we last read/wrote it */
    save_conflict_copy(text);
    g_free(text);
    load_file();
    return G_SOURCE_REMOVE;
  }
  char *dir = g_path_get_dirname(cfg.notes_path);
  g_mkdir_with_parents(dir, 0700);
  g_free(dir);
  GError *e = NULL;
  if (g_file_set_contents_full(cfg.notes_path, text, -1, G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, &e)) {
    dirty = FALSE;
    file_stat(&known_mtime, &known_size);
  } else {
    md_log("notes: save failed: %s", e->message);
    g_error_free(e);
  }
  g_free(text);
  return G_SOURCE_REMOVE;
}

static void on_file(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer u) {
  (void)m; (void)f; (void)o; (void)u;
  if (ev != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && ev != G_FILE_MONITOR_EVENT_CREATED &&
      ev != G_FILE_MONITOR_EVENT_RENAMED && ev != G_FILE_MONITOR_EVENT_MOVED_IN) return;
  gint64 mt; goffset sz;
  if (!file_stat(&mt, &sz) || (mt == known_mtime && sz == known_size)) return;   /* our own write */
  if (dirty) {
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(buf, &a, &b);
    char *text = gtk_text_buffer_get_text(buf, &a, &b, FALSE);
    save_conflict_copy(text);
    g_free(text);
  }
  load_file();
}

/* ------------------------------------------------------------------ light markdown styling */
static gboolean do_retag(gpointer u) {
  (void)u;
  tag_src = 0;
  GtkTextIter a, b;
  gtk_text_buffer_get_bounds(buf, &a, &b);
  gtk_text_buffer_remove_all_tags(buf, &a, &b);
  int lines = gtk_text_buffer_get_line_count(buf);
  for (int i = 0; i < lines; i++) {
    GtkTextIter s, e;
    gtk_text_buffer_get_iter_at_line(buf, &s, i);
    e = s;
    if (!gtk_text_iter_ends_line(&e)) gtk_text_iter_forward_to_line_end(&e);
    char *t = gtk_text_iter_get_text(&s, &e);
    const char *p = t;
    while (*p == ' ') p++;
    int ind = p - t;
    if ((p[0] == '-' || p[0] == '*') && p[1] == ' ' && p[2] == '[' && p[4] == ']') {
      GtkTextIter bs = s, be;
      gtk_text_iter_forward_chars(&bs, ind + 2);
      be = bs; gtk_text_iter_forward_chars(&be, 3);
      gtk_text_buffer_apply_tag_by_name(buf, "box", &bs, &be);
      if (p[3] == 'x' || p[3] == 'X') gtk_text_buffer_apply_tag_by_name(buf, "done", &be, &e);
    } else if (p[0] == '#') {
      gtk_text_buffer_apply_tag_by_name(buf, "head", &s, &e);
    } else if (p[0] == '>' ) {
      gtk_text_buffer_apply_tag_by_name(buf, "dim", &s, &e);
    }
    g_free(t);
  }
  return G_SOURCE_REMOVE;
}
static void retag(void) { if (!tag_src) tag_src = g_timeout_add(120, do_retag, NULL); }

static gboolean toggle_box_at(GtkTextIter *at) {
  GtkTextIter s = *at;
  gtk_text_iter_set_line_offset(&s, 0);
  GtkTextIter e = s;
  if (!gtk_text_iter_ends_line(&e)) gtk_text_iter_forward_to_line_end(&e);
  char *t = gtk_text_iter_get_text(&s, &e);
  const char *p = t;
  while (*p == ' ') p++;
  gboolean ok = FALSE;
  if ((p[0] == '-' || p[0] == '*') && p[1] == ' ' && p[2] == '[' && p[4] == ']') {
    GtkTextIter x = s, y;
    gtk_text_iter_forward_chars(&x, (p - t) + 3);
    y = x; gtk_text_iter_forward_char(&y);
    gtk_text_buffer_begin_user_action(buf);
    gtk_text_buffer_delete(buf, &x, &y);
    gtk_text_buffer_insert(buf, &x, (p[3] == 'x' || p[3] == 'X') ? " " : "x", 1);
    gtk_text_buffer_end_user_action(buf);
    ok = TRUE;
  }
  g_free(t);
  return ok;
}

static void on_changed(GtkTextBuffer *b, gpointer u) {
  (void)b; (void)u;
  if (loading) return;
  dirty = TRUE;
  if (save_src) g_source_remove(save_src);
  save_src = g_timeout_add(700, save_now, NULL);
  retag();
  if (win) gtk_widget_queue_draw(win);
}

/* ------------------------------------------------------------------ views */
static gboolean on_view_press(GtkWidget *v, GdkEventButton *e, gpointer u) {
  (void)u;
  if (e->button != 1 || e->type != GDK_BUTTON_PRESS) return FALSE;
  int bx, by;
  gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(v), GTK_TEXT_WINDOW_WIDGET, e->x, e->y, &bx, &by);
  GtkTextIter it;
  if (!gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(v), &it, bx, by)) return FALSE;
  GtkTextTag *box = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(buf), "box");
  if (gtk_text_iter_has_tag(&it, box)) { toggle_box_at(&it); return TRUE; }
  return FALSE;
}

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u) {
  (void)u;
  if (e->keyval == GDK_KEY_Escape) {
    save_now(NULL);
    if (w == popup) gtk_widget_hide(popup);
    else { gtk_window_set_focus(GTK_WINDOW(win), NULL); }
    return TRUE;
  }
  if ((e->state & GDK_CONTROL_MASK) && (e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter)) {
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_mark(buf, &it, gtk_text_buffer_get_insert(buf));
    if (!toggle_box_at(&it)) {   /* no checkbox on this line: turn it into one */
      GtkTextIter s = it; gtk_text_iter_set_line_offset(&s, 0);
      gtk_text_buffer_insert(buf, &s, "- [ ] ", -1);
    }
    return TRUE;
  }
  if ((e->state & GDK_CONTROL_MASK) && e->keyval == GDK_KEY_s) { save_now(NULL); return TRUE; }
  return FALSE;
}

static GtkWidget *make_view(void) {
  GtkWidget *v = gtk_text_view_new_with_buffer(buf);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(v), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(v), 2);
  gtk_text_view_set_pixels_inside_wrap(GTK_TEXT_VIEW(v), 1);
  gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(v), FALSE);
  g_signal_connect(v, "button-press-event", G_CALLBACK(on_view_press), NULL);
  return v;
}

static gboolean buffer_empty(void) {   /* only whitespace counts as empty */
  GtkTextIter it;
  gtk_text_buffer_get_start_iter(buf, &it);
  while (!gtk_text_iter_is_end(&it)) { if (!g_unichar_isspace(gtk_text_iter_get_char(&it))) return FALSE; gtk_text_iter_forward_char(&it); }
  return TRUE;
}

#define NOTE_MIN 66   /* always a small visible box, three lines high */
#define NP 12   /* window padding: corner markers sit 8 px outside the content, like every Concept C module */
/* The window keeps one size (max_height); only the drawn frame follows the text. Resizing it while mapped could freeze
 * its painting (see surf_place in ui.c). The unused part is transparent and passes clicks through. */
static int frame_h(void) { return NP + 21 + gtk_widget_get_allocated_height(scroll) + NP + 2; }
static void pass_clicks(void) {
  int h = frame_h();
  cairo_region_t *r = cairo_region_create_rectangle(&(cairo_rectangle_int_t){0, 0, W, h});
  gtk_widget_input_shape_combine_region(win, r);
  cairo_region_destroy(r);
}
static void on_scroll_alloc(GtkWidget *w, GdkRectangle *a, gpointer u) {
  (void)w; (void)a; (void)u;
  static int last_h, last_w;
  if (frame_h() == last_h && W == last_w) return;
  last_h = frame_h(); last_w = W;
  pass_clicks();
  gtk_widget_queue_draw(win);
}
/* the WM copies the input shape to its frame only when it changes after the window is managed */
static gboolean shape_again(gpointer u) { (void)u; gtk_widget_input_shape_combine_region(win, NULL); pass_clicks(); return G_SOURCE_REMOVE; }
static gboolean on_mapped(GtkWidget *w, GdkEvent *e, gpointer u) { (void)w; (void)e; (void)u; g_timeout_add(300, shape_again, NULL); return FALSE; }
static gboolean draw_bg(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)u;
  int ww = gtk_widget_get_allocated_width(w), hh = frame_h();
  clear(cr);
  if (editing) {
    md_set_rgb(cr, cfg.bg, 0.94);
    cairo_rectangle(cr, NP - 6, NP + 20, ww - 2 * NP + 12, hh - 2 * NP - 14); cairo_fill(cr);
  }
  /* module 04: corner markers + numbered header + dotted rule */
  double x = NP, y = NP, cw = ww - 2 * NP;
  corners(cr, x - 8, y - 8, cw + 16, hh - 2 * NP + 16, 5, editing ? cfg.sec : cfg.inactive, 1);
  text(cr, x, y, MONO, 7.5, W_N, cfg.dim, 1, "04", AL_L, 0);
  text_sp(cr, x + 20, y, MONO, 7.5, W_M, cfg.support, 1, "NOTES", AL_L, 1.0);
  text(cr, x + cw, y, MONO, 7.5, W_N, cfg.sec, 1, editing ? "EDITING · ESC" : buffer_empty() ? "EMPTY" : "INBOX.MD", AL_R, 0);
  dotted(cr, x, y + 16, cw, cfg.border);
  return FALSE;
}

static gboolean draw_placeholder(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)w; (void)u;
  if (!buffer_empty() || editing) return FALSE;
  text(cr, NP, NP + 29, MONO, cfg.fs_small, W_N, cfg.dim, 1, "+ note", AL_L, 0);
  return FALSE;
}

static void set_editing(gboolean e) {
  if (e == editing) return;
  editing = e;
  gtk_widget_queue_draw(win);
  if (!e) save_now(NULL);
}
static gboolean on_focus_in(GtkWidget *w, GdkEvent *e, gpointer u) { (void)w; (void)e; (void)u; set_editing(TRUE); return FALSE; }
static gboolean on_focus_out(GtkWidget *w, GdkEvent *e, gpointer u) {
  (void)w; (void)e; (void)u;
  set_editing(FALSE);
  gtk_window_set_accept_focus(GTK_WINDOW(win), FALSE);   /* WM must not hand focus to the desktop note by itself */
  return FALSE;
}
/* Focus is accepted only after an explicit click on the note. */
static gboolean on_win_press(GtkWidget *w, GdkEventButton *e, gpointer u) {
  (void)u;
  if (w == win && e->y < NP + 18) { notes_toggle_popup(); return TRUE; }   /* header: larger editor */
  if (!gtk_window_get_accept_focus(GTK_WINDOW(win))) {
    gtk_window_set_accept_focus(GTK_WINDOW(win), TRUE);
    gtk_window_present_with_time(GTK_WINDOW(win), e->time);
    gtk_widget_grab_focus(view);
  }
  return FALSE;
}

static gboolean popup_focus_out(GtkWidget *w, GdkEvent *e, gpointer u) { (void)w; (void)e; (void)u; save_now(NULL); return FALSE; }
static gboolean popup_draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)u;
  int ww = gtk_widget_get_allocated_width(w), hh = gtk_widget_get_allocated_height(w);
  cairo_save(cr);
  clear(cr);
  fill(cr, 3, 3, ww - 6, hh - 6, cfg.bg, 1);
  box(cr, 3, 3, ww - 6, hh - 6, cfg.border, 1);
  corners(cr, 1, 1, ww - 2, hh - 2, 6, cfg.support, 1);
  text(cr, 16, 12, MONO, 7.5, W_N, cfg.dim, 1, "04", AL_L, 0);
  text_sp(cr, 36, 12, MONO, 7.5, W_M, cfg.support, 1, "NOTES · INBOX.MD", AL_L, 1.0);
  text(cr, ww - 16, 12, MONO, 7.5, W_N, cfg.sec, 1, "CTRL+S SAVE · ESC CLOSE", AL_R, 0);
  dotted(cr, 16, 30, ww - 32, cfg.border);
  cairo_restore(cr);
  return FALSE;
}

void notes_toggle_popup(void) {
  if (!popup) {
    popup = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_set_name(popup, "monodesk-notes-popup");
    gtk_window_set_title(GTK_WINDOW(popup), "Notes");
    gtk_window_set_decorated(GTK_WINDOW(popup), FALSE);
    gtk_window_set_type_hint(GTK_WINDOW(popup), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(popup), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(popup), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(popup), TRUE);
    GdkVisual *v = gdk_screen_get_rgba_visual(gtk_widget_get_screen(popup));
    if (v) gtk_widget_set_visual(popup, v);
    gtk_widget_set_app_paintable(popup, TRUE);
    GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    pview = make_view();
    gtk_widget_set_name(pview, "monodesk-notes-editor");
    gtk_container_add(GTK_CONTAINER(sc), pview);
    gtk_widget_set_margin_top(sc, 38);
    gtk_widget_set_margin_start(sc, 16); gtk_widget_set_margin_end(sc, 10); gtk_widget_set_margin_bottom(sc, 14);
    gtk_container_add(GTK_CONTAINER(popup), sc);
    g_signal_connect(popup, "draw", G_CALLBACK(popup_draw), NULL);
    g_signal_connect(popup, "key-press-event", G_CALLBACK(on_key), NULL);
    g_signal_connect(popup, "focus-out-event", G_CALLBACK(popup_focus_out), NULL);
    g_signal_connect(popup, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    gtk_widget_show_all(sc);
  }
  if (gtk_widget_get_visible(popup)) { save_now(NULL); gtk_widget_hide(popup); return; }
  GdkRectangle s = md_screen();
  int pw = MAX(W + 260, 580), ph = MIN(560, s.height - 200);
  gtk_window_set_default_size(GTK_WINDOW(popup), pw, ph);
  gtk_window_resize(GTK_WINDOW(popup), pw, ph);
  gtk_window_move(GTK_WINDOW(popup), s.x + s.width - (int)(28 * cfg.scale) - pw, s.y + cfg.panel_height + 22);
  gtk_widget_show(popup);
  guint32 t = gdk_x11_get_server_time(gtk_widget_get_window(popup));
  gtk_window_present_with_time(GTK_WINDOW(popup), t);
  gtk_widget_grab_focus(pview);
  GtkTextIter end;
  gtk_text_buffer_get_end_iter(buf, &end);
  gtk_text_buffer_place_cursor(buf, &end);
  gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(pview), &end, 0, FALSE, 0, 0);
}

/* ------------------------------------------------------------------ styling */
#define hex md_hex

void notes_restyle(void) {
  if (!buf) return;
  char *text = hex(cfg.icon), *emph = hex(cfg.emph), *sel = hex(cfg.border), *dim = hex(cfg.inactive), *sec = hex(cfg.secondary);
  char *data = g_strdup_printf(
    "#monodesk-notes textview, #monodesk-notes textview text, #monodesk-notes-editor, #monodesk-notes-editor text,"
    "#monodesk-notes scrolledwindow, #monodesk-notes-popup scrolledwindow { background: transparent; background-color: transparent; }"
    "#monodesk-notes textview text, #monodesk-notes-editor text { color: %s; caret-color: %s; font-family: '%s'; font-size: %.1fpt; }"
    "#monodesk-notes-editor text { font-size: %.1fpt; }"
    "textview text selection { background-color: %s; color: %s; }"
    "#monodesk-notes scrollbar, #monodesk-notes-popup scrollbar { background: transparent; border: none; }"
    "#monodesk-notes scrollbar slider, #monodesk-notes-popup scrollbar slider { min-width: 2px; background-color: %s; border: none; border-radius: 0; }",
    text, emph, cfg.font_sans, cfg.fs_body, cfg.fs_body + 0.5, sel, emph, sel);
  gtk_css_provider_load_from_data(css, data, -1, NULL);
  g_free(data);
  GtkTextTagTable *tt = gtk_text_buffer_get_tag_table(buf);
  GtkTextTag *t;
  if ((t = gtk_text_tag_table_lookup(tt, "box"))) g_object_set(t, "family", cfg.font_mono, "foreground", sec, NULL);
  if ((t = gtk_text_tag_table_lookup(tt, "done"))) g_object_set(t, "foreground", dim, "strikethrough", TRUE, NULL);
  if ((t = gtk_text_tag_table_lookup(tt, "head"))) g_object_set(t, "foreground", emph, "weight", PANGO_WEIGHT_SEMIBOLD, NULL);
  if ((t = gtk_text_tag_table_lookup(tt, "dim"))) g_object_set(t, "foreground", sec, NULL);
  g_free(text); g_free(emph); g_free(sel); g_free(dim); g_free(sec);
}

/* ------------------------------------------------------------------ lifecycle */
static void watch_file(void) {
  if (mon) { g_object_unref(mon); mon = NULL; }
  GFile *f = g_file_new_for_path(cfg.notes_path);
  mon = g_file_monitor_file(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
  if (mon) g_signal_connect(mon, "changed", G_CALLBACK(on_file), NULL);
  g_object_unref(f);
}

void notes_layout(void) {
  static char path[512];
  if (strcmp(path, cfg.notes_path)) {   /* (re)load when the configured path changes */
    if (path[0]) save_now(NULL);
    g_strlcpy(path, cfg.notes_path, sizeof path);
    known_mtime = -1;
    load_file();
    watch_file();
  }
  GdkRectangle s = md_screen(), p = md_protected();
  W = MIN(cfg.notes_w, MAX(180, s.x + s.width - (p.x + p.width) - 80)) + 2 * NP;
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), cfg.notes_h);
  int H = NP + 21 + MAX(NOTE_MIN, cfg.notes_h) + NP + 2, cw, ch;
  gtk_widget_get_size_request(win, &cw, &ch);
  if (cw != W || ch != H) {
    gboolean vis = gtk_widget_get_visible(win);
    if (vis) gtk_widget_hide(win);
    gtk_widget_set_size_request(win, W, H);
    gtk_window_resize(GTK_WINDOW(win), W, H);
    if (vis) gtk_widget_show(win);
  }
  gtk_window_move(GTK_WINDOW(win), s.x + s.width - (int)(40 * cfg.scale) - W + NP, s.y + (int)((cfg.panel_height + 34) * cfg.scale) - NP);
}

void notes_set_active(gboolean on) {
  if (on == active) return;
  active = on;
  if (on) gtk_widget_show_all(win);
  else { save_now(NULL); gtk_widget_hide(win); }
}

static void on_shutdown(GApplication *a, gpointer u) { (void)a; (void)u; save_now(NULL); }

void notes_init(void) {
  buf = gtk_text_buffer_new(NULL);
  gtk_text_buffer_create_tag(buf, "box", NULL);
  gtk_text_buffer_create_tag(buf, "done", NULL);
  gtk_text_buffer_create_tag(buf, "head", NULL);
  gtk_text_buffer_create_tag(buf, "dim", NULL);
  g_signal_connect(buf, "changed", G_CALLBACK(on_changed), NULL);
  css = gtk_css_provider_new();
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 10);
  notes_restyle();

  win = md_desktop_window("monodesk-notes", FALSE);
  gtk_widget_add_events(win, GDK_BUTTON_PRESS_MASK | GDK_STRUCTURE_MASK);
  g_signal_connect(win, "map-event", G_CALLBACK(on_mapped), NULL);
  g_signal_connect(win, "button-press-event", G_CALLBACK(on_win_press), NULL);
  scroll = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), NOTE_MIN);
  gtk_widget_set_valign(scroll, GTK_ALIGN_START);
  g_signal_connect_after(scroll, "size-allocate", G_CALLBACK(on_scroll_alloc), NULL);
  view = make_view();
  gtk_container_add(GTK_CONTAINER(scroll), view);
  gtk_widget_set_margin_start(scroll, NP);
  gtk_widget_set_margin_end(scroll, NP - 4);
  gtk_widget_set_margin_top(scroll, NP + 21);
  gtk_widget_set_margin_bottom(scroll, NP + 2);
  gtk_container_add(GTK_CONTAINER(win), scroll);
  g_signal_connect(win, "draw", G_CALLBACK(draw_bg), NULL);
  g_signal_connect_after(win, "draw", G_CALLBACK(draw_placeholder), NULL);
  g_signal_connect(view, "button-press-event", G_CALLBACK(on_win_press), NULL);   /* runs before the view's own handler */
  g_signal_connect(view, "focus-in-event", G_CALLBACK(on_focus_in), NULL);
  g_signal_connect(view, "focus-out-event", G_CALLBACK(on_focus_out), NULL);
  g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
  g_signal_connect(md_app, "shutdown", G_CALLBACK(on_shutdown), NULL);
}
