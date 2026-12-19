/* monodesk — clipboard history (Super+V).
 * Event-driven (GtkClipboard::owner-change, i.e. XFixes selection events); text only; kept in memory
 * only, never written to disk. Entries marked by password managers (x-kde-passwordManagerHint, used by
 * KeePassXC and others) or that look like secrets are skipped. Bounded by [clipboard] max_entries. */
#include "md.h"
#include <gdk/gdkx.h>
#include <string.h>

static GtkClipboard *cb;
static GQueue hist = G_QUEUE_INIT;
static GtkWidget *pop, *entry, *list;
static gboolean self_set;

static int max_entries(void) { return cfg.clip_max > 0 ? cfg.clip_max : 40; }

static gboolean looks_secret(const char *t) {
  size_t n = strlen(t);
  if (n < 16 || n > 200 || strchr(t, ' ') || strchr(t, '\n')) return FALSE;
  /* single long token with mixed classes (API keys, tokens) */
  int lo = 0, up = 0, dg = 0, sy = 0;
  for (const char *p = t; *p; p++) {
    if (g_ascii_islower(*p)) lo = 1; else if (g_ascii_isupper(*p)) up = 1;
    else if (g_ascii_isdigit(*p)) dg = 1; else sy = 1;
  }
  if (g_str_has_prefix(t, "sk-") || g_str_has_prefix(t, "ghp_") || g_str_has_prefix(t, "xox") || g_str_has_prefix(t, "AKIA")) return TRUE;
  return lo + up + dg + sy >= 3 && n >= 24 && !g_str_has_prefix(t, "http");
}

static void got_text(GtkClipboard *c, const char *text, gpointer u) {
  (void)c; (void)u;
  if (!text || !*text || strlen(text) > 64 * 1024 || !g_utf8_validate(text, -1, NULL)) return;
  if (cfg.clip_skip_secrets && looks_secret(text)) return;
  for (GList *l = hist.head; l; l = l->next)
    if (!strcmp(l->data, text)) { g_free(l->data); g_queue_delete_link(&hist, l); break; }
  g_queue_push_head(&hist, g_strdup(text));
  while ((int)hist.length > max_entries()) g_free(g_queue_pop_tail(&hist));
}

static void got_targets(GtkClipboard *c, GdkAtom *targets, gint n, gpointer u) {
  (void)u;
  for (int i = 0; i < n; i++) {
    char *name = gdk_atom_name(targets[i]);
    gboolean secret = strstr(name, "passwordManagerHint") || strstr(name, "x-kde-passwordManager");
    g_free(name);
    if (secret) return;   /* password managers mark secrets; never record them */
  }
  if (gtk_targets_include_text(targets, n)) gtk_clipboard_request_text(c, got_text, NULL);
}

static void on_owner_change(GtkClipboard *c, GdkEvent *e, gpointer u) {
  (void)e; (void)u;
  if (self_set) { self_set = FALSE; return; }
  if (!cfg.clip_on) return;
  gtk_clipboard_request_targets(c, got_targets, NULL);
}

/* ------------------------------------------------------------------ picker */
static void hide_pop(void) { if (pop) gtk_widget_hide(pop); }

static void fill(void) {
  GList *ch = gtk_container_get_children(GTK_CONTAINER(list));
  for (GList *l = ch; l; l = l->next) gtk_widget_destroy(l->data);
  g_list_free(ch);
  const char *q = gtk_entry_get_text(GTK_ENTRY(entry));
  char *ql = g_utf8_casefold(q, -1);
  int shown = 0;
  for (GList *l = hist.head; l; l = l->next) {
    char *fold = g_utf8_casefold(l->data, -1);
    gboolean m = !*ql || strstr(fold, ql);
    g_free(fold);
    if (!m) continue;
    char *one = g_strdup(l->data);
    for (char *p = one; *p; p++) if (*p == '\n' || *p == '\t') *p = ' ';
    GtkWidget *lab = gtk_label_new(g_strstrip(one));
    g_free(one);
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    gtk_label_set_ellipsize(GTK_LABEL(lab), PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(lab), TRUE);
    GtkWidget *row = gtk_list_box_row_new();
    gtk_container_add(GTK_CONTAINER(row), lab);
    g_object_set_data(G_OBJECT(row), "text", l->data);
    gtk_list_box_insert(GTK_LIST_BOX(list), row, -1);
    if (++shown >= 12) break;
  }
  if (!shown) {
    GtkWidget *lab = gtk_label_new(hist.length ? "no matches" : "clipboard history is empty");
    gtk_widget_set_name(lab, "monodesk-clip-empty");
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    GtkWidget *row = gtk_list_box_row_new();
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_container_add(GTK_CONTAINER(row), lab);
    gtk_list_box_insert(GTK_LIST_BOX(list), row, -1);
  }
  g_free(ql);
  gtk_widget_show_all(list);
  GtkListBoxRow *first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0);
  if (first && g_object_get_data(G_OBJECT(first), "text")) gtk_list_box_select_row(GTK_LIST_BOX(list), first);
}

static void choose(GtkListBoxRow *row) {
  const char *t = row ? g_object_get_data(G_OBJECT(row), "text") : NULL;
  if (!t) return;
  char *copy = g_strdup(t);
  got_text(NULL, copy, NULL);      /* move to top */
  self_set = TRUE;
  gtk_clipboard_set_text(cb, copy, -1);
  gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_PRIMARY), copy, -1);
  g_free(copy);
  hide_pop();
}

static void on_activated(GtkListBox *b, GtkListBoxRow *r, gpointer u) { (void)b; (void)u; choose(r); }
static void on_search(GtkEditable *e, gpointer u) { (void)e; (void)u; fill(); }

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u) {
  (void)w; (void)u;
  if (e->keyval == GDK_KEY_Escape) { hide_pop(); return TRUE; }
  if (e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter) { choose(gtk_list_box_get_selected_row(GTK_LIST_BOX(list))); return TRUE; }
  if (e->keyval == GDK_KEY_Down || e->keyval == GDK_KEY_Up) {
    GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(list));
    int i = r ? gtk_list_box_row_get_index(r) : -1;
    GtkListBoxRow *n = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), i + (e->keyval == GDK_KEY_Down ? 1 : -1));
    if (n && g_object_get_data(G_OBJECT(n), "text")) gtk_list_box_select_row(GTK_LIST_BOX(list), n);
    return TRUE;
  }
  if ((e->state & GDK_CONTROL_MASK) && e->keyval == GDK_KEY_Delete) {   /* forget everything */
    while (hist.length) g_free(g_queue_pop_head(&hist));
    fill();
    return TRUE;
  }
  return FALSE;
}
static gboolean on_focus_out(GtkWidget *w, GdkEvent *e, gpointer u) { (void)w; (void)e; (void)u; hide_pop(); return FALSE; }

static gboolean draw_pop(GtkWidget *w, cairo_t *cr, gpointer u) {
  (void)u;
  int ww = gtk_widget_get_allocated_width(w), hh = gtk_widget_get_allocated_height(w);
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  md_set_rgb(cr, cfg.bg, 1.0); cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  md_set_rgb(cr, cfg.border, 1); cairo_set_line_width(cr, 1);
  cairo_rectangle(cr, 0.5, 0.5, ww - 1, hh - 1); cairo_stroke(cr);
  return FALSE;
}

void clip_toggle(void) {
  if (!pop) {
    pop = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_set_name(pop, "monodesk-clip");
    gtk_window_set_title(GTK_WINDOW(pop), "Clipboard");
    gtk_window_set_decorated(GTK_WINDOW(pop), FALSE);
    gtk_window_set_type_hint(GTK_WINDOW(pop), GDK_WINDOW_TYPE_HINT_DIALOG);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(pop), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(pop), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(pop), TRUE);
    GdkVisual *v = gdk_screen_get_rgba_visual(gtk_widget_get_screen(pop));
    if (v) gtk_widget_set_visual(pop, v);
    gtk_widget_set_app_paintable(pop, TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "search clipboard");
    list = gtk_list_box_new();
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), TRUE);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), list, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(pop), box);
    g_signal_connect(pop, "draw", G_CALLBACK(draw_pop), NULL);
    g_signal_connect(pop, "key-press-event", G_CALLBACK(on_key), NULL);
    g_signal_connect(pop, "focus-out-event", G_CALLBACK(on_focus_out), NULL);
    g_signal_connect(pop, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
    g_signal_connect(entry, "changed", G_CALLBACK(on_search), NULL);
    g_signal_connect(list, "row-activated", G_CALLBACK(on_activated), NULL);
    gtk_widget_show_all(box);
  }
  if (gtk_widget_get_visible(pop)) { hide_pop(); return; }
  gtk_entry_set_text(GTK_ENTRY(entry), "");
  fill();
  GdkRectangle s = md_screen();
  int w = 460;
  gtk_window_set_default_size(GTK_WINDOW(pop), w, -1);
  gtk_window_move(GTK_WINDOW(pop), s.x + (s.width - w) / 2, s.y + cfg.panel_height + 90);
  gtk_widget_show(pop);
  gtk_window_present_with_time(GTK_WINDOW(pop), gdk_x11_get_server_time(gtk_widget_get_window(pop)));
  gtk_widget_grab_focus(entry);
}

static GtkCssProvider *css;
void clip_restyle(void) {
  if (!css) return;
  char *bg = md_hex(cfg.surface), *bd = md_hex(cfg.active), *bf = md_hex(cfg.inactive), *tx = md_hex(cfg.text),
       *sp = md_hex(cfg.support), *hv = md_hex(cfg.surface2), *em = md_hex(cfg.emph);
  char *d = g_strdup_printf(
    "#monodesk-clip entry { background-color: %s; color: %s; border: 1px solid %s; border-radius: 0;"
    "  box-shadow: none; font-family: '%s'; font-size: %.1fpt; min-height: 28px; padding: 0 8px; caret-color: %s; }"
    "#monodesk-clip entry:focus { border-color: %s; }"
    "#monodesk-clip list { background: transparent; }"
    "#monodesk-clip row { padding: 6px 8px; border-radius: 0; background: transparent; color: %s;"
    "  font-family: '%s'; font-size: %.1fpt; outline: none; }"
    "#monodesk-clip row:selected, #monodesk-clip row:hover { background-color: %s; color: %s; }"
    "#monodesk-clip-empty { color: %s; }",
    bg, tx, bd, cfg.font_sans, cfg.fs_body, em, bf, sp, cfg.font_mono, cfg.fs_body - 1, hv, em, bf);
  gtk_css_provider_load_from_data(css, d, -1, NULL);
  g_free(d); g_free(bg); g_free(bd); g_free(bf); g_free(tx); g_free(sp); g_free(hv); g_free(em);
}

void clip_init(void) {
  css = gtk_css_provider_new();
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 10);
  clip_restyle();
  cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  g_signal_connect(cb, "owner-change", G_CALLBACK(on_owner_change), NULL);
}
