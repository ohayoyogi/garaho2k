/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-window.h - the browser window */
#pragma once

#include <gtk/gtk.h>
#include "kb-config.h"

G_BEGIN_DECLS

#define KB_TYPE_WINDOW (kb_window_get_type ())
G_DECLARE_FINAL_TYPE (KbWindow, kb_window, KB, WINDOW, GtkApplicationWindow)

typedef struct {
  char **run_actions;   /* scripted actions for tests, or NULL */
  gboolean print_focus; /* print the focused element after each action */
  gboolean print_timing;
  guint action_delay;   /* ms between scripted actions */
} KbTestOptions;

KbWindow *kb_window_new (GtkApplication *app, KbConfig *cfg, const KbTestOptions *test);
void      kb_window_open (KbWindow *win, const char *uri);
/* Runs an action as if its key had been pressed. */
void      kb_window_do_action (KbWindow *win, KbAction action);

G_END_DECLS
