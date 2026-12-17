/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>

/* Starts recording the screen with wf-recorder, or stops and saves a running recording.
 * Videos go to the Files app's Videos folder. */
void bsh_screen_record_toggle(void);
gboolean bsh_screen_record_active(void);
gboolean bsh_screen_record_keep_lit(void);
void bsh_screen_record_lid(gboolean closed);
void bsh_screen_record_lid_unavailable(void);
gboolean bsh_screen_record_recover(gpointer data);
