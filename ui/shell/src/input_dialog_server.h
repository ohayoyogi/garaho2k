#pragma once
#include <gio/gio.h>
#include "input_dialog_protocol.h"

typedef struct InputDialogServer InputDialogServer;
typedef gboolean (*InputDialogOpenFunc)(const InputDialogRequest *, const char *, gpointer);
typedef void (*InputDialogCloseFunc)(gpointer);
InputDialogServer *input_dialog_server_new(const char *path, InputDialogOpenFunc open,
                                          InputDialogCloseFunc close, gpointer data,
                                          GError **error);
void input_dialog_server_free(InputDialogServer *server);
void input_dialog_server_done(InputDialogServer *server, const char *text);
void input_dialog_server_cancel(InputDialogServer *server);
