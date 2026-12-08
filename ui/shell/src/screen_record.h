/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>

/* Starts recording the screen with wf-recorder, or stops and saves a running recording.
 * Videos go to the Files app's Videos folder. */
void bsh_screen_record_toggle(void);
gboolean bsh_screen_record_active(void);
