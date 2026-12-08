#include "input_dialog.h"
#include "input_dialog_server.h"
#include "input_method.h"
#include "layerwindow.h"
#include "shell.h"
#include "window_manager.h"
#include "text-input-unstable-v3-client-protocol.h"
#include <bananui/bananui.h>
#include <bananui/device.h>
#include <linux/input-event-codes.h>
#include <string.h>

typedef struct {
  BshShell *shell;
  InputDialogServer *server;
  bWindow *wnd;
  bCard *card;
  bSoftkeyPanel *softkeys;
  bInputWidget *input;
  bContent *counter;
  char *purpose, *app_id;
  guint maxlen;
  gboolean password, no_predict, handled_back;
  guint idle_action, idle_source;
} Dialog;
static Dialog dialog;

/* The library's debug messages include preedit and committed input. */
static GLogWriterOutput log_writer(GLogLevelFlags level, const GLogField *fields,
                                   gsize n_fields, gpointer data)
{
  if (level & G_LOG_LEVEL_DEBUG) {
    for (gsize i = 0; i < n_fields; i++) {
      if (!strcmp(fields[i].key, "GLIB_DOMAIN") && fields[i].value &&
          (!strcmp(fields[i].value, "bananui-input") || !strcmp(fields[i].value, "bananui-im")))
        return G_LOG_WRITER_HANDLED;
    }
  }
  return g_log_writer_default(level, fields, n_fields, data);
}
static gboolean has_hint(const char *hints, const char *hint)
{
  g_auto(GStrv) parts = g_strsplit(hints, ",", -1);
  return g_strv_contains((const gchar * const *)parts, hint);
}
static int changed(void *param, void *data)
{
  Dialog *d = data;
  bInputWidget *input = d->input;
  if (d->maxlen) {
    g_autofree char *counter = g_strdup_printf("%u/%u", input_dialog_utf16_length((const char *)param), d->maxlen);
    bSetText(d->counter, counter);
  }
  if (d->password) {
    const char *display = param;
    GString *masked = g_string_new(NULL);
    int cursor = input->cont->cursor, masked_cursor = 0;
    for (const char *p = display; *p; p = g_utf8_next_char(p)) {
      if (p - display < cursor) masked_cursor = masked->len + (g_utf8_get_char(p) == '\n' ? 1 : 3);
      g_string_append(masked, g_utf8_get_char(p) == '\n' ? "\n" : "●");
    }
    bSetText(input->cont, masked->str);
    input->cont->cursor = masked_cursor;
    g_string_free(masked, TRUE);
  }
  return 1;
}
static int render(void *param, void *data)
{
  Dialog *d = data;
  bRenderCard(d->wnd, d->card);
  bRenderCard(d->wnd, d->softkeys->card);
  return 1;
}
static gboolean pending_preedit(Dialog *d)
{
  return d->input && d->input->preedit && *d->input->preedit;
}
static gboolean act_idle(gpointer data)
{
  Dialog *d = data;
  guint action = d->idle_action; d->idle_action = 0; d->idle_source = 0;
  if (!d->wnd) return G_SOURCE_REMOVE;
  if (action == 1 && !pending_preedit(d)) {
    g_autofree char *text = input_dialog_filter(d->input->text, d->purpose, d->maxlen);
    input_dialog_server_done(d->server, text);
  } else if (action == 2) input_dialog_server_cancel(d->server);
  return G_SOURCE_REMOVE;
}
static void action(Dialog *d, guint which)
{
  if (!d->idle_action) { d->idle_action = which; d->idle_source = g_idle_add(act_idle, d); }
}
gboolean input_dialog_predictions_allowed(void)
{
  return !dialog.wnd || !dialog.no_predict;
}
gboolean input_dialog_ime_key(uint32_t key, gboolean down, gboolean composing)
{
  Dialog *d = &dialog;
  if (!d->wnd) return FALSE;
  if (key == KEY_BACKSPACE) {
    if (down && !composing && !*d->input->text && !pending_preedit(d)) {
      d->handled_back = TRUE; action(d, 2); return TRUE;
    }
    if (!down && d->handled_back) { d->handled_back = FALSE; return TRUE; }
    return FALSE;
  }
  if (key == KEY_F1 || key == KEY_F2 || key == KEY_KBD_LCD_MENU1 || key == KEY_KBD_LCD_MENU2 || key == KEY_HANGUP_PHONE || key == KEY_END || key == KEY_POWER) {
    if (down) {
      if (key == KEY_F1 || key == KEY_KBD_LCD_MENU1) { if (!composing && !pending_preedit(d)) action(d, 1); }
      else action(d, 2);
    }
    return TRUE;
  }
  return FALSE;
}
/* The widget stores UTF-8 offsets in the real text; the masked layout has
 * different byte lengths. Translate cursor positions when navigating it. */
static int masked_offset(const char *text, int offset)
{
  int masked = 0;
  for (const char *p = text; *p && p - text < offset; p = g_utf8_next_char(p))
    masked += g_utf8_get_char(p) == '\n' ? 1 : 3;
  return masked;
}
static int real_offset(const char *text, int offset)
{
  int masked = 0;
  const char *p = text;
  while (*p && masked < offset) {
    int width = g_utf8_get_char(p) == '\n' ? 1 : 3;
    if (masked + width > offset) break;
    masked += width;
    p = g_utf8_next_char(p);
  }
  return p - text;
}
static gboolean password_navigation(Dialog *d, xkb_keysym_t sym)
{
  bInputWidget *input = d->input;
  int cursor = input->cursor;
  if (!d->password || !input->active || pending_preedit(d)) return FALSE;
  if (sym == XKB_KEY_Left) {
    const char *p = g_utf8_find_prev_char(input->text, input->text + cursor);
    if (p) cursor = p - input->text;
  } else if (sym == XKB_KEY_Right) {
    if (input->text[cursor]) cursor = g_utf8_next_char(input->text + cursor) - input->text;
  } else if (sym == XKB_KEY_Up || sym == XKB_KEY_Down) {
    int line, x;
    if (!input->cont->lt || bGetLineXAtOffset(input->cont,
          masked_offset(input->text, cursor), &line, &x) < 0) return TRUE;
    line += sym == XKB_KEY_Up ? -1 : 1;
    if (line < 0 || line > bGetLastLine(input->cont)) return TRUE;
    int target = bGetOffsetAtLineX(input->cont, line, x);
    if (target >= 0) cursor = real_offset(input->text, target);
  } else return FALSE;
  input->cursor = cursor;
  input->cont->cursor = masked_offset(input->text, cursor);
  bReportInputMethodState(input->im, input->mode, input->flags,
                          input->text, cursor, cursor);
  bRequestFrame(d->wnd);
  return TRUE;
}
static int keydown(void *param, void *data)
{
  Dialog *d = data;
  bKeyEvent *event = param;
  if (password_navigation(d, event->sym)) return 0;
  if (event->sym == XKB_KEY_Return && !pending_preedit(d)) { action(d, 1); return 0; }
  if (bDeviceRoleMatches(B_DEVICE_SOFT_LEFT, event->keycode - 8) ||
      (event->sym == XKB_KEY_F1 && bDeviceRoleMatches(B_DEVICE_SOFT_LEFT, KEY_F1))) { if (!pending_preedit(d)) action(d, 1); return 0; }
  if (bDeviceRoleMatches(B_DEVICE_SOFT_RIGHT, event->keycode - 8) ||
      (event->sym == XKB_KEY_F2 && bDeviceRoleMatches(B_DEVICE_SOFT_RIGHT, KEY_F2)) || event->sym == BANANUI_KEY_EndCall) { action(d, 2); return 0; }
  if (event->sym == BANANUI_KEY_Back && !*d->input->text && !pending_preedit(d)) { action(d, 2); return 0; }
  return 1;
}
static int focus_in(void *param, void *data)
{
  Dialog *d = data;
  if (!d->card->has_focus) {
    bFocusBox(d->wnd, d->card, d->input->box);
    bFocusCard(d->wnd, d->card);
    bRegisterEventHandler(&d->wnd->keydown, keydown, d);
    bRequestFrame(d->wnd);
  }
  return 1;
}
static void close_dialog(gpointer data)
{
  Dialog *d = data;
  if (!d->wnd) return;
  if (d->idle_source) { g_source_remove(d->idle_source); d->idle_source = d->idle_action = 0; }
  if (d->card->has_focus) bUnfocusCard(d->wnd, d->card);
  bDestroyWindow(d->wnd); d->wnd = NULL;
  bsh_input_method_focus_gone(d->shell->input_method);
  bDestroyCard(d->card); g_free(d->card); d->card = NULL;
  bDestroySoftkeyPanel(d->softkeys); d->softkeys = NULL;
  d->input = NULL; d->counter = NULL; d->handled_back = FALSE;
  window_manager_focus_app_id(d->shell->window_manager, d->app_id);
  g_clear_pointer(&d->app_id, g_free);
  g_clear_pointer(&d->purpose, g_free);
}
static gboolean open_dialog(const InputDialogRequest *r, const char *app_id, gpointer data)
{
  Dialog *d = data;
  bBox *boxes[3] = {0};
  uint32_t hint = ZWP_TEXT_INPUT_V3_CONTENT_HINT_MULTILINE;
  uint32_t purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL;
  if (!strcmp(r->purpose, "number")) purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_DIGITS;
  else if (!strcmp(r->purpose, "decimal")) purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NUMBER;
  else if (!strcmp(r->purpose, "phone")) purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PHONE;
  else if (!strcmp(r->purpose, "email")) purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_EMAIL;
  else if (!strcmp(r->purpose, "url")) purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_URL;
  d->password = has_hint(r->hints, "password");
  d->no_predict = has_hint(r->hints, "no-predict") || d->password || has_hint(r->hints, "sensitive");
  if (!d->no_predict) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_COMPLETION | ZWP_TEXT_INPUT_V3_CONTENT_HINT_SPELLCHECK;
  if (has_hint(r->hints, "caps-sentence")) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_AUTO_CAPITALIZATION;
  if (has_hint(r->hints, "caps-word")) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_TITLECASE;
  if (has_hint(r->hints, "caps-all")) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_UPPERCASE;
  if (d->password) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT | ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA;
  if (has_hint(r->hints, "sensitive")) hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA;
  d->card = bBuildCard(bDefaultTheme(NULL), "shell input dialog", 3, boxes);
  d->softkeys = bCreateSoftkeyPanel();
  if (!d->card || !d->softkeys || !boxes[0] || !boxes[1] || !boxes[2]) goto fail;
  d->input = bCreateInputWidget("wrap-input", B_INPUT_MODE_NORMAL, B_INPUT_FLAG_MULTILINE_WRAP);
  if (!d->input) goto fail;
  bAddContent(boxes[0], bCreateText(*r->title ? r->title : "文字入力"));
  bAddBox(boxes[1], d->input->box);
  bAddContent(boxes[2], d->counter = bCreateText(""));
  bSetSoftkeyText(d->softkeys, "確定", "", "取消");
  d->purpose = g_strdup(r->purpose); d->app_id = g_strdup(app_id); d->maxlen = r->maxlen;
  bRegisterEventHandler(&d->input->change, changed, d);
  d->input->cursor = strlen(r->text);
  bSetInputText(d->input, r->text);
  d->wnd = bCreateTextInputLayerWindow("bananui input dialog",
      d->shell->primary_monitor->wl_output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 30,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
      ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 1, hint, purpose);
  if (!d->wnd) goto fail;
  bRegisterEventHandler(&d->wnd->redraw, render, d);
  bRegisterEventHandler(&d->wnd->focusin, focus_in, d);
  if (d->wnd->focused) focus_in(NULL, d);
  bRequestFrame(d->wnd);
  return TRUE;
fail:
  if (d->wnd) close_dialog(d);
  else {
    if (d->card) { bDestroyCard(d->card); g_free(d->card); d->card = NULL; }
    if (d->softkeys) { bDestroySoftkeyPanel(d->softkeys); d->softkeys = NULL; }
    d->input = NULL; d->counter = NULL;
    g_clear_pointer(&d->purpose, g_free); g_clear_pointer(&d->app_id, g_free);
  }
  return FALSE;
}
void input_dialog_start(BshShell *shell)
{
  GError *error = NULL;
  const char *runtime = g_getenv("XDG_RUNTIME_DIR");
  if (!runtime || !g_path_is_absolute(runtime)) {
    g_warning("XDG_RUNTIME_DIR is not an absolute path");
    return;
  }
  g_autofree char *path = g_build_filename(runtime, "bananui-input-dialog", NULL);
  dialog.shell = shell;
  g_log_set_writer_func(log_writer, NULL, NULL);
  dialog.server = input_dialog_server_new(path, open_dialog, close_dialog, &dialog, &error);
  if (!dialog.server) { g_warning("Cannot start input dialog server: %s", error->message); g_clear_error(&error); }
}
void input_dialog_cancel(void) { if (dialog.server) input_dialog_server_cancel(dialog.server); }
void input_dialog_shutdown(void) { g_clear_pointer(&dialog.server, input_dialog_server_free); }
