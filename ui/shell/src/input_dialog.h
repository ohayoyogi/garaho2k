#pragma once
#include <glib.h>
#include <stdint.h>
struct _BshShell;
void input_dialog_start(struct _BshShell *shell);
void input_dialog_shutdown(void);
void input_dialog_cancel(void);
gboolean input_dialog_predictions_allowed(void);
gboolean input_dialog_ime_key(uint32_t key, gboolean down, gboolean composing);
