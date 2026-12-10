/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_SHORTCUTS_H
#define BSH_IM_SHORTCUTS_H

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* The shortcut keys of shell.ini (short press and hold), going home, ending an app. */
struct im_shortcuts *im_shortcuts_new(void);
void im_load_shortcuts(struct bsh_input_method *im);
void im_go_home(gpointer data);
void im_end_app(gpointer data);
bool im_shortcut_is(struct bsh_input_method *im, uint32_t key, const char *action);
bool im_hold_key(struct bsh_input_method *im, uint32_t key, bool down);
bool im_shortcut_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
