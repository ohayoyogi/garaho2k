/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-window.c - the browser window: chrome, keys, tabs, lists */
#include "config.h"
#include "kb-window.h"

#include <errno.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <webkit/webkit.h>

#include "kb-flash.h"
#include "kb-pages.h"
#include "kb-store.h"
#include "kb-site-ua.h"
#include "kb-softkeys.h"

#define KB_WORLD "keypad-browser"
#define BACK_EXIT_MS 2000
#define FLASH_MESSAGE_LIMIT 4096

/* An iPhone Safari user agent: WebKit is the same engine, so sites that
 * special-case it send markup we can render. */
#define DEFAULT_UA "Mozilla/5.0 (iPhone; CPU iPhone OS 17_5 like Mac OS X) AppleWebKit/605.1.15 " \
                   "(KHTML, like Gecko) Version/17.5 Mobile/15E148 Safari/604.1"

static const double zoom_steps[] = { 0.5, 0.67, 0.8, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0 };

typedef enum { MODE_LINK, MODE_POINTER } NavMode;

typedef enum {
  LIST_NONE,
  LIST_MENU,
  LIST_BOOKMARKS,
  LIST_HISTORY,
  LIST_TABS,
  LIST_DOWNLOADS,
  LIST_SELECT,
  LIST_INFO,
  LIST_SITE_UA,
} ListKind;

typedef enum {
  M_ADDRESS = 1, M_RELOAD, M_STOP, M_ADD_BOOKMARK, M_BOOKMARKS, M_HISTORY, M_TABS,
  M_NEW_TAB, M_CLOSE_TAB, M_POINTER, M_ZOOM_IN, M_ZOOM_OUT, M_ZOOM_RESET, M_IMAGES,
  M_SITE_UA, M_JAVASCRIPT, M_DOWNLOADS, M_INFO, M_TLS_CONTINUE, M_FORWARD, M_HOME, M_QUIT,
} MenuId;

typedef struct _KbTab KbTab;

struct _KbTab {
  KbWindow *win;
  WebKitWebView *view;
  WebKitUserContentManager *ucm;
  char *ua, *ua_guard, *decision_uri, *decision_method;
  gboolean post_warned;
  gboolean editing_top, editing_frame, multiline;
  char *current_tag;      /* tag of the highlighted element ("" for none) */
  gboolean nav_busy;      /* a navigation script is still running */
  /* the last TLS failure, for "Continue anyway" */
  GTlsCertificate *tls_cert;
  char *tls_uri;
  gboolean tls_accepted;  /* this page was loaded despite a certificate error */
  gboolean error_page;     /* showing one of our error pages */
  gboolean pending_error;  /* the next commit is an error page */
  /* a background tab (view == NULL) */
  WebKitWebViewSessionState *bg_state;
  char *bg_uri, *bg_title;
};

struct _KbWindow {
  GtkApplicationWindow parent;

  KbConfig *cfg;
  KbTestOptions test;

  WebKitWebContext *context;
  WebKitNetworkSession *session;
  WebKitSettings *settings;
  KbStore *bookmarks, *history, *site_ua;
  guint history_save_id;
  GPtrArray *downloads; /* WebKitDownload* */

  GtkWidget *main_stack;
  GtkWidget *tab_stack;
  GtkWidget *overlay, *cursor_area, *toast;
  GtkWidget *title_label, *sec_label, *tabs_label, *progress;
  GtkWidget *sk_bar, *sk_left, *sk_center, *sk_right;
  KbSoftkeys *softkeys;   /* the shell's soft-key bar, or NULL */

  GtkWidget *list_title, *listbox;
  ListKind list_kind;
  GArray *list_ids; /* int per row: MenuId, store index, tab index... */

  GtkWidget *entry, *suggest_box;
  GArray *suggest_urls_idx;
  GPtrArray *suggest_urls;

  GtkWidget *dlg_label, *dlg_entry;
  WebKitScriptDialog *dialog;

  GPtrArray *tabs; /* KbTab* */
  KbTab *cur;

  NavMode mode;
  double px, py;        /* pointer position in widget coordinates */
  int held_dx, held_dy;
  gint64 held_since, last_tick;
  guint pointer_timer;
  guint hover_timer;
  gboolean hover_link;
  double scroll_acc_x, scroll_acc_y;
  gboolean scroll_busy;

  double base_zoom, user_zoom;
  int view_w, view_h;

  guint toast_id;
  gint64 back_exit_armed;
  gint64 t_start;
  guint test_step;
  gboolean test_started, test_print_busy;
};

G_DEFINE_FINAL_TYPE (KbWindow, kb_window, GTK_TYPE_APPLICATION_WINDOW)

static void update_chrome (KbWindow *win);
static void update_softkeys (KbWindow *win);
static KbTab *tab_new (KbWindow *win, const char *uri);
static void tab_select (KbWindow *win, KbTab *tab);
static void tab_close (KbWindow *win, KbTab *tab);
static void show_browse (KbWindow *win);
static void show_list (KbWindow *win, ListKind kind);
static void show_address (KbWindow *win);
static void pointer_stop (KbWindow *win);

/* ---------------------------------------------------------------- utils */

static char *
key_label (KbWindow *win, KbAction a)
{
  return kb_keymap_label_for (win->cfg->keymap, a);
}

static void
toast (KbWindow *win, const char *text);

static gboolean
toast_hide (gpointer data)
{
  KbWindow *win = data;
  gtk_widget_set_visible (win->toast, FALSE);
  win->toast_id = 0;
  return G_SOURCE_REMOVE;
}

static void
toast_for (KbWindow *win, const char *text, guint ms)
{
  gtk_label_set_text (GTK_LABEL (win->toast), text);
  gtk_widget_set_visible (win->toast, TRUE);
  if (win->toast_id)
    g_source_remove (win->toast_id);
  win->toast_id = g_timeout_add (ms, toast_hide, win);
}

static void
toast (KbWindow *win, const char *text)
{
  toast_for (win, text, 2000);
}

static void
toast_long (KbWindow *win, const char *text)
{
  toast_for (win, text, 5000);
}

static char *
state_path (void)
{
  return g_build_filename (g_get_user_state_dir (), "keypad-browser", "state.ini", NULL);
}

static void
save_state (KbWindow *win)
{
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autofree char *p = state_path ();
  g_autofree char *dir = g_path_get_dirname (p);

  g_key_file_set_double (kf, "state", "zoom", win->user_zoom);
  g_key_file_set_boolean (kf, "state", "load-images", webkit_settings_get_auto_load_images (win->settings));
  g_key_file_set_boolean (kf, "state", "javascript", webkit_settings_get_enable_javascript (win->settings));
  g_mkdir_with_parents (dir, 0700);
  g_key_file_save_to_file (kf, p, NULL);
}

static void
load_state (KbWindow *win)
{
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autofree char *p = state_path ();

  win->user_zoom = 1.0;
  if (!g_key_file_load_from_file (kf, p, G_KEY_FILE_NONE, NULL))
    return;
  if (g_key_file_has_key (kf, "state", "zoom", NULL)) {
    double z = g_key_file_get_double (kf, "state", "zoom", NULL);
    if (z >= zoom_steps[0] && z <= zoom_steps[G_N_ELEMENTS (zoom_steps) - 1])
      win->user_zoom = z;
  }
  if (g_key_file_has_key (kf, "state", "load-images", NULL))
    webkit_settings_set_auto_load_images (win->settings, g_key_file_get_boolean (kf, "state", "load-images", NULL));
  if (g_key_file_has_key (kf, "state", "javascript", NULL))
    webkit_settings_set_enable_javascript (win->settings, g_key_file_get_boolean (kf, "state", "javascript", NULL));
}

static gboolean
save_history_cb (gpointer data)
{
  KbWindow *win = data;
  g_autoptr (GError) e = NULL;
  win->history_save_id = 0;
  if (!kb_store_save (win->history, &e))
    g_warning ("history: %s", e->message);
  return G_SOURCE_REMOVE;
}

static void
save_history_later (KbWindow *win)
{
  /* Batch writes: flash storage on phones is slow and wears out. */
  if (!win->history_save_id)
    win->history_save_id = g_timeout_add_seconds (5, save_history_cb, win);
}

static void
save_bookmarks (KbWindow *win)
{
  g_autoptr (GError) e = NULL;
  if (!kb_store_save (win->bookmarks, &e))
    toast (win, e->message);
}

static gboolean
is_web_uri (const char *uri)
{
  return uri && (g_str_has_prefix (uri, "http://") || g_str_has_prefix (uri, "https://"));
}

/* ------------------------------------------------------------ JavaScript */

typedef struct {
  KbWindow *win; /* strong reference */
  gboolean nav;
  gboolean print;
} JsCall;

static void
js_done (GObject *source, GAsyncResult *res, gpointer data)
{
  JsCall *c = data;
  g_autoptr (GError) e = NULL;
  JSCValue *v = webkit_web_view_evaluate_javascript_finish (WEBKIT_WEB_VIEW (source), res, &e);

  if (c->nav && c->win->tabs) {
    /* the tab may have been closed meanwhile: look it up by its view */
    for (guint i = 0; i < c->win->tabs->len; i++) {
      KbTab *t = g_ptr_array_index (c->win->tabs, i);
      if ((GObject *) t->view == source)
        t->nav_busy = FALSE;
    }
  }
  if (c->print)
    c->win->test_print_busy = FALSE;
  if (c->print && v) {
    g_autofree char *s = jsc_value_to_string (v);
    printf ("focus: %s\n", s ? s : "");
    fflush (stdout);
  } else if (c->print) {
    printf ("focus: (error: %s)\n", e ? e->message : "?");
    fflush (stdout);
  }
  g_clear_object (&v);
  g_object_unref (c->win);
  g_free (c);
}

static void
run_js_full (KbTab *tab, const char *script, gboolean nav, gboolean print)
{
  JsCall *c;
  if (!tab)
    return;
  if (nav) {
    if (tab->nav_busy)
      return; /* drop key repeats while the page is busy */
    tab->nav_busy = TRUE;
  }
  c = g_new0 (JsCall, 1);
  c->win = g_object_ref (tab->win);
  c->nav = nav;
  c->print = print;
  webkit_web_view_evaluate_javascript (tab->view, script, -1, KB_WORLD, NULL, NULL, js_done, c);
}

static void
run_js (KbTab *tab, const char *script)
{
  run_js_full (tab, script, FALSE, FALSE);
}

static void
nav_js (KbTab *tab, const char *script)
{
  run_js_full (tab, script, TRUE, FALSE);
}

/* ------------------------------------------------------------------ zoom */

static void
apply_zoom (KbWindow *win)
{
  double z = win->base_zoom * win->user_zoom;
  for (guint i = 0; i < win->tabs->len; i++) {
    KbTab *t = g_ptr_array_index (win->tabs, i);
    if (t->view && fabs (webkit_web_view_get_zoom_level (t->view) - z) > 0.001)
      webkit_web_view_set_zoom_level (t->view, z);
  }
}

static void
zoom_step (KbWindow *win, int dir)
{
  int n = G_N_ELEMENTS (zoom_steps), best = 4;
  double bd = 1e9;
  g_autofree char *t = NULL;

  for (int i = 0; i < n; i++)
    if (fabs (zoom_steps[i] - win->user_zoom) < bd) {
      bd = fabs (zoom_steps[i] - win->user_zoom);
      best = i;
    }
  if (dir == 0)
    best = 4;
  else
    best = CLAMP (best + dir, 0, n - 1);
  win->user_zoom = zoom_steps[best];
  apply_zoom (win);
  save_state (win);
  t = g_strdup_printf (_("Zoom %d%%"), (int) lround (win->user_zoom * 100));
  toast (win, t);
}

static void
cursor_resize (GtkDrawingArea *area, int w, int h, gpointer data)
{
  KbWindow *win = data;
  win->view_w = w;
  win->view_h = h;
  /* Lay pages out at viewport-width CSS px, like a phone browser with a
   * "width=device-width" viewport. */
  if (win->cfg->viewport_width > 0 && w > 0)
    win->base_zoom = CLAMP ((double) w / win->cfg->viewport_width, 0.25, 4.0);
  else
    win->base_zoom = 1.0;
  win->px = CLAMP (win->px, 0, MAX (0, w - 1));
  win->py = CLAMP (win->py, 0, MAX (0, h - 1));
  apply_zoom (win);
}

/* --------------------------------------------------------- pointer mode */

static void
cursor_draw (GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
  KbWindow *win = data;
  double s = 1.0;

  if (win->mode != MODE_POINTER)
    return;
  cairo_translate (cr, floor (win->px) + 0.5, floor (win->py) + 0.5);
  cairo_scale (cr, s, s);
  /* a plain arrow */
  cairo_move_to (cr, 0, 0);
  cairo_line_to (cr, 0, 14);
  cairo_line_to (cr, 3.5, 10.5);
  cairo_line_to (cr, 6, 16);
  cairo_line_to (cr, 8, 15);
  cairo_line_to (cr, 5.5, 9.5);
  cairo_line_to (cr, 10, 9.5);
  cairo_close_path (cr);
  if (win->hover_link)
    cairo_set_source_rgb (cr, 0.10, 0.34, 0.77);
  else
    cairo_set_source_rgb (cr, 1, 1, 1);
  cairo_fill_preserve (cr);
  cairo_set_line_width (cr, 1.2);
  cairo_set_source_rgb (cr, 0, 0, 0);
  cairo_stroke (cr);
}

static void
hover_done (GObject *source, GAsyncResult *res, gpointer data)
{
  KbWindow *win = data;
  JSCValue *v = webkit_web_view_evaluate_javascript_finish (WEBKIT_WEB_VIEW (source), res, NULL);
  gboolean link = FALSE;
  if (v) {
    g_autofree char *s = jsc_value_to_string (v);
    link = s && *s && strcmp (s, "undefined") != 0;
    g_object_unref (v);
  }
  if (link != win->hover_link) {
    win->hover_link = link;
    gtk_widget_queue_draw (win->cursor_area);
  }
  g_object_unref (win);
}

static gboolean
hover_cb (gpointer data)
{
  KbWindow *win = data;
  double z = win->base_zoom * win->user_zoom;
  g_autofree char *js = NULL;
  char bx[G_ASCII_DTOSTR_BUF_SIZE], by[G_ASCII_DTOSTR_BUF_SIZE];

  win->hover_timer = 0;
  if (!win->cur || win->mode != MODE_POINTER)
    return G_SOURCE_REMOVE;
  g_ascii_dtostr (bx, sizeof bx, win->px / z);
  g_ascii_dtostr (by, sizeof by, win->py / z);
  js = g_strdup_printf ("typeof KbNav!=='undefined'?KbNav.hoverAt(%s,%s):''", bx, by);
  webkit_web_view_evaluate_javascript (win->cur->view, js, -1, KB_WORLD, NULL, NULL, hover_done, g_object_ref (win));
  return G_SOURCE_REMOVE;
}

static void
hover_later (KbWindow *win)
{
  if (win->hover_timer)
    g_source_remove (win->hover_timer);
  win->hover_timer = g_timeout_add (120, hover_cb, win);
}

static void
scroll_done (GObject *source, GAsyncResult *res, gpointer data)
{
  KbWindow *win = data;
  JSCValue *v = webkit_web_view_evaluate_javascript_finish (WEBKIT_WEB_VIEW (source), res, NULL);
  g_clear_object (&v);
  win->scroll_busy = FALSE;
  g_object_unref (win);
}

static void
flush_scroll (KbWindow *win)
{
  double z = win->base_zoom * win->user_zoom;
  int dx = (int) (win->scroll_acc_x / z), dy = (int) (win->scroll_acc_y / z);
  g_autofree char *js = NULL;

  if (win->scroll_busy || !win->cur || (dx == 0 && dy == 0))
    return;
  win->scroll_acc_x -= dx * z;
  win->scroll_acc_y -= dy * z;
  win->scroll_busy = TRUE;
  js = g_strdup_printf ("typeof KbNav!=='undefined'?KbNav.scrollRaw(%d,%d):scrollBy(%d,%d)", dx, dy, dx, dy);
  webkit_web_view_evaluate_javascript (win->cur->view, js, -1, KB_WORLD, NULL, NULL, scroll_done, g_object_ref (win));
}

static gboolean
pointer_tick (gpointer data)
{
  KbWindow *win = data;
  gint64 now = g_get_monotonic_time ();
  double dt = (now - win->last_tick) / 1e6;
  double held = (now - win->held_since) / 1e6;
  double v = MIN (win->cfg->pointer_max_speed, win->cfg->pointer_speed + win->cfg->pointer_accel * held);
  double nx, ny;

  win->last_tick = now;
  if (!win->held_dx && !win->held_dy) {
    win->pointer_timer = 0;
    return G_SOURCE_REMOVE;
  }
  dt = MIN (dt, 0.1);
  nx = win->px + win->held_dx * v * dt;
  ny = win->py + win->held_dy * v * dt;
  /* At an edge the page scrolls instead. */
  if (nx < 0) { win->scroll_acc_x += nx; nx = 0; }
  if (ny < 0) { win->scroll_acc_y += ny; ny = 0; }
  if (nx > win->view_w - 1) { win->scroll_acc_x += nx - (win->view_w - 1); nx = win->view_w - 1; }
  if (ny > win->view_h - 1) { win->scroll_acc_y += ny - (win->view_h - 1); ny = win->view_h - 1; }
  win->px = nx;
  win->py = ny;
  flush_scroll (win);
  gtk_widget_queue_draw (win->cursor_area);
  hover_later (win);
  return G_SOURCE_CONTINUE;
}

static void
pointer_press (KbWindow *win, int dx, int dy)
{
  if (dx)
    win->held_dx = dx;
  if (dy)
    win->held_dy = dy;
  if (!win->pointer_timer) {
    win->held_since = win->last_tick = g_get_monotonic_time ();
    /* the first press moves a little at once, so a tap is a fine step */
    win->px = CLAMP (win->px + dx * 3, 0, MAX (0, win->view_w - 1));
    win->py = CLAMP (win->py + dy * 3, 0, MAX (0, win->view_h - 1));
    gtk_widget_queue_draw (win->cursor_area);
    win->pointer_timer = g_timeout_add (16, pointer_tick, win);
  }
}

static void
pointer_release (KbWindow *win, int dx, int dy)
{
  if (dx && win->held_dx == dx)
    win->held_dx = 0;
  if (dy && win->held_dy == dy)
    win->held_dy = 0;
  if (!win->held_dx && !win->held_dy)
    win->held_since = g_get_monotonic_time ();
}

static void
pointer_stop (KbWindow *win)
{
  win->held_dx = win->held_dy = 0;
  if (win->pointer_timer) {
    g_source_remove (win->pointer_timer);
    win->pointer_timer = 0;
  }
}

static void
pointer_click (KbWindow *win)
{
  double z = win->base_zoom * win->user_zoom;
  char bx[G_ASCII_DTOSTR_BUF_SIZE], by[G_ASCII_DTOSTR_BUF_SIZE];
  g_autofree char *js = NULL;

  g_ascii_dtostr (bx, sizeof bx, win->px / z);
  g_ascii_dtostr (by, sizeof by, win->py / z);
  js = g_strdup_printf ("typeof KbNav!=='undefined'&&KbNav.clickAt(%s,%s)", bx, by);
  run_js (win->cur, js);
}

/* A touch sensor or a mouse already points at things; the D-pad pointer
 * would only fight it, so pointer mode is offered only without one. */
static gboolean
has_real_pointer (KbWindow *win)
{
  GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (GTK_WIDGET (win)));
  return seat && (gdk_seat_get_capabilities (seat) &
                  (GDK_SEAT_CAPABILITY_POINTER | GDK_SEAT_CAPABILITY_TOUCH));
}

static void
set_mode (KbWindow *win, NavMode mode)
{
  if (mode == MODE_POINTER && has_real_pointer (win)) {
    toast (win, _("Touch works here, so pointer mode is off."));
    return;
  }
  win->mode = mode;
  pointer_stop (win);
  if (mode == MODE_POINTER) {
    if (win->px <= 0 && win->py <= 0) {
      win->px = win->view_w / 2.0;
      win->py = win->view_h / 3.0;
    }
    {
      g_autofree char *k = key_label (win, KB_ACTION_POINTER_TOGGLE);
      g_autofree char *t = g_strdup_printf (_("Pointer mode: move with the arrow keys, Select clicks, %s returns to links."),
                                            k ? k : "*");
      toast_long (win, t);
    }
  } else {
    toast (win, _("Link mode"));
  }
  gtk_widget_queue_draw (win->cursor_area);
  update_softkeys (win);
}

static void
real_pointer_motion (GtkEventControllerMotion *c, double x, double y, gpointer data)
{
  KbWindow *win = data;
  /* A touchpad or mouse moved: follow it so that switching back to the
   * D-pad continues from the same spot. */
  if (fabs (x - win->px) < 0.5 && fabs (y - win->py) < 0.5)
    return;
  /* The virtual cursor is not hidden: a touch sensor on the keypad may
   * report motion while keys are pressed, which made pointer mode look as
   * if it did nothing. Both cursors are at the same spot anyway. */
  win->px = x;
  win->py = y;
  if (win->mode == MODE_POINTER) {
    /* Touch and the D-pad pointer are exclusive: touching leaves pointer mode. */
    win->mode = MODE_LINK;
    pointer_stop (win);
    gtk_widget_queue_draw (win->cursor_area);
    update_softkeys (win);
  }
}

/* -------------------------------------------------------------- chrome */

static gboolean
tab_editing (KbTab *t)
{
  return t && (t->editing_top || t->editing_frame);
}

/* Label for what a lower soft key (F3/F4 style) does on this page. */
static const char *
lower_key_label (KbWindow *win, guint keyval)
{
  switch (kb_keymap_lookup (win->cfg->keymap, keyval, 0)) {
  case KB_ACTION_PAGE_UP: return _("Pg up");
  case KB_ACTION_PAGE_DOWN: return _("Pg down");
  default: return "";
  }
}

static void
set_softkeys_full (KbWindow *win, const char *l, const char *c, const char *r, gboolean lower)
{
  gtk_label_set_text (GTK_LABEL (win->sk_left), l ? l : "");
  gtk_label_set_text (GTK_LABEL (win->sk_center), c ? c : "");
  gtk_label_set_text (GTK_LABEL (win->sk_right), r ? r : "");
  if (win->softkeys) {
    /* The shell's bar has no centre cell; it shows the two upper soft keys
     * and the two lower ones. */
    kb_softkeys_set_labels (win->softkeys, l, r,
                            lower ? lower_key_label (win, GDK_KEY_F3) : "",
                            lower ? lower_key_label (win, GDK_KEY_F4) : "");
  }
}

static void
set_softkeys (KbWindow *win, const char *l, const char *c, const char *r)
{
  const char *page = gtk_stack_get_visible_child_name (GTK_STACK (win->main_stack));
  gboolean lower = !g_strcmp0 (page, "list") ||
                   (!g_strcmp0 (page, "browse") && !tab_editing (win->cur));
  set_softkeys_full (win, l, c, r, lower);
}

static void
update_softkeys (KbWindow *win)
{
  const char *page = gtk_stack_get_visible_child_name (GTK_STACK (win->main_stack));

  if (!g_strcmp0 (page, "browse")) {
    KbTab *t = win->cur;
    const char *center = "";
    if (win->mode == MODE_POINTER)
      center = _("Click");
    else if (t && t->current_tag && *t->current_tag)
      center = !strcmp (t->current_tag, "edit") ? _("Edit") : _("Select");
    if (tab_editing (t))
      set_softkeys (win, _("Menu"), "", _("Done"));
    else
      set_softkeys (win, _("Menu"), center, _("Back"));
  } else if (!g_strcmp0 (page, "address")) {
    set_softkeys (win, _("Clear"), _("Go"), _("Cancel"));
  } else if (!g_strcmp0 (page, "dialog")) {
    gboolean alert = win->dialog &&
      webkit_script_dialog_get_dialog_type (win->dialog) == WEBKIT_SCRIPT_DIALOG_ALERT;
    set_softkeys (win, alert ? "" : _("Cancel"), _("OK"), alert ? _("OK") : _("Cancel"));
  } else if (!g_strcmp0 (page, "list")) {
    const char *l = "";
    const char *c = _("Select");
    switch (win->list_kind) {
    case LIST_BOOKMARKS:
    case LIST_HISTORY:
      l = _("Delete");
      c = _("Open");
      break;
    case LIST_TABS:
      l = _("Close");
      c = _("Open");
      break;
    case LIST_INFO:
    case LIST_DOWNLOADS:
      c = "";
      break;
    default:
      break;
    }
    set_softkeys (win, l, c, _("Back"));
  }
}

static void
update_chrome (KbWindow *win)
{
  KbTab *t = win->cur;
  const char *title, *uri;
  double p;
  gboolean loading;

  if (!t)
    return;
  title = webkit_web_view_get_title (t->view);
  uri = webkit_web_view_get_uri (t->view);
  if (!title || !*title)
    title = uri && !g_str_has_prefix (uri, "keypad:") ? uri : _("Start");
  gtk_label_set_text (GTK_LABEL (win->title_label), title);

  /* Security: nothing for a good https page; "!" when it is not private. */
  if (t->tls_accepted || (uri && g_str_has_prefix (uri, "http://"))) {
    gtk_label_set_text (GTK_LABEL (win->sec_label), "!");
    gtk_widget_set_visible (win->sec_label, TRUE);
  } else {
    gtk_widget_set_visible (win->sec_label, FALSE);
  }

  if (win->tabs->len > 1) {
    guint idx = 0;
    g_autofree char *s = NULL;
    g_ptr_array_find (win->tabs, t, &idx);
    s = g_strdup_printf ("%u/%u", idx + 1, win->tabs->len);
    gtk_label_set_text (GTK_LABEL (win->tabs_label), s);
    gtk_widget_set_visible (win->tabs_label, TRUE);
  } else {
    gtk_widget_set_visible (win->tabs_label, FALSE);
  }

  loading = webkit_web_view_is_loading (t->view);
  p = webkit_web_view_get_estimated_load_progress (t->view);
  gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (win->progress), loading ? MAX (p, 0.05) : 0.0);
  gtk_widget_set_opacity (win->progress, loading ? 1.0 : 0.0);
  update_softkeys (win);
}

/* --------------------------------------------------------------- tabs */

static const char *
tab_uri (KbTab *t)
{
  return t->view ? webkit_web_view_get_uri (t->view) : t->bg_uri;
}

static void
tab_free (KbTab *t)
{
  g_clear_pointer (&t->bg_state, webkit_web_view_session_state_unref);
  g_free (t->bg_uri);
  g_free (t->bg_title);
  g_free (t->ua);
  g_free (t->ua_guard);
  g_free (t->decision_uri);
  g_free (t->decision_method);
  g_clear_object (&t->tls_cert);
  g_free (t->tls_uri);
  g_free (t->current_tag);
  g_clear_object (&t->ucm);
  g_free (t);
}

static void
on_title (WebKitWebView *v, GParamSpec *ps, KbTab *t)
{
  KbWindow *win = t->win;
  const char *uri = webkit_web_view_get_uri (v);
  const char *title = webkit_web_view_get_title (v);

  if (t == win->cur)
    update_chrome (win);
  /* Late titles update the newest history entry. */
  if (!t->error_page && is_web_uri (uri) && title && *title && kb_store_length (win->history) > 0) {
    const KbEntry *e = kb_store_get (win->history, 0);
    if (!g_strcmp0 (e->url, uri) && g_strcmp0 (e->title, title)) {
      kb_store_add (win->history, uri, title, e->time, TRUE);
      save_history_later (win);
    }
  }
}

static void
on_progress (WebKitWebView *v, GParamSpec *ps, KbTab *t)
{
  if (t == t->win->cur)
    update_chrome (t->win);
}

static void run_next_test_action (KbWindow *win);

static gboolean
test_step_cb (gpointer data)
{
  KbWindow *win = data;
  if ((win->cur && win->cur->nav_busy) || win->test_print_busy) {
    g_timeout_add (250, test_step_cb, win);
    return G_SOURCE_REMOVE;
  }
  run_next_test_action (win);
  return G_SOURCE_REMOVE;
}

static const char *
ua_for_uri (KbWindow *win, const char *uri)
{
  const char *fallback = win->cfg->user_agent && *win->cfg->user_agent ? win->cfg->user_agent : DEFAULT_UA;
  return kb_site_ua_string (win->site_ua, uri, fallback);
}

static void
tab_set_ua (KbTab *t, const char *uri)
{
  const char *ua = ua_for_uri (t->win, uri);
  if (g_strcmp0 (t->ua, ua)) {
    g_free (t->ua);
    t->ua = g_strdup (ua);
  }
  webkit_settings_set_user_agent (webkit_web_view_get_settings (t->view), t->ua);
}

/* All browser-initiated URI loads and reloads set the UA before starting. */
static void
tab_load (KbTab *t, const char *uri, gboolean reload_page)
{
  g_autofree char *target = g_strdup (uri);
  g_clear_pointer (&t->ua_guard, g_free);
  g_clear_pointer (&t->decision_uri, g_free);
  g_clear_pointer (&t->decision_method, g_free);
  t->post_warned = FALSE;
  tab_set_ua (t, target);
  if (reload_page)
    webkit_web_view_reload (t->view);
  else
    webkit_web_view_load_uri (t->view, target);
}

static void
on_load_changed (WebKitWebView *v, WebKitLoadEvent ev, KbTab *t)
{
  KbWindow *win = t->win;
  const char *uri = webkit_web_view_get_uri (v);

  if (win->test.print_timing) {
    static const char *const names[] = { "started", "redirected", "committed", "finished" };
    printf ("timing: %s %.0f ms %s\n", names[ev], (g_get_monotonic_time () - win->t_start) / 1000.0, uri ? uri : "");
    fflush (stdout);
  }

  /* STARTED may still expose the previous URI after a policy decision. */
  if ((ev == WEBKIT_LOAD_REDIRECTED ||
       (ev == WEBKIT_LOAD_STARTED && (!t->decision_uri || !g_strcmp0 (uri, t->decision_uri)))) && uri) {
    if (t->ua_guard && g_strcmp0 (t->ua_guard, uri))
      g_clear_pointer (&t->ua_guard, g_free);
    if (g_strcmp0 (t->ua, ua_for_uri (win, uri))) {
      if (!g_strcmp0 (t->decision_uri, uri) &&
          !g_ascii_strcasecmp (t->decision_method ? t->decision_method : "", "POST")) {
        if (!t->post_warned) {
          g_warning ("site UA: keeping current UA for POST navigation");
          t->post_warned = TRUE;
        }
      } else if (g_strcmp0 (t->ua_guard, uri)) {
        g_autofree char *target = g_strdup (uri);
        tab_set_ua (t, target);
        g_free (t->ua_guard);
        t->ua_guard = g_strdup (target);
        webkit_web_view_stop_loading (v);
        webkit_web_view_load_uri (v, target);
        return;
      }
    }
  } else if (ev == WEBKIT_LOAD_FINISHED) {
    g_clear_pointer (&t->ua_guard, g_free);
  }

  if (ev == WEBKIT_LOAD_STARTED) {
    t->editing_top = t->editing_frame = t->multiline = FALSE;
    g_free (t->current_tag);
    t->current_tag = g_strdup ("");
    t->nav_busy = FALSE;
  } else if (ev == WEBKIT_LOAD_COMMITTED) {
    GTlsCertificate *cert = NULL;
    GTlsCertificateFlags errs = 0;
    t->error_page = t->pending_error;
    t->pending_error = FALSE;
    t->tls_accepted = FALSE;
    if (uri && g_str_has_prefix (uri, "https://") &&
        webkit_web_view_get_tls_info (v, &cert, &errs) && errs)
      t->tls_accepted = TRUE;
  } else if (ev == WEBKIT_LOAD_FINISHED) {
    if (!t->error_page && is_web_uri (uri)) {
      kb_store_add (win->history, uri, webkit_web_view_get_title (v), g_get_real_time () / G_USEC_PER_SEC, TRUE);
      save_history_later (win);
    }
    if (win->test.run_actions && !win->test_started) {
      win->test_started = TRUE;
      g_timeout_add (win->test.action_delay, test_step_cb, win);
    }
  }
  if (t == win->cur)
    update_chrome (win);
}

static gboolean
on_load_failed (WebKitWebView *v, WebKitLoadEvent ev, const char *uri, GError *error, KbTab *t)
{
  g_autofree char *rk = NULL;
  g_autofree char *html = NULL;

  if (g_error_matches (error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) ||
      g_error_matches (error, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE) ||
      g_error_matches (error, WEBKIT_MEDIA_ERROR, WEBKIT_MEDIA_ERROR_WILL_HANDLE_LOAD))
    return FALSE;
  rk = key_label (t->win, KB_ACTION_RELOAD);
  html = kb_page_error (uri, error, rk);
  t->pending_error = TRUE;
  webkit_web_view_load_alternate_html (v, html, uri, NULL);
  return TRUE;
}

static gboolean
on_tls_error (WebKitWebView *v, const char *uri, GTlsCertificate *cert,
              GTlsCertificateFlags errors, KbTab *t)
{
  g_autofree char *html = kb_page_tls_error (uri, errors);

  g_set_object (&t->tls_cert, cert);
  g_free (t->tls_uri);
  t->tls_uri = g_strdup (uri);
  t->pending_error = TRUE;
  webkit_web_view_load_alternate_html (v, html, uri, NULL);
  return TRUE;
}

static void
on_process_terminated (WebKitWebView *v, WebKitWebProcessTerminationReason reason, KbTab *t)
{
  g_autofree char *rk = key_label (t->win, KB_ACTION_RELOAD);
  g_autofree char *html = NULL;

  if (reason == WEBKIT_WEB_PROCESS_TERMINATED_BY_API)
    return;
  html = kb_page_crashed (webkit_web_view_get_uri (v), reason == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT, rk);
  t->pending_error = TRUE;
  webkit_web_view_load_alternate_html (v, html, webkit_web_view_get_uri (v), NULL);
}

static gboolean
on_decide_policy (WebKitWebView *v, WebKitPolicyDecision *d, WebKitPolicyDecisionType type, KbTab *t)
{
  if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action (WEBKIT_NAVIGATION_POLICY_DECISION (d));
    WebKitURIRequest *request = webkit_navigation_action_get_request (action);
    WebKitNavigationType nav = webkit_navigation_action_get_navigation_type (action);
    const char *uri = webkit_uri_request_get_uri (request);
    g_free (t->decision_uri);
    g_free (t->decision_method);
    t->decision_uri = g_strdup (uri);
    t->decision_method = g_strdup (webkit_uri_request_get_http_method (request));
    t->post_warned = FALSE;
    if ((nav == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED && webkit_navigation_action_is_user_gesture (action)) ||
        nav == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD)
      tab_set_ua (t, uri);
  }
  if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
    WebKitResponsePolicyDecision *r = WEBKIT_RESPONSE_POLICY_DECISION (d);
    if (webkit_response_policy_decision_is_main_frame_main_resource (r)) {
      WebKitURIResponse *response = webkit_response_policy_decision_get_response (r);
      gboolean supported = webkit_response_policy_decision_is_mime_type_supported (r);

      /* Policy conversion does not return a WebKitDownload. Remember the
       * response on its view so the destination handler can match it. */
      if (kb_flash_is_response (webkit_uri_response_get_uri (response),
                                webkit_uri_response_get_mime_type (response), supported)) {
        g_object_set_data_full (G_OBJECT (v), "kb-flash-response",
                                g_object_ref (response), g_object_unref);
        webkit_policy_decision_download (d);
        return TRUE;
      }
      g_object_set_data (G_OBJECT (v), "kb-flash-response", NULL);
      if (!supported) {
        webkit_policy_decision_download (d);
        return TRUE;
      }
    }
  }
  return FALSE;
}

typedef struct {
  KbWindow *win;
  KbTab *tab;
  gboolean close;
} TabIdle;

/* Tab switches replace the view, so they must not run inside a signal of
 * that view: do them from the main loop. */
static gboolean
tab_idle_cb (gpointer data)
{
  TabIdle *ti = data;
  KbWindow *win = ti->win;

  if (g_ptr_array_find (win->tabs, ti->tab, NULL)) {
    if (ti->close) {
      tab_close (win, ti->tab);
    } else {
      tab_select (win, ti->tab);
      show_browse (win);
    }
  }
  g_object_unref (win);
  g_free (ti);
  return G_SOURCE_REMOVE;
}

static void
tab_later (KbWindow *win, KbTab *t, gboolean close)
{
  TabIdle *ti = g_new0 (TabIdle, 1);
  ti->win = g_object_ref (win);
  ti->tab = t;
  ti->close = close;
  g_idle_add (tab_idle_cb, ti);
}

static GtkWidget *
on_create (WebKitWebView *v, WebKitNavigationAction *a, KbTab *t)
{
  KbWindow *win = t->win;
  WebKitURIRequest *req = webkit_navigation_action_get_request (a);
  const char *uri = webkit_uri_request_get_uri (req);

  /* window.open() and target=_blank open in a new tab (without a link back
   * to the opener, which lives in another tab's suspended state). */
  if (!uri || !*uri || g_str_has_prefix (uri, "about:"))
    return NULL;
  if (win->tabs->len >= win->cfg->max_tabs) {
    tab_load (t, uri, FALSE);
    toast (win, _("Too many tabs: opened here"));
    return NULL;
  }
  tab_later (win, tab_new (win, uri), FALSE);
  return NULL;
}

static void
on_close (WebKitWebView *v, KbTab *t)
{
  tab_later (t->win, t, TRUE);
}

static gboolean
on_permission (WebKitWebView *v, WebKitPermissionRequest *r, KbTab *t)
{
  /* No prompts on a keypad phone: deny location, notifications, camera... */
  webkit_permission_request_deny (r);
  return TRUE;
}

static gboolean
on_context_menu (WebKitWebView *v, WebKitContextMenu *m, WebKitHitTestResult *h, KbTab *t)
{
  return TRUE;
}

static void
dialog_show (KbWindow *win, WebKitScriptDialog *d)
{
  WebKitScriptDialogType type = webkit_script_dialog_get_dialog_type (d);
  const char *msg = webkit_script_dialog_get_message (d);

  win->dialog = webkit_script_dialog_ref (d);
  if (type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
    msg = _("Leave this page? Changes you made may not be saved.");
  gtk_label_set_text (GTK_LABEL (win->dlg_label), msg ? msg : "");
  gtk_widget_set_visible (win->dlg_entry, type == WEBKIT_SCRIPT_DIALOG_PROMPT);
  if (type == WEBKIT_SCRIPT_DIALOG_PROMPT)
    gtk_editable_set_text (GTK_EDITABLE (win->dlg_entry), webkit_script_dialog_prompt_get_default_text (d));
  pointer_stop (win);
  gtk_stack_set_visible_child_name (GTK_STACK (win->main_stack), "dialog");
  if (type == WEBKIT_SCRIPT_DIALOG_PROMPT)
    gtk_widget_grab_focus (win->dlg_entry);
  else
    gtk_widget_grab_focus (win->dlg_label);
  update_softkeys (win);
}

static void
dialog_finish (KbWindow *win, gboolean ok)
{
  WebKitScriptDialog *d = win->dialog;
  if (!d)
    return;
  win->dialog = NULL;
  switch (webkit_script_dialog_get_dialog_type (d)) {
  case WEBKIT_SCRIPT_DIALOG_CONFIRM:
  case WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM:
    webkit_script_dialog_confirm_set_confirmed (d, ok);
    break;
  case WEBKIT_SCRIPT_DIALOG_PROMPT:
    if (ok)
      webkit_script_dialog_prompt_set_text (d, gtk_editable_get_text (GTK_EDITABLE (win->dlg_entry)));
    break;
  default:
    break;
  }
  webkit_script_dialog_close (d);
  webkit_script_dialog_unref (d);
  show_browse (win);
}

static gboolean
on_script_dialog (WebKitWebView *v, WebKitScriptDialog *d, KbTab *t)
{
  KbWindow *win = t->win;
  if (win->dialog || t != win->cur)
    return FALSE; /* WebKit's own dialog as a fallback */
  dialog_show (win, d);
  return TRUE;
}

static void
show_select (KbWindow *win, JSCValue *msg);

static char *
flash_message_string (JSCValue *msg, const char *key)
{
  g_autoptr (JSCValue) value = jsc_value_object_get_property (msg, key);
  g_autoptr (GBytes) bytes = NULL;
  gsize len;

  if (!jsc_value_is_string (value))
    return NULL;
  bytes = jsc_value_to_string_as_bytes (value);
  const char *data = g_bytes_get_data (bytes, &len);
  if (len == 0)
    return g_strdup ("");
  if (len > FLASH_MESSAGE_LIMIT || memchr (data, '\0', len))
    return NULL;
  return g_strndup (data, len);
}

static void
on_script_message (WebKitUserContentManager *m, JSCValue *v, KbTab *t)
{
  KbWindow *win = t->win;
  g_autoptr (JSCValue) jt = NULL;
  g_autofree char *type = NULL;

  if (!jsc_value_is_object (v))
    return;
  jt = jsc_value_object_get_property (v, "type");
  type = jsc_value_to_string (jt);
  if (!g_strcmp0 (type, "editing")) {
    g_autoptr (JSCValue) e = jsc_value_object_get_property (v, "editing");
    g_autoptr (JSCValue) ml = jsc_value_object_get_property (v, "multiline");
    g_autoptr (JSCValue) fr = jsc_value_object_get_property (v, "frame");
    gboolean editing = jsc_value_to_boolean (e);
    if (jsc_value_to_boolean (fr))
      t->editing_frame = editing;
    else
      t->editing_top = editing;
    t->multiline = editing && jsc_value_to_boolean (ml);
    if (t == win->cur)
      update_softkeys (win);
  } else if (!g_strcmp0 (type, "current")) {
    g_autoptr (JSCValue) tx = jsc_value_object_get_property (v, "text");
    g_autoptr (JSCValue) tg = jsc_value_object_get_property (v, "tag");
    g_autofree char *text = jsc_value_to_string (tx);
    g_autofree char *tag = jsc_value_to_string (tg);
    g_free (t->current_tag);
    t->current_tag = g_strdup (!g_strcmp0 (text, "edit") ? "edit" : (tag ? tag : ""));
    if (t == win->cur)
      update_softkeys (win);
  } else if (!g_strcmp0 (type, "select") && t == win->cur) {
    show_select (win, v);
  } else if (!g_strcmp0 (type, "flash") && t == win->cur && t->view) {
    g_autofree char *url = flash_message_string (v, "url");
    g_autofree char *flashvars = flash_message_string (v, "flashvars");
    g_autofree char *page = flash_message_string (v, "page");

    if (!kb_flash_is_http_url (url) || !flashvars ||
        !page || !g_uri_is_valid (page, G_URI_FLAGS_ENCODED, NULL)) {
      toast (win, _("Invalid Flash playback request"));
      return;
    }
    g_autoptr (WebKitDownload) download = webkit_web_view_download_uri (t->view, url);
    if (!download) {
      toast (win, _("Invalid Flash playback request"));
      return;
    }
    g_object_set_data_full (G_OBJECT (download), "kb-flash-vars", g_steal_pointer (&flashvars), g_free);
  }
}

static void
setup_user_content (KbWindow *win, WebKitUserContentManager *ucm)
{
  g_autoptr (GBytes) js = g_resources_lookup_data ("/org/keypadbrowser/nav.js", 0, NULL);
  g_autoptr (GBytes) css = g_resources_lookup_data ("/org/keypadbrowser/page.css", 0, NULL);
  WebKitUserScript *s;
  WebKitUserStyleSheet *ss;

  s = webkit_user_script_new_for_world (g_bytes_get_data (js, NULL),
                                        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                                        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
                                        KB_WORLD, NULL, NULL);
  webkit_user_content_manager_add_script (ucm, s);
  webkit_user_script_unref (s);
  ss = webkit_user_style_sheet_new (g_bytes_get_data (css, NULL),
                                    WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                                    WEBKIT_USER_STYLE_LEVEL_USER, NULL, NULL);
  webkit_user_content_manager_add_style_sheet (ucm, ss);
  webkit_user_style_sheet_unref (ss);
  webkit_user_content_manager_register_script_message_handler (ucm, "kb", KB_WORLD);
}

/* Share ordinary settings with the window, while keeping the UA view-local. */
static WebKitSettings *
tab_settings_new (WebKitSettings *source)
{
  WebKitSettings *settings = webkit_settings_new ();
  guint count;
  GParamSpec **properties = g_object_class_list_properties (G_OBJECT_GET_CLASS (source), &count);
  WebKitFeatureList *features = webkit_settings_get_all_features ();

  for (guint i = 0; i < count; i++) {
    GParamSpec *p = properties[i];
    if ((p->flags & G_PARAM_READABLE) && (p->flags & G_PARAM_WRITABLE) &&
        !(p->flags & (G_PARAM_CONSTRUCT_ONLY | G_PARAM_DEPRECATED)) && g_strcmp0 (p->name, "user-agent"))
      g_object_bind_property (source, p->name, settings, p->name, G_BINDING_SYNC_CREATE);
  }
  g_free (properties);
  for (gsize i = 0; i < webkit_feature_list_get_length (features); i++) {
    WebKitFeature *feature = webkit_feature_list_get (features, i);
    webkit_settings_set_feature_enabled (settings, feature,
                                         webkit_settings_get_feature_enabled (source, feature));
  }
  webkit_feature_list_unref (features);
  webkit_settings_set_user_agent (settings, webkit_settings_get_user_agent (source));
  return settings;
}

/* Only the current tab has a live WebKitWebView. A background tab keeps its
 * back/forward list as session state and is restored when it is selected
 * again. This keeps one web process and the memory of one page, whatever
 * the number of tabs; the price is a reload when switching tabs. */
static void
tab_make_view (KbWindow *win, KbTab *t)
{
  WebKitWebsitePolicies *pol;
  g_autoptr (WebKitSettings) settings = tab_settings_new (win->settings);

  pol = webkit_website_policies_new_with_policies ("autoplay", WEBKIT_AUTOPLAY_DENY, NULL);
  t->view = g_object_new (WEBKIT_TYPE_WEB_VIEW,
                          "web-context", win->context,
                          "network-session", win->session,
                          "settings", settings,
                          "user-content-manager", t->ucm,
                          "website-policies", pol,
                          NULL);
  g_object_unref (pol);
  gtk_widget_set_hexpand (GTK_WIDGET (t->view), TRUE);
  gtk_widget_set_vexpand (GTK_WIDGET (t->view), TRUE);
  webkit_web_view_set_zoom_level (t->view, win->base_zoom * win->user_zoom);
  t->editing_top = t->editing_frame = t->multiline = FALSE;
  t->nav_busy = FALSE;

  g_signal_connect (t->view, "notify::title", G_CALLBACK (on_title), t);
  g_signal_connect (t->view, "notify::uri", G_CALLBACK (on_progress), t);
  g_signal_connect (t->view, "notify::estimated-load-progress", G_CALLBACK (on_progress), t);
  g_signal_connect (t->view, "notify::is-loading", G_CALLBACK (on_progress), t);
  g_signal_connect (t->view, "load-changed", G_CALLBACK (on_load_changed), t);
  g_signal_connect (t->view, "load-failed", G_CALLBACK (on_load_failed), t);
  g_signal_connect (t->view, "load-failed-with-tls-errors", G_CALLBACK (on_tls_error), t);
  g_signal_connect (t->view, "web-process-terminated", G_CALLBACK (on_process_terminated), t);
  g_signal_connect (t->view, "decide-policy", G_CALLBACK (on_decide_policy), t);
  g_signal_connect (t->view, "create", G_CALLBACK (on_create), t);
  g_signal_connect (t->view, "close", G_CALLBACK (on_close), t);
  g_signal_connect (t->view, "permission-request", G_CALLBACK (on_permission), t);
  g_signal_connect (t->view, "context-menu", G_CALLBACK (on_context_menu), t);
  g_signal_connect (t->view, "script-dialog", G_CALLBACK (on_script_dialog), t);
  gtk_stack_add_child (GTK_STACK (win->tab_stack), GTK_WIDGET (t->view));
}

/* A new tab that opens @uri when it is first selected. */
static KbTab *
tab_new (KbWindow *win, const char *uri)
{
  KbTab *t = g_new0 (KbTab, 1);

  t->win = win;
  t->current_tag = g_strdup ("");
  t->bg_uri = g_strdup (uri ? uri : win->cfg->home);
  /* Each tab has its own content manager so that messages tell which tab
   * sent them. */
  t->ucm = webkit_user_content_manager_new ();
  setup_user_content (win, t->ucm);
  g_signal_connect (t->ucm, "script-message-received::kb", G_CALLBACK (on_script_message), t);
  g_ptr_array_add (win->tabs, t);
  return t;
}

static void
tab_drop_view (KbWindow *win, KbTab *t)
{
  if (!t->view)
    return;
  g_signal_handlers_disconnect_by_data (t->view, t);
  gtk_stack_remove (GTK_STACK (win->tab_stack), GTK_WIDGET (t->view));
  t->view = NULL;
}

static void
tab_suspend (KbWindow *win, KbTab *t)
{
  const char *uri, *title;

  if (!t->view)
    return;
  uri = webkit_web_view_get_uri (t->view);
  title = webkit_web_view_get_title (t->view);
  g_clear_pointer (&t->bg_state, webkit_web_view_session_state_unref);
  /* Error pages are not in the history list; keep the failed address. */
  if (!t->error_page)
    t->bg_state = webkit_web_view_get_session_state (t->view);
  g_free (t->bg_uri);
  t->bg_uri = g_strdup (uri ? uri : win->cfg->home);
  g_free (t->bg_title);
  t->bg_title = g_strdup (title ? title : "");
  tab_drop_view (win, t);
}

static void
tab_resume (KbWindow *win, KbTab *t)
{
  WebKitBackForwardListItem *item = NULL;

  if (t->view)
    return;
  tab_make_view (win, t);
  if (t->bg_state) {
    webkit_web_view_restore_session_state (t->view, t->bg_state);
    item = webkit_back_forward_list_get_current_item (webkit_web_view_get_back_forward_list (t->view));
  }
  if (item) {
    tab_set_ua (t, webkit_back_forward_list_item_get_uri (item));
    webkit_web_view_go_to_back_forward_list_item (t->view, item);
  } else
    tab_load (t, t->bg_uri ? t->bg_uri : win->cfg->home, FALSE);
}

static const char *
tab_title (KbTab *t)
{
  const char *s = t->view ? webkit_web_view_get_title (t->view) : t->bg_title;
  return s && *s ? s : tab_uri (t);
}

static void
tab_select (KbWindow *win, KbTab *t)
{
  if (win->cur && win->cur != t)
    tab_suspend (win, win->cur);
  win->cur = t;
  tab_resume (win, t);
  gtk_stack_set_visible_child (GTK_STACK (win->tab_stack), GTK_WIDGET (t->view));
  if (!g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (win->main_stack)), "browse"))
    gtk_widget_grab_focus (GTK_WIDGET (t->view));
  update_chrome (win);
}

static void
tab_close (KbWindow *win, KbTab *t)
{
  guint idx = 0;

  if (!g_ptr_array_find (win->tabs, t, &idx))
    return;
  if (win->tabs->len == 1) {
    /* The last tab stays, showing the start page. */
    tab_load (t, win->cfg->home, FALSE);
    return;
  }
  g_ptr_array_remove_index (win->tabs, idx);
  if (win->cur == t)
    win->cur = NULL;
  tab_drop_view (win, t);
  g_signal_handlers_disconnect_by_data (t->ucm, t);
  tab_free (t);
  if (!win->cur)
    tab_select (win, g_ptr_array_index (win->tabs, MIN (idx, win->tabs->len - 1)));
  else
    update_chrome (win);
}

/* ------------------------------------------------------------ downloads */

static char *
unique_path (const char *dir, const char *name)
{
  g_autofree char *base = g_path_get_basename (name && *name ? name : "download");
  char *p = g_build_filename (dir, base, NULL);
  const char *dot;
  g_autofree char *stem = NULL;

  if (!g_file_test (p, G_FILE_TEST_EXISTS))
    return p;
  g_free (p);
  dot = strrchr (base, '.');
  if (!dot || dot == base)
    dot = base + strlen (base);
  stem = g_strndup (base, dot - base);
  for (int i = 1; i < 1000; i++) {
    g_autofree char *n = g_strdup_printf ("%s (%d)%s", stem, i, dot);
    p = g_build_filename (dir, n, NULL);
    if (!g_file_test (p, G_FILE_TEST_EXISTS))
      return p;
    g_free (p);
  }
  return g_build_filename (dir, base, NULL);
}

static gboolean
on_decide_destination (WebKitDownload *d, const char *suggested, KbWindow *win)
{
  WebKitWebView *view = webkit_download_get_web_view (d);
  WebKitURIResponse *pending = view ? g_object_get_data (G_OBJECT (view), "kb-flash-response") : NULL;
  WebKitURIResponse *response = webkit_download_get_response (d);
  const char *dir;
  g_autofree char *owned_dir = NULL;
  g_autofree char *path = NULL;

  if (!g_object_get_data (G_OBJECT (d), "kb-flash-vars") && pending && response &&
      !g_strcmp0 (webkit_uri_response_get_uri (pending), webkit_uri_response_get_uri (response)) &&
      !g_strcmp0 (webkit_uri_response_get_mime_type (pending), webkit_uri_response_get_mime_type (response))) {
    g_object_set_data (G_OBJECT (view), "kb-flash-response", NULL);
    g_object_set_data_full (G_OBJECT (d), "kb-flash-vars", g_strdup (""), g_free);
  }

  if (g_object_get_data (G_OBJECT (d), "kb-flash-vars")) {
    dir = owned_dir = g_build_filename (g_get_user_cache_dir (), "keypad-browser", "flash", NULL);
    if (g_mkdir_with_parents (dir, 0700) < 0) {
      char *error = g_strdup_printf (_("Could not create Flash download directory: %s"), g_strerror (errno));
      g_object_set_data_full (G_OBJECT (d), "kb-flash-cache-error", error, g_free);
      webkit_download_cancel (d);
      return TRUE;
    }
  } else {
    dir = g_get_user_special_dir (G_USER_DIRECTORY_DOWNLOAD);
    if (!dir || !g_strcmp0 (dir, g_get_home_dir ()))
      dir = owned_dir = g_build_filename (g_get_home_dir (), "Downloads", NULL);
    g_mkdir_with_parents (dir, 0755);
  }
  path = unique_path (dir, suggested);
  webkit_download_set_destination (d, path);
  return TRUE;
}

static void
on_download_finished (WebKitDownload *d, KbWindow *win)
{
  const char *dest = webkit_download_get_destination (d);
  const char *flashvars = g_object_get_data (G_OBJECT (d), "kb-flash-vars");
  g_autofree char *base = dest ? g_path_get_basename (dest) : g_strdup ("");
  g_autofree char *t = g_strdup_printf (_("Downloaded %s"), base);

  if (g_object_get_data (G_OBJECT (d), "kb-failed"))
    return;
  if (flashvars && dest) {
    const char *player = g_getenv ("KB_FLASH_PLAYER");
    g_autoptr (GError) error = NULL;

    if (!player)
      player = win->cfg->flash_player;
    char *argv[] = { (char *) player, (char *) dest, NULL, NULL, NULL };
    if (*flashvars) {
      argv[2] = "--flashvars";
      argv[3] = (char *) flashvars;
    }
    if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &error)) {
      g_autofree char *message = g_strdup_printf (_("Could not start Flash player: %s"), error->message);
      toast (win, message);
      return;
    }
  }
  toast (win, t);
}

static void
on_download_failed (WebKitDownload *d, GError *e, KbWindow *win)
{
  const char *cache_error = g_object_get_data (G_OBJECT (d), "kb-flash-cache-error");
  g_autofree char *t = g_strdup_printf (_("Download failed: %s"), cache_error ? cache_error : e->message);
  g_object_set_data (G_OBJECT (d), "kb-failed", GINT_TO_POINTER (1));
  toast (win, t);
}

static void
on_download_started (WebKitNetworkSession *s, WebKitDownload *d, KbWindow *win)
{
  g_ptr_array_add (win->downloads, g_object_ref (d));
  g_signal_connect_object (d, "decide-destination", G_CALLBACK (on_decide_destination), win, 0);
  g_signal_connect_object (d, "finished", G_CALLBACK (on_download_finished), win, 0);
  g_signal_connect_object (d, "failed", G_CALLBACK (on_download_failed), win, 0);
  toast (win, _("Download started"));
}

/* ------------------------------------------------------------ list page */

static GtkWidget *
list_row (const char *title, const char *sub, const char *hint)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  GtkWidget *texts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *l = gtk_label_new (title);
  GtkWidget *row = gtk_list_box_row_new ();

  gtk_label_set_xalign (GTK_LABEL (l), 0);
  gtk_label_set_ellipsize (GTK_LABEL (l), PANGO_ELLIPSIZE_END);
  gtk_widget_set_hexpand (texts, TRUE);
  gtk_box_append (GTK_BOX (texts), l);
  if (sub && *sub) {
    GtkWidget *s = gtk_label_new (sub);
    gtk_label_set_xalign (GTK_LABEL (s), 0);
    gtk_label_set_ellipsize (GTK_LABEL (s), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class (s, "kb-sub");
    gtk_box_append (GTK_BOX (texts), s);
  }
  gtk_box_append (GTK_BOX (box), texts);
  if (hint && *hint) {
    GtkWidget *h = gtk_label_new (hint);
    gtk_widget_add_css_class (h, "kb-hint");
    gtk_box_append (GTK_BOX (box), h);
  }
  gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
  return row;
}

static void
list_add (KbWindow *win, int id, const char *title, const char *sub, const char *hint)
{
  gtk_list_box_append (GTK_LIST_BOX (win->listbox), list_row (title, sub, hint));
  g_array_append_val (win->list_ids, id);
}

static void
menu_add (KbWindow *win, MenuId id, const char *title, KbAction shortcut)
{
  g_autofree char *k = shortcut ? key_label (win, shortcut) : NULL;
  /* only show short labels (digits, '*', '#') */
  if (k && g_utf8_strlen (k, -1) > 2)
    g_clear_pointer (&k, g_free);
  list_add (win, id, title, NULL, k);
}

static void
list_select_index (KbWindow *win, int i)
{
  GtkListBoxRow *row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (win->listbox), i);
  if (!row)
    return;
  gtk_list_box_select_row (GTK_LIST_BOX (win->listbox), row);
  gtk_widget_grab_focus (GTK_WIDGET (row));
}

static int
list_selected (KbWindow *win)
{
  GtkListBoxRow *row = gtk_list_box_get_selected_row (GTK_LIST_BOX (win->listbox));
  return row ? gtk_list_box_row_get_index (row) : -1;
}

static void
fill_store_list (KbWindow *win, KbStore *store, const char *empty)
{
  guint n = kb_store_length (store);
  for (guint i = 0; i < n; i++) {
    const KbEntry *e = kb_store_get (store, i);
    list_add (win, i, e->title && *e->title ? e->title : e->url, e->url, NULL);
  }
  if (n == 0)
    list_add (win, -1, empty, NULL, NULL);
}

static void
show_list (KbWindow *win, ListKind kind)
{
  KbTab *t = win->cur;
  const char *title = "";

  pointer_stop (win);
  gtk_list_box_remove_all (GTK_LIST_BOX (win->listbox));
  g_array_set_size (win->list_ids, 0);
  win->list_kind = kind;

  switch (kind) {
  case LIST_MENU: {
    gboolean loading = t && webkit_web_view_is_loading (t->view);
    title = _("Menu");
    menu_add (win, M_ADDRESS, _("Address or search"), KB_ACTION_ADDRESS);
    menu_add (win, M_BOOKMARKS, _("Bookmarks"), KB_ACTION_BOOKMARKS);
    menu_add (win, M_ADD_BOOKMARK, _("Add bookmark"), KB_ACTION_ADD_BOOKMARK);
    menu_add (win, M_HISTORY, _("History"), KB_ACTION_HISTORY);
    menu_add (win, M_SITE_UA, _("User agent"), KB_ACTION_NONE);
    if (t && t->tls_cert && t->tls_uri && !g_strcmp0 (t->tls_uri, webkit_web_view_get_uri (t->view)))
      menu_add (win, M_TLS_CONTINUE, _("Continue anyway (unsafe)"), KB_ACTION_NONE);
    menu_add (win, loading ? M_STOP : M_RELOAD, loading ? _("Stop") : _("Reload"), KB_ACTION_RELOAD);
    if (t && webkit_web_view_can_go_forward (t->view))
      menu_add (win, M_FORWARD, _("Forward"), KB_ACTION_GO_FORWARD);
    if (win->mode == MODE_POINTER || !has_real_pointer (win))
      menu_add (win, M_POINTER, win->mode == MODE_POINTER ? _("Link mode") : _("Pointer mode"), KB_ACTION_POINTER_TOGGLE);
    menu_add (win, M_ZOOM_IN, _("Zoom in"), KB_ACTION_ZOOM_IN);
    menu_add (win, M_ZOOM_OUT, _("Zoom out"), KB_ACTION_ZOOM_OUT);
    if (fabs (win->user_zoom - 1.0) > 0.01)
      menu_add (win, M_ZOOM_RESET, _("Reset zoom"), KB_ACTION_ZOOM_RESET);
    {
      g_autofree char *tabs = g_strdup_printf (_("Tabs (%u)"), win->tabs->len);
      menu_add (win, M_TABS, tabs, KB_ACTION_TABS);
    }
    if (win->tabs->len < win->cfg->max_tabs)
      menu_add (win, M_NEW_TAB, _("New tab"), KB_ACTION_NEW_TAB);
    if (win->tabs->len > 1)
      menu_add (win, M_CLOSE_TAB, _("Close tab"), KB_ACTION_CLOSE_TAB);
    menu_add (win, M_IMAGES, webkit_settings_get_auto_load_images (win->settings)
              ? _("Images: on") : _("Images: off"), KB_ACTION_IMAGES_TOGGLE);
    menu_add (win, M_JAVASCRIPT, webkit_settings_get_enable_javascript (win->settings)
              ? _("JavaScript: on") : _("JavaScript: off"), KB_ACTION_NONE);
    menu_add (win, M_DOWNLOADS, _("Downloads"), KB_ACTION_NONE);
    menu_add (win, M_INFO, _("Page info"), KB_ACTION_NONE);
    menu_add (win, M_HOME, _("Start page"), KB_ACTION_NONE);
    menu_add (win, M_QUIT, _("Quit"), KB_ACTION_QUIT);
    break;
  }
  case LIST_SITE_UA: {
    const char *uri = t ? webkit_web_view_get_uri (t->view) : NULL;
    g_autofree char *host = kb_site_ua_host (uri);
    KbUa selected = kb_site_ua_get (win->site_ua, uri);
    const char *labels[] = { _("Default"), "au (EZweb)", "docomo (iモード)", "SoftBank" };
    title = _("User agent");
    if (!host) {
      list_add (win, -1, _("No current site"), NULL, NULL);
      break;
    }
    for (int i = 0; i < KB_UA_COUNT; i++)
      list_add (win, i, labels[i], i == 0 ? host : NULL, i == selected ? "●" : NULL);
    break;
  }
  case LIST_BOOKMARKS:
    title = _("Bookmarks");
    fill_store_list (win, win->bookmarks, _("No bookmarks"));
    break;
  case LIST_HISTORY:
    title = _("History");
    fill_store_list (win, win->history, _("No history"));
    break;
  case LIST_TABS:
    title = _("Tabs");
    for (guint i = 0; i < win->tabs->len; i++) {
      KbTab *tt = g_ptr_array_index (win->tabs, i);
      const char *ti = tab_title (tt);
      const char *u = tab_uri (tt);
      g_autofree char *label = g_strdup_printf ("%s%s", tt == t ? "▶ " : "", ti ? ti : "");
      list_add (win, i, label, u, NULL);
    }
    break;
  case LIST_DOWNLOADS:
    title = _("Downloads");
    for (int i = win->downloads->len - 1; i >= 0; i--) {
      WebKitDownload *d = g_ptr_array_index (win->downloads, i);
      const char *dest = webkit_download_get_destination (d);
      g_autofree char *base = dest ? g_path_get_basename (dest) : g_strdup ("…");
      g_autofree char *st = NULL;
      if (g_object_get_data (G_OBJECT (d), "kb-failed"))
        st = g_strdup (_("Failed"));
      else if (webkit_download_get_estimated_progress (d) >= 1.0)
        st = g_strdup (_("Done"));
      else
        st = g_strdup_printf ("%d%%", (int) (webkit_download_get_estimated_progress (d) * 100));
      list_add (win, i, base, dest, st);
    }
    if (win->downloads->len == 0)
      list_add (win, -1, _("No downloads"), NULL, NULL);
    break;
  case LIST_INFO: {
    const char *u = t ? webkit_web_view_get_uri (t->view) : "";
    const char *ti = t ? webkit_web_view_get_title (t->view) : "";
    GTlsCertificate *cert = NULL;
    GTlsCertificateFlags errs = 0;
    g_autofree char *sec = NULL;
    title = _("Page info");
    list_add (win, -1, ti && *ti ? ti : "-", u, NULL);
    if (t && u && g_str_has_prefix (u, "https://") && webkit_web_view_get_tls_info (t->view, &cert, &errs)) {
      if (errs) {
        g_autofree char *why = kb_tls_errors_describe (errs);
        sec = g_strdup_printf ("%s\n%s", _("Not secure: certificate error"), why);
      } else {
        sec = g_strdup (_("Secure connection (https)"));
      }
    } else if (u && g_str_has_prefix (u, "http://")) {
      sec = g_strdup (_("Not secure: the connection is not encrypted (http)"));
    } else {
      sec = g_strdup (_("Local page"));
    }
    {
      g_auto (GStrv) lines = g_strsplit (sec, "\n", -1);
      for (int i = 0; lines[i]; i++)
        list_add (win, -1, lines[i], NULL, NULL);
    }
    {
      g_autofree char *z = g_strdup_printf (_("Zoom %d%%"), (int) lround (win->user_zoom * 100));
      list_add (win, -1, z, NULL, NULL);
    }
    break;
  }
  case LIST_SELECT:
  case LIST_NONE:
    break;
  }

  gtk_label_set_text (GTK_LABEL (win->list_title), title);
  gtk_stack_set_visible_child_name (GTK_STACK (win->main_stack), "list");
  list_select_index (win, 0);
  update_softkeys (win);
}

static void
show_select (KbWindow *win, JSCValue *msg)
{
  g_autoptr (JSCValue) opts = jsc_value_object_get_property (msg, "options");
  g_autoptr (JSCValue) lenv = jsc_value_object_get_property (opts, "length");
  int n = jsc_value_to_int32 (lenv), sel = 0;

  pointer_stop (win);
  gtk_list_box_remove_all (GTK_LIST_BOX (win->listbox));
  g_array_set_size (win->list_ids, 0);
  win->list_kind = LIST_SELECT;
  for (int i = 0; i < n && i < 500; i++) {
    g_autoptr (JSCValue) o = jsc_value_object_get_property_at_index (opts, i);
    g_autoptr (JSCValue) l = jsc_value_object_get_property (o, "label");
    g_autoptr (JSCValue) s = jsc_value_object_get_property (o, "selected");
    g_autoptr (JSCValue) d = jsc_value_object_get_property (o, "disabled");
    g_autofree char *label = jsc_value_to_string (l);
    g_autofree char *text = g_strdup_printf ("%s %s", jsc_value_to_boolean (s) ? "●" : "○", label);
    if (jsc_value_to_boolean (d))
      continue;
    if (jsc_value_to_boolean (s) && !sel)
      sel = win->list_ids->len;
    list_add (win, i, text, NULL, NULL);
  }
  gtk_label_set_text (GTK_LABEL (win->list_title), _("Choose"));
  gtk_stack_set_visible_child_name (GTK_STACK (win->main_stack), "list");
  list_select_index (win, sel);
  update_softkeys (win);
}

static void
open_uri_in_current (KbWindow *win, const char *uri)
{
  show_browse (win);
  kb_window_open (win, uri);
}

static void do_menu (KbWindow *win, MenuId id);

static void
list_activate (KbWindow *win)
{
  int i = list_selected (win);
  int id;

  if (i < 0 || (guint) i >= win->list_ids->len)
    return;
  id = g_array_index (win->list_ids, int, i);
  switch (win->list_kind) {
  case LIST_MENU:
    do_menu (win, id);
    break;
  case LIST_BOOKMARKS:
  case LIST_HISTORY:
    if (id >= 0) {
      KbStore *s = win->list_kind == LIST_BOOKMARKS ? win->bookmarks : win->history;
      g_autofree char *u = g_strdup (kb_store_get (s, id)->url);
      open_uri_in_current (win, u);
    }
    break;
  case LIST_SITE_UA:
    if (id >= 0 && win->cur) {
      const char *uri = webkit_web_view_get_uri (win->cur->view);
      g_autoptr (GError) error = NULL;
      kb_site_ua_set (win->site_ua, uri, id);
      if (!kb_store_save (win->site_ua, &error)) {
        g_warning ("site UA: %s", error->message);
        toast (win, _("Could not save setting"));
      }
      show_browse (win);
      tab_load (win->cur, webkit_web_view_get_uri (win->cur->view), TRUE);
    }
    break;
  case LIST_TABS:
    if (id >= 0 && (guint) id < win->tabs->len) {
      tab_select (win, g_ptr_array_index (win->tabs, id));
      show_browse (win);
    }
    break;
  case LIST_SELECT: {
    g_autofree char *js = g_strdup_printf ("KbNav.chooseOption(%d)", id);
    show_browse (win);
    run_js (win->cur, js);
    break;
  }
  default:
    break;
  }
}

static void
list_soft_left (KbWindow *win)
{
  int i = list_selected (win);
  int id = i >= 0 && (guint) i < win->list_ids->len ? g_array_index (win->list_ids, int, i) : -1;

  if (id < 0)
    return;
  if (win->list_kind == LIST_BOOKMARKS || win->list_kind == LIST_HISTORY) {
    KbStore *s = win->list_kind == LIST_BOOKMARKS ? win->bookmarks : win->history;
    kb_store_remove (s, id);
    if (s == win->bookmarks)
      save_bookmarks (win);
    else
      save_history_later (win);
    show_list (win, win->list_kind);
    list_select_index (win, MIN (i, (int) kb_store_length (s) - 1));
    toast (win, _("Deleted"));
  } else if (win->list_kind == LIST_TABS) {
    tab_close (win, g_ptr_array_index (win->tabs, id));
    show_list (win, LIST_TABS);
    list_select_index (win, MIN (i, (int) win->tabs->len - 1));
  }
}

static void
list_back (KbWindow *win)
{
  if (win->list_kind == LIST_SELECT)
    run_js (win->cur, "KbNav._select=null");
  show_browse (win);
}

/* --------------------------------------------------------- address page */

static void
refresh_suggestions (KbWindow *win)
{
  const char *text = gtk_editable_get_text (GTK_EDITABLE (win->entry));
  const char *cur = win->cur ? webkit_web_view_get_uri (win->cur->view) : NULL;
  g_autoptr (GArray) b = NULL;
  g_autoptr (GArray) h = NULL;

  gtk_list_box_remove_all (GTK_LIST_BOX (win->suggest_box));
  g_ptr_array_set_size (win->suggest_urls, 0);
  /* The prefilled address of the current page lists everything. */
  if (cur && !g_strcmp0 (text, cur))
    text = "";
  b = kb_store_search (win->bookmarks, text, 4);
  h = kb_store_search (win->history, text, 8);
  for (int pass = 0; pass < 2; pass++) {
    KbStore *s = pass ? win->history : win->bookmarks;
    GArray *a = pass ? h : b;
    for (guint i = 0; i < a->len && win->suggest_urls->len < 8; i++) {
      const KbEntry *e = kb_store_get (s, g_array_index (a, guint, i));
      gboolean dup = FALSE;
      for (guint j = 0; j < win->suggest_urls->len; j++)
        if (!g_strcmp0 (g_ptr_array_index (win->suggest_urls, j), e->url))
          dup = TRUE;
      if (dup)
        continue;
      g_ptr_array_add (win->suggest_urls, g_strdup (e->url));
      gtk_list_box_append (GTK_LIST_BOX (win->suggest_box),
                           list_row (e->title && *e->title ? e->title : e->url, e->url, pass ? NULL : "★"));
    }
  }
}

static void
show_address (KbWindow *win)
{
  const char *uri = win->cur ? webkit_web_view_get_uri (win->cur->view) : NULL;

  pointer_stop (win);
  gtk_editable_set_text (GTK_EDITABLE (win->entry), uri && is_web_uri (uri) ? uri : "");
  refresh_suggestions (win);
  gtk_stack_set_visible_child_name (GTK_STACK (win->main_stack), "address");
  gtk_widget_grab_focus (win->entry);
  gtk_editable_select_region (GTK_EDITABLE (win->entry), 0, -1);
  update_softkeys (win);
}

static void
address_go (KbWindow *win)
{
  GtkListBoxRow *row = gtk_list_box_get_selected_row (GTK_LIST_BOX (win->suggest_box));
  g_autofree char *url = NULL;

  if (row && !gtk_widget_has_focus (win->entry) && gtk_widget_has_focus (GTK_WIDGET (row)))
    url = g_strdup (g_ptr_array_index (win->suggest_urls, gtk_list_box_row_get_index (row)));
  else
    url = kb_input_to_url (gtk_editable_get_text (GTK_EDITABLE (win->entry)), win->cfg->search_url);
  if (!url)
    return;
  open_uri_in_current (win, url);
}

static void
address_move (KbWindow *win, int dir)
{
  GtkListBoxRow *row = gtk_list_box_get_selected_row (GTK_LIST_BOX (win->suggest_box));
  int i = row && !gtk_widget_has_focus (win->entry) ? gtk_list_box_row_get_index (row) : -1;
  int n = win->suggest_urls->len;

  i += dir;
  if (i < 0 || n == 0) {
    gtk_list_box_unselect_all (GTK_LIST_BOX (win->suggest_box));
    gtk_widget_grab_focus (win->entry);
    gtk_editable_set_position (GTK_EDITABLE (win->entry), -1);
    return;
  }
  i = MIN (i, n - 1);
  row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (win->suggest_box), i);
  gtk_list_box_select_row (GTK_LIST_BOX (win->suggest_box), row);
  gtk_widget_grab_focus (GTK_WIDGET (row));
}

/* -------------------------------------------------------------- actions */

static void
show_browse (KbWindow *win)
{
  gtk_stack_set_visible_child_name (GTK_STACK (win->main_stack), "browse");
  if (win->cur)
    gtk_widget_grab_focus (GTK_WIDGET (win->cur->view));
  update_chrome (win);
}

static void
add_bookmark (KbWindow *win)
{
  const char *u, *t;
  if (!win->cur)
    return;
  u = webkit_web_view_get_uri (win->cur->view);
  t = webkit_web_view_get_title (win->cur->view);
  if (!is_web_uri (u) && !(u && g_str_has_prefix (u, "file:"))) {
    toast (win, _("This page cannot be bookmarked"));
    return;
  }
  if (kb_store_find (win->bookmarks, u) >= 0) {
    toast (win, _("Already bookmarked"));
    return;
  }
  kb_store_add (win->bookmarks, u, t, g_get_real_time () / G_USEC_PER_SEC, TRUE);
  save_bookmarks (win);
  toast (win, _("Bookmark added"));
}

static void
go_back (KbWindow *win)
{
  KbTab *t = win->cur;
  gint64 now = g_get_monotonic_time ();

  if (t && webkit_web_view_can_go_back (t->view)) {
    webkit_web_view_go_back (t->view);
    return;
  }
  if (win->tabs->len > 1) {
    tab_close (win, t);
    return;
  }
  if (win->back_exit_armed && now - win->back_exit_armed < BACK_EXIT_MS * 1000) {
    gtk_window_close (GTK_WINDOW (win));
    return;
  }
  win->back_exit_armed = now;
  toast (win, _("Press Back again to quit"));
}

static void
reload (KbWindow *win)
{
  KbTab *t = win->cur;
  if (!t)
    return;
  if (webkit_web_view_is_loading (t->view))
    webkit_web_view_stop_loading (t->view);
  else
    tab_load (t, webkit_web_view_get_uri (t->view), TRUE);
}

static void
new_tab (KbWindow *win)
{
  KbTab *t;
  if (win->tabs->len >= win->cfg->max_tabs) {
    toast (win, _("Too many tabs"));
    return;
  }
  t = tab_new (win, win->cfg->home);
  tab_select (win, t);
  show_browse (win);
}

static void
toggle_images (KbWindow *win)
{
  gboolean on = !webkit_settings_get_auto_load_images (win->settings);
  webkit_settings_set_auto_load_images (win->settings, on);
  save_state (win);
  toast (win, on ? _("Images on") : _("Images off"));
  if (on && win->cur)
    tab_load (win->cur, webkit_web_view_get_uri (win->cur->view), TRUE);
}

static void
do_menu (KbWindow *win, MenuId id)
{
  KbTab *t = win->cur;

  switch (id) {
  case M_ADDRESS: show_address (win); return;
  case M_BOOKMARKS: show_list (win, LIST_BOOKMARKS); return;
  case M_HISTORY: show_list (win, LIST_HISTORY); return;
  case M_TABS: show_list (win, LIST_TABS); return;
  case M_DOWNLOADS: show_list (win, LIST_DOWNLOADS); return;
  case M_INFO: show_list (win, LIST_INFO); return;
  case M_SITE_UA: show_list (win, LIST_SITE_UA); return;
  default: break;
  }
  show_browse (win);
  switch (id) {
  case M_RELOAD: if (t) tab_load (t, webkit_web_view_get_uri (t->view), TRUE); break;
  case M_STOP: if (t) webkit_web_view_stop_loading (t->view); break;
  case M_FORWARD: if (t) webkit_web_view_go_forward (t->view); break;
  case M_ADD_BOOKMARK: add_bookmark (win); break;
  case M_NEW_TAB: new_tab (win); break;
  case M_CLOSE_TAB: if (t) tab_close (win, t); break;
  case M_POINTER: set_mode (win, win->mode == MODE_POINTER ? MODE_LINK : MODE_POINTER); break;
  case M_ZOOM_IN: zoom_step (win, 1); break;
  case M_ZOOM_OUT: zoom_step (win, -1); break;
  case M_ZOOM_RESET: zoom_step (win, 0); break;
  case M_IMAGES: toggle_images (win); break;
  case M_JAVASCRIPT: {
    gboolean on = !webkit_settings_get_enable_javascript (win->settings);
    webkit_settings_set_enable_javascript (win->settings, on);
    save_state (win);
    toast (win, on ? _("JavaScript on") : _("JavaScript off"));
    if (t)
      tab_load (t, webkit_web_view_get_uri (t->view), TRUE);
    break;
  }
  case M_TLS_CONTINUE:
    if (t && t->tls_cert && t->tls_uri) {
      g_autoptr (GUri) u = g_uri_parse (t->tls_uri, G_URI_FLAGS_NONE, NULL);
      if (u && g_uri_get_host (u)) {
        g_autofree char *uri = g_strdup (t->tls_uri);
        webkit_network_session_allow_tls_certificate_for_host (win->session, t->tls_cert, g_uri_get_host (u));
        g_clear_object (&t->tls_cert);
        tab_load (t, uri, FALSE);
      }
    }
    break;
  case M_HOME: if (t) tab_load (t, win->cfg->home, FALSE); break;
  case M_QUIT: gtk_window_close (GTK_WINDOW (win)); break;
  default: break;
  }
}

static void
browse_move (KbWindow *win, const char *dir)
{
  char step[G_ASCII_DTOSTR_BUF_SIZE];
  g_autofree char *js = NULL;
  int sign = !strcmp (dir, "down") || !strcmp (dir, "right") ? 1 : -1;
  gboolean vertical = !strcmp (dir, "down") || !strcmp (dir, "up");

  g_ascii_dtostr (step, sizeof step, win->cfg->scroll_step);
  /* Before nav.js is in the page (early in a load) just scroll. */
  js = g_strdup_printf ("typeof KbNav!=='undefined'?KbNav.move('%s',%s):"
                        "scrollBy(%s,%s)", dir, step,
                        vertical ? "0" : (sign > 0 ? "innerWidth/2" : "-innerWidth/2"),
                        vertical ? (sign > 0 ? "innerHeight*0.6" : "-innerHeight*0.6") : "0");
  nav_js (win->cur, js);
}

static void
browse_action (KbWindow *win, KbAction a)
{
  KbTab *t = win->cur;

  win->back_exit_armed = a == KB_ACTION_BACK || a == KB_ACTION_SOFT_RIGHT || a == KB_ACTION_GO_BACK
                         ? win->back_exit_armed : 0;
  switch (a) {
  case KB_ACTION_UP: browse_move (win, "up"); break;
  case KB_ACTION_DOWN: browse_move (win, "down"); break;
  case KB_ACTION_LEFT: browse_move (win, "left"); break;
  case KB_ACTION_RIGHT: browse_move (win, "right"); break;
  case KB_ACTION_SELECT:
    if (win->mode == MODE_POINTER)
      pointer_click (win);
    else
      run_js (t, "typeof KbNav!=='undefined'&&KbNav.activate()");
    break;
  case KB_ACTION_SOFT_LEFT:
  case KB_ACTION_MENU: show_list (win, LIST_MENU); break;
  case KB_ACTION_SOFT_RIGHT:
  case KB_ACTION_BACK:
  case KB_ACTION_GO_BACK: go_back (win); break;
  case KB_ACTION_GO_FORWARD:
    if (t && webkit_web_view_can_go_forward (t->view))
      webkit_web_view_go_forward (t->view);
    break;
  case KB_ACTION_RELOAD: reload (win); break;
  case KB_ACTION_ADDRESS: show_address (win); break;
  case KB_ACTION_BOOKMARKS: show_list (win, LIST_BOOKMARKS); break;
  case KB_ACTION_HISTORY: show_list (win, LIST_HISTORY); break;
  case KB_ACTION_TABS: show_list (win, LIST_TABS); break;
  case KB_ACTION_PAGE_UP:
    nav_js (t, "typeof KbNav!=='undefined'?KbNav.scrollPage(-0.9):scrollBy(0,-innerHeight*0.9)");
    break;
  case KB_ACTION_PAGE_DOWN:
    nav_js (t, "typeof KbNav!=='undefined'?KbNav.scrollPage(0.9):scrollBy(0,innerHeight*0.9)");
    break;
  case KB_ACTION_TOP: run_js (t, "typeof KbNav!=='undefined'?KbNav.scrollEdge(false):scrollTo(0,0)"); break;
  case KB_ACTION_BOTTOM:
    run_js (t, "typeof KbNav!=='undefined'?KbNav.scrollEdge(true):scrollTo(0,document.documentElement.scrollHeight)");
    break;
  case KB_ACTION_ZOOM_IN: zoom_step (win, 1); break;
  case KB_ACTION_ZOOM_OUT: zoom_step (win, -1); break;
  case KB_ACTION_ZOOM_RESET: zoom_step (win, 0); break;
  case KB_ACTION_POINTER_TOGGLE: set_mode (win, win->mode == MODE_POINTER ? MODE_LINK : MODE_POINTER); break;
  case KB_ACTION_NEW_TAB: new_tab (win); break;
  case KB_ACTION_NEXT_TAB:
    if (win->tabs->len > 1) {
      guint i = 0;
      g_ptr_array_find (win->tabs, t, &i);
      tab_select (win, g_ptr_array_index (win->tabs, (i + 1) % win->tabs->len));
    }
    break;
  case KB_ACTION_CLOSE_TAB: if (t) tab_close (win, t); break;
  case KB_ACTION_ADD_BOOKMARK: add_bookmark (win); break;
  case KB_ACTION_IMAGES_TOGGLE: toggle_images (win); break;
  case KB_ACTION_QUIT: gtk_window_close (GTK_WINDOW (win)); break;
  case KB_ACTION_NONE:
  case KB_N_ACTIONS:
    break;
  }
}

/* ----------------------------------------------------------------- keys */

static int
dir_dx (KbAction a)
{
  return a == KB_ACTION_LEFT ? -1 : a == KB_ACTION_RIGHT ? 1 : 0;
}

static int
dir_dy (KbAction a)
{
  return a == KB_ACTION_UP ? -1 : a == KB_ACTION_DOWN ? 1 : 0;
}

static gboolean
browse_key (KbWindow *win, KbAction a, guint state)
{
  KbTab *t = win->cur;

  if (tab_editing (t)) {
    /* A text field has focus: keys belong to it, except the soft keys,
     * shortcuts with Ctrl/Alt, and Up/Down to leave a one-line field. */
    switch (a) {
    case KB_ACTION_SOFT_LEFT:
    case KB_ACTION_MENU:
      browse_action (win, KB_ACTION_MENU);
      return TRUE;
    case KB_ACTION_SOFT_RIGHT:
      run_js (t, "typeof KbNav!=='undefined'?KbNav.blur():document.activeElement.blur()");
      return TRUE;
    case KB_ACTION_UP:
    case KB_ACTION_DOWN:
      if (t->multiline)
        return FALSE;
      browse_action (win, a);
      return TRUE;
    default:
      if (a != KB_ACTION_NONE && (state & (GDK_CONTROL_MASK | GDK_ALT_MASK))) {
        browse_action (win, a);
        return TRUE;
      }
      return FALSE;
    }
  }

  if (win->mode == MODE_POINTER && (dir_dx (a) || dir_dy (a))) {
    pointer_press (win, dir_dx (a), dir_dy (a));
    return TRUE;
  }
  if (a == KB_ACTION_NONE)
    return FALSE;
  browse_action (win, a);
  return TRUE;
}

/* Handles an action in whatever page is showing. Returns FALSE when the
 * key should go on to the focused widget (a text field, the web page). */
static gboolean
dispatch_action (KbWindow *win, KbAction a, guint state)
{
  const char *page = gtk_stack_get_visible_child_name (GTK_STACK (win->main_stack));

  if (!g_strcmp0 (page, "browse"))
    return browse_key (win, a, state);

  if (!g_strcmp0 (page, "list")) {
    int i = list_selected (win);
    int n = win->list_ids->len;
    switch (a) {
    case KB_ACTION_UP: list_select_index (win, i <= 0 ? n - 1 : i - 1); return TRUE;
    case KB_ACTION_DOWN: list_select_index (win, i >= n - 1 ? 0 : i + 1); return TRUE;
    case KB_ACTION_PAGE_UP: list_select_index (win, MAX (0, i - 8)); return TRUE;
    case KB_ACTION_PAGE_DOWN: list_select_index (win, MIN (n - 1, i + 8)); return TRUE;
    case KB_ACTION_SELECT: list_activate (win); return TRUE;
    case KB_ACTION_SOFT_LEFT: list_soft_left (win); return TRUE;
    case KB_ACTION_SOFT_RIGHT:
    case KB_ACTION_BACK:
    case KB_ACTION_MENU:
      list_back (win);
      return TRUE;
    default:
      if (win->list_kind == LIST_MENU && a != KB_ACTION_NONE &&
          a != KB_ACTION_LEFT && a != KB_ACTION_RIGHT) {
        /* A shortcut pressed in the menu does what it says. */
        show_browse (win);
        browse_action (win, a);
      }
      return TRUE;
    }
  }

  if (!g_strcmp0 (page, "address")) {
    switch (a) {
    case KB_ACTION_SELECT: address_go (win); return TRUE;
    case KB_ACTION_UP: address_move (win, -1); return TRUE;
    case KB_ACTION_DOWN: address_move (win, 1); return TRUE;
    case KB_ACTION_SOFT_LEFT:
      gtk_editable_set_text (GTK_EDITABLE (win->entry), "");
      gtk_widget_grab_focus (win->entry);
      return TRUE;
    case KB_ACTION_SOFT_RIGHT: show_browse (win); return TRUE;
    case KB_ACTION_BACK:
      if (!gtk_widget_has_focus (win->entry)) {
        address_move (win, -100);
        return TRUE;
      }
      if (!*gtk_editable_get_text (GTK_EDITABLE (win->entry))) {
        show_browse (win);
        return TRUE;
      }
      return FALSE;
    default:
      return FALSE;
    }
  }

  if (!g_strcmp0 (page, "dialog")) {
    gboolean alert = win->dialog && webkit_script_dialog_get_dialog_type (win->dialog) == WEBKIT_SCRIPT_DIALOG_ALERT;
    switch (a) {
    case KB_ACTION_SELECT: dialog_finish (win, TRUE); return TRUE;
    case KB_ACTION_SOFT_LEFT:
      if (!alert)
        dialog_finish (win, FALSE);
      return TRUE;
    case KB_ACTION_SOFT_RIGHT: dialog_finish (win, alert); return TRUE;
    case KB_ACTION_BACK:
      if (gtk_widget_get_visible (win->dlg_entry) && *gtk_editable_get_text (GTK_EDITABLE (win->dlg_entry)))
        return FALSE;
      dialog_finish (win, alert);
      return TRUE;
    default:
      return FALSE;
    }
  }
  return FALSE;
}

static gboolean
on_key_pressed (GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state, KbWindow *win)
{
  return dispatch_action (win, kb_keymap_lookup (win->cfg->keymap, keyval, state), state);
}

static gboolean
release_cb (gpointer data)
{
  KbWindow *win = data;
  pointer_release (win, win->held_dx, 0);
  pointer_release (win, 0, win->held_dy);
  return G_SOURCE_REMOVE;
}

void
kb_window_do_action (KbWindow *win, KbAction a)
{
  /* As if the key were pressed; a D-pad key in pointer mode is held 300 ms. */
  if (dispatch_action (win, a, 0) && win->mode == MODE_POINTER && win->pointer_timer)
    g_timeout_add (300, release_cb, win);
}

static void
on_key_released (GtkEventControllerKey *c, guint keyval, guint keycode, GdkModifierType state, KbWindow *win)
{
  KbAction a = kb_keymap_lookup (win->cfg->keymap, keyval, state);
  if (win->mode == MODE_POINTER && (dir_dx (a) || dir_dy (a)))
    pointer_release (win, dir_dx (a), dir_dy (a));
}

/* ------------------------------------------------------------ test mode */

static void
run_next_test_action (KbWindow *win)
{
  char **acts = win->test.run_actions;
  const char *name;

  if (!acts || !acts[win->test_step]) {
    gtk_window_close (GTK_WINDOW (win));
    return;
  }
  name = acts[win->test_step++];
  if (g_str_has_prefix (name, "wait")) {
    /* "wait" pauses one extra step */
  } else if (g_str_has_prefix (name, "open:")) {
    kb_window_open (win, name + 5);
  } else {
    KbAction a = kb_action_from_name (name);
    if (a == KB_ACTION_NONE)
      g_printerr ("unknown action in --run-actions: %s\n", name);
    else
      kb_window_do_action (win, a);
  }
  if (win->test.print_focus && win->cur) {
    printf ("action: %s\n", name);
    fflush (stdout);
    win->test_print_busy = TRUE;
    run_js_full (win->cur, "typeof KbNav!=='undefined'?KbNav.describe():'(no nav)'", FALSE, TRUE);
  }
  g_timeout_add (win->test.action_delay, test_step_cb, win);
}

/* ---------------------------------------------------------- uri scheme */

static void
keypad_scheme (WebKitURISchemeRequest *req, gpointer data)
{
  KbWindow *win = data;
  const char *path = webkit_uri_scheme_request_get_path (req);
  g_autofree char *html = NULL;
  g_autoptr (GInputStream) s = NULL;
  gsize len;

  if (g_strcmp0 (path, "start") && g_strcmp0 (path, "")) {
    g_autoptr (GError) e = g_error_new (G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "%s", _("No such page"));
    webkit_uri_scheme_request_finish_error (req, e);
    return;
  }
  {
    g_autofree char *ak = key_label (win, KB_ACTION_ADDRESS);
    g_autofree char *bk = key_label (win, KB_ACTION_BOOKMARKS);
    html = kb_page_start (win->bookmarks, ak, bk);
  }
  len = strlen (html);
  s = g_memory_input_stream_new_from_data (g_steal_pointer (&html), len, g_free);
  webkit_uri_scheme_request_finish (req, s, len, "text/html");
}

/* -------------------------------------------------------------- setup */

static void
set_feature (WebKitSettings *s, const char *id, gboolean on)
{
  WebKitFeatureList *l = webkit_settings_get_all_features ();
  for (gsize i = 0; i < webkit_feature_list_get_length (l); i++) {
    WebKitFeature *f = webkit_feature_list_get (l, i);
    if (!g_strcmp0 (webkit_feature_get_identifier (f), id)) {
      webkit_settings_set_feature_enabled (s, f, on);
      break;
    }
  }
  webkit_feature_list_unref (l);
}

static void
setup_engine (KbWindow *win)
{
  KbConfig *cfg = win->cfg;
  WebKitMemoryPressureSettings *mps;
  g_autofree char *data_dir = g_build_filename (g_get_user_data_dir (), "keypad-browser", NULL);
  g_autofree char *cache_dir = g_build_filename (g_get_user_cache_dir (), "keypad-browser", NULL);
  g_autofree char *cookies = g_build_filename (data_dir, "cookies.sqlite", NULL);
  WebKitCookieManager *cm;

  /* Memory: a limit on the web process makes WebKit release caches early
   * and, as a last resort, kill a runaway page instead of the phone. */
  mps = webkit_memory_pressure_settings_new ();
  if (cfg->web_memory_limit)
    webkit_memory_pressure_settings_set_memory_limit (mps, cfg->web_memory_limit);
  win->context = g_object_new (WEBKIT_TYPE_WEB_CONTEXT, "memory-pressure-settings", mps, NULL);
  webkit_memory_pressure_settings_free (mps);
  mps = webkit_memory_pressure_settings_new ();
  webkit_memory_pressure_settings_set_memory_limit (mps, 150);
  webkit_network_session_set_memory_pressure_settings (mps);
  webkit_memory_pressure_settings_free (mps);

  webkit_web_context_set_cache_model (win->context, WEBKIT_CACHE_MODEL_DOCUMENT_VIEWER);
  webkit_web_context_register_uri_scheme (win->context, "keypad", keypad_scheme, win, NULL);
  webkit_web_context_set_spell_checking_enabled (win->context, FALSE);

  win->session = webkit_network_session_new (data_dir, cache_dir);
  cm = webkit_network_session_get_cookie_manager (win->session);
  g_mkdir_with_parents (data_dir, 0700);
  webkit_cookie_manager_set_persistent_storage (cm, cookies, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
  webkit_cookie_manager_set_accept_policy (cm, WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
  g_signal_connect_object (win->session, "download-started", G_CALLBACK (on_download_started), win, 0);

  win->settings = webkit_settings_new ();
  webkit_settings_set_user_agent (win->settings, cfg->user_agent && *cfg->user_agent ? cfg->user_agent : DEFAULT_UA);
  webkit_settings_set_auto_load_images (win->settings, cfg->load_images);
  webkit_settings_set_enable_javascript (win->settings, cfg->javascript);
  if (cfg->minimum_font_size)
    webkit_settings_set_minimum_font_size (win->settings, cfg->minimum_font_size);
  webkit_settings_set_hardware_acceleration_policy (win->settings, cfg->hardware_acceleration
                                                    ? WEBKIT_HARDWARE_ACCELERATION_POLICY_ALWAYS
                                                    : WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
  webkit_settings_set_enable_smooth_scrolling (win->settings, FALSE);
  webkit_settings_set_enable_webgl (win->settings, FALSE);
  webkit_settings_set_enable_webaudio (win->settings, FALSE);
  webkit_settings_set_media_playback_requires_user_gesture (win->settings, TRUE);
  webkit_settings_set_enable_page_cache (win->settings, FALSE);
  webkit_settings_set_enable_back_forward_navigation_gestures (win->settings, FALSE);
  webkit_settings_set_enable_developer_extras (win->settings, FALSE);
  webkit_settings_set_javascript_can_open_windows_automatically (win->settings, FALSE);
  /* One web process for all tabs. */
  set_feature (win->settings, "UsesSingleWebProcess", TRUE);
  set_feature (win->settings, "ProcessSwapOnCrossSiteNavigation", FALSE);
}

static GtkWidget *
softkey_label (const char *cls, float xalign)
{
  GtkWidget *l = gtk_label_new ("");
  gtk_label_set_xalign (GTK_LABEL (l), xalign);
  gtk_label_set_ellipsize (GTK_LABEL (l), PANGO_ELLIPSIZE_END);
  gtk_widget_add_css_class (l, cls);
  return l;
}

static void
build_ui (KbWindow *win)
{
  GtkWidget *vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  GtkWidget *browse = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *sk = gtk_center_box_new ();
  GtkEventController *kc, *mc;
  GtkWidget *w, *sc;

  gtk_widget_add_css_class (GTK_WIDGET (win), "kb-window");

  /* top bar: [!] title [2/3] and a thin progress line */
  gtk_widget_add_css_class (bar, "kb-titlebar");
  win->sec_label = gtk_label_new ("!");
  gtk_widget_add_css_class (win->sec_label, "kb-insecure");
  win->title_label = gtk_label_new ("");
  gtk_label_set_ellipsize (GTK_LABEL (win->title_label), PANGO_ELLIPSIZE_END);
  gtk_label_set_xalign (GTK_LABEL (win->title_label), 0);
  gtk_widget_set_hexpand (win->title_label, TRUE);
  win->tabs_label = gtk_label_new ("");
  gtk_widget_add_css_class (win->tabs_label, "kb-tabcount");
  gtk_box_append (GTK_BOX (bar), win->sec_label);
  gtk_box_append (GTK_BOX (bar), win->title_label);
  gtk_box_append (GTK_BOX (bar), win->tabs_label);
  win->progress = gtk_progress_bar_new ();
  gtk_widget_add_css_class (win->progress, "kb-progress");

  /* page area: tabs, the pointer overlay and toasts */
  win->tab_stack = gtk_stack_new ();
  gtk_widget_set_vexpand (win->tab_stack, TRUE);
  win->overlay = gtk_overlay_new ();
  gtk_overlay_set_child (GTK_OVERLAY (win->overlay), win->tab_stack);
  win->cursor_area = gtk_drawing_area_new ();
  gtk_widget_set_can_target (win->cursor_area, FALSE);
  gtk_widget_set_can_focus (win->cursor_area, FALSE);
  gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (win->cursor_area), cursor_draw, win, NULL);
  g_signal_connect (win->cursor_area, "resize", G_CALLBACK (cursor_resize), win);
  gtk_overlay_add_overlay (GTK_OVERLAY (win->overlay), win->cursor_area);
  win->toast = gtk_label_new ("");
  gtk_label_set_wrap (GTK_LABEL (win->toast), TRUE);
  gtk_widget_add_css_class (win->toast, "kb-toast");
  gtk_widget_set_halign (win->toast, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (win->toast, GTK_ALIGN_END);
  gtk_widget_set_can_target (win->toast, FALSE);
  gtk_widget_set_visible (win->toast, FALSE);
  gtk_overlay_add_overlay (GTK_OVERLAY (win->overlay), win->toast);
  mc = gtk_event_controller_motion_new ();
  gtk_event_controller_set_propagation_phase (mc, GTK_PHASE_CAPTURE);
  g_signal_connect (mc, "motion", G_CALLBACK (real_pointer_motion), win);
  gtk_widget_add_controller (win->overlay, mc);

  gtk_box_append (GTK_BOX (browse), bar);
  gtk_box_append (GTK_BOX (browse), win->progress);
  gtk_box_append (GTK_BOX (browse), win->overlay);

  win->main_stack = gtk_stack_new ();
  gtk_widget_set_vexpand (win->main_stack, TRUE);
  gtk_stack_add_named (GTK_STACK (win->main_stack), browse, "browse");

  /* list page (menu, bookmarks, history, tabs, select options...) */
  w = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  win->list_title = gtk_label_new ("");
  gtk_label_set_xalign (GTK_LABEL (win->list_title), 0);
  gtk_widget_add_css_class (win->list_title, "kb-titlebar");
  win->listbox = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (win->listbox), GTK_SELECTION_SINGLE);
  gtk_widget_add_css_class (win->listbox, "kb-list");
  sc = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (sc), win->listbox);
  gtk_widget_set_vexpand (sc, TRUE);
  gtk_box_append (GTK_BOX (w), win->list_title);
  gtk_box_append (GTK_BOX (w), sc);
  gtk_stack_add_named (GTK_STACK (win->main_stack), w, "list");

  /* address page */
  w = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  {
    GtkWidget *l = gtk_label_new (_("Address or search"));
    gtk_label_set_xalign (GTK_LABEL (l), 0);
    gtk_widget_add_css_class (l, "kb-titlebar");
    gtk_box_append (GTK_BOX (w), l);
  }
  win->entry = gtk_entry_new ();
  gtk_entry_set_input_purpose (GTK_ENTRY (win->entry), GTK_INPUT_PURPOSE_URL);
  gtk_entry_set_input_hints (GTK_ENTRY (win->entry), GTK_INPUT_HINT_NO_SPELLCHECK | GTK_INPUT_HINT_LOWERCASE);
  gtk_widget_add_css_class (win->entry, "kb-entry");
  g_signal_connect_swapped (win->entry, "changed", G_CALLBACK (refresh_suggestions), win);
  g_signal_connect_swapped (win->entry, "activate", G_CALLBACK (address_go), win);
  gtk_box_append (GTK_BOX (w), win->entry);
  win->suggest_box = gtk_list_box_new ();
  gtk_widget_add_css_class (win->suggest_box, "kb-list");
  sc = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (sc), win->suggest_box);
  gtk_widget_set_vexpand (sc, TRUE);
  gtk_box_append (GTK_BOX (w), sc);
  gtk_stack_add_named (GTK_STACK (win->main_stack), w, "address");

  /* script dialog page */
  w = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_add_css_class (w, "kb-dialog");
  win->dlg_label = gtk_label_new ("");
  gtk_label_set_wrap (GTK_LABEL (win->dlg_label), TRUE);
  gtk_label_set_wrap_mode (GTK_LABEL (win->dlg_label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign (GTK_LABEL (win->dlg_label), 0);
  gtk_widget_set_focusable (win->dlg_label, TRUE);
  sc = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (sc), win->dlg_label);
  gtk_widget_set_vexpand (sc, TRUE);
  win->dlg_entry = gtk_entry_new ();
  gtk_box_append (GTK_BOX (w), sc);
  gtk_box_append (GTK_BOX (w), win->dlg_entry);
  gtk_stack_add_named (GTK_STACK (win->main_stack), w, "dialog");

  /* soft-key bar */
  gtk_widget_add_css_class (sk, "kb-softkeys");
  win->sk_left = softkey_label ("kb-sk-left", 0);
  win->sk_center = softkey_label ("kb-sk-center", 0.5);
  win->sk_right = softkey_label ("kb-sk-right", 1);
  gtk_widget_set_hexpand (win->sk_left, TRUE);
  gtk_widget_set_hexpand (win->sk_right, TRUE);
  gtk_center_box_set_start_widget (GTK_CENTER_BOX (sk), win->sk_left);
  gtk_center_box_set_center_widget (GTK_CENTER_BOX (sk), win->sk_center);
  gtk_center_box_set_end_widget (GTK_CENTER_BOX (sk), win->sk_right);

  gtk_box_append (GTK_BOX (vbox), win->main_stack);
  gtk_box_append (GTK_BOX (vbox), sk);
  win->sk_bar = sk;
  gtk_window_set_child (GTK_WINDOW (win), vbox);

  kc = gtk_event_controller_key_new ();
  gtk_event_controller_set_propagation_phase (kc, GTK_PHASE_CAPTURE);
  g_signal_connect (kc, "key-pressed", G_CALLBACK (on_key_pressed), win);
  g_signal_connect (kc, "key-released", G_CALLBACK (on_key_released), win);
  gtk_widget_add_controller (GTK_WIDGET (win), kc);
}

static void
kb_window_dispose (GObject *o)
{
  KbWindow *win = KB_WINDOW (o);

  g_clear_pointer (&win->softkeys, kb_softkeys_free);
  if (win->history_save_id) {
    g_source_remove (win->history_save_id);
    save_history_cb (win);
  }
  pointer_stop (win);
  g_clear_handle_id (&win->hover_timer, g_source_remove);
  g_clear_handle_id (&win->toast_id, g_source_remove);
  if (win->dialog) {
    webkit_script_dialog_close (win->dialog);
    g_clear_pointer (&win->dialog, webkit_script_dialog_unref);
  }
  if (win->tabs) {
    for (guint i = 0; i < win->tabs->len; i++) {
      KbTab *t = g_ptr_array_index (win->tabs, i);
      if (t->view)
        g_signal_handlers_disconnect_by_data (t->view, t);
      g_signal_handlers_disconnect_by_data (t->ucm, t);
    }
  }
  G_OBJECT_CLASS (kb_window_parent_class)->dispose (o);
}

static void
kb_window_finalize (GObject *o)
{
  KbWindow *win = KB_WINDOW (o);

  if (win->tabs) {
    for (guint i = 0; i < win->tabs->len; i++)
      tab_free (g_ptr_array_index (win->tabs, i));
    g_ptr_array_unref (win->tabs);
  }
  g_ptr_array_unref (win->downloads);
  g_ptr_array_unref (win->suggest_urls);
  g_array_unref (win->list_ids);
  kb_store_free (win->bookmarks);
  kb_store_free (win->history);
  kb_store_free (win->site_ua);
  g_clear_object (&win->settings);
  g_clear_object (&win->session);
  g_clear_object (&win->context);
  g_strfreev (win->test.run_actions);
  G_OBJECT_CLASS (kb_window_parent_class)->finalize (o);
}

static void
kb_window_class_init (KbWindowClass *klass)
{
  GObjectClass *oc = G_OBJECT_CLASS (klass);
  oc->dispose = kb_window_dispose;
  oc->finalize = kb_window_finalize;
}

static void
kb_window_init (KbWindow *win)
{
  win->tabs = g_ptr_array_new ();
  win->downloads = g_ptr_array_new_with_free_func (g_object_unref);
  win->list_ids = g_array_new (FALSE, FALSE, sizeof (int));
  win->suggest_urls = g_ptr_array_new_with_free_func (g_free);
  win->base_zoom = 1.0;
  win->user_zoom = 1.0;
  win->t_start = g_get_monotonic_time ();
}

/* The shell's soft-key bar appeared or went away: use ours only without it. */
static void
softkeys_changed (gpointer data)
{
  KbWindow *win = data;
  if (win->sk_bar)
    gtk_widget_set_visible (win->sk_bar, !kb_softkeys_connected (win->softkeys));
  update_softkeys (win);
}

static void
on_active (GtkWindow *w, GParamSpec *ps, gpointer data)
{
  KbWindow *win = KB_WINDOW (w);
  if (win->softkeys)
    kb_softkeys_set_active (win->softkeys, gtk_window_is_active (w));
}

KbWindow *
kb_window_new (GtkApplication *app, KbConfig *cfg, const KbTestOptions *test)
{
  KbWindow *win = g_object_new (KB_TYPE_WINDOW, "application", app, NULL);
  g_autofree char *bpath = g_build_filename (g_get_user_data_dir (), "keypad-browser", "bookmarks.tsv", NULL);
  g_autofree char *hpath = g_build_filename (g_get_user_data_dir (), "keypad-browser", "history.tsv", NULL);
  g_autofree char *upath = g_build_filename (g_get_user_data_dir (), "keypad-browser", "site-ua.tsv", NULL);
  g_autoptr (GError) e = NULL;

  win->cfg = cfg;
  {
    static gboolean css_done;
    if (!css_done) {
      GtkCssProvider *p = gtk_css_provider_new ();
      gtk_css_provider_load_from_resource (p, "/org/keypadbrowser/style.css");
      gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (p),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
      g_object_unref (p);
      css_done = TRUE;
    }
  }
  if (test) {
    win->test = *test;
    win->test.run_actions = g_strdupv (test->run_actions);
    if (!win->test.action_delay)
      win->test.action_delay = 800;
  }
  win->site_ua = kb_store_new (upath, 0);
  if (!kb_store_load (win->site_ua, &e)) {
    g_warning ("site UA: %s", e->message);
    g_clear_error (&e);
  }
  win->bookmarks = kb_store_new (bpath, 0);
  win->history = kb_store_new (hpath, cfg->history_size);
  if (!kb_store_load (win->bookmarks, &e)) {
    g_warning ("bookmarks: %s", e->message);
    g_clear_error (&e);
  }
  if (!kb_store_load (win->history, &e))
    g_warning ("history: %s", e->message);

  setup_engine (win);
  load_state (win);
  build_ui (win);
  gtk_window_set_title (GTK_WINDOW (win), _("Keypad Browser"));
  gtk_window_set_decorated (GTK_WINDOW (win), cfg->decorated);
  gtk_window_set_default_size (GTK_WINDOW (win), 240, 320);
  if (cfg->fullscreen)
    gtk_window_fullscreen (GTK_WINDOW (win));

  if (cfg->system_softkeys) {
    const char *rt = g_get_user_runtime_dir ();
    g_autofree char *path = g_build_filename (rt, "bananui-softkeys", NULL);
    const char *id = g_application_get_application_id (G_APPLICATION (app));
    win->softkeys = kb_softkeys_new (id ? id : "keypad-browser", path, softkeys_changed, win);
    kb_softkeys_set_title (win->softkeys, gtk_window_get_title (GTK_WINDOW (win)));
    g_signal_connect (win, "notify::is-active", G_CALLBACK (on_active), NULL);
  }
  gtk_widget_set_visible (win->sk_bar, !kb_softkeys_connected (win->softkeys));

  tab_select (win, tab_new (win, NULL));
  return win;
}

void
kb_window_open (KbWindow *win, const char *uri)
{
  g_autofree char *u = NULL;

  if (!win->cur)
    return;
  u = kb_input_to_url (uri, win->cfg->search_url);
  if (!u)
    u = g_strdup (win->cfg->home);
  tab_load (win->cur, u, FALSE);
  gtk_widget_grab_focus (GTK_WIDGET (win->cur->view));
}
