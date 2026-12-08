#pragma once
#include <glib.h>

typedef struct {
  guint64 id;
  char *purpose, *hints, *title, *text;
  guint maxlen;
} InputDialogRequest;

gboolean input_dialog_parse_edit(const char *line, InputDialogRequest *request);
void input_dialog_request_clear(InputDialogRequest *request);
char *input_dialog_escape(const char *text);
char *input_dialog_filter(const char *text, const char *purpose, guint maxlen);
guint input_dialog_utf16_length(const char *text);

typedef struct {
  gpointer owner;
  guint64 id;
} InputDialogState;
gboolean input_dialog_state_open(InputDialogState *state, gpointer owner, guint64 id);
gboolean input_dialog_state_cancel(InputDialogState *state, gpointer owner, guint64 id);
gboolean input_dialog_state_disconnect(InputDialogState *state, gpointer owner);
