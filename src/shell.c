/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#define G_LOG_DOMAIN "bsh-shell"

#include <stdio.h>
#include <gio/gio.h>
#include <bananui/bananui.h>
#ifdef SYSTEMD
#include <systemd/sd-daemon.h>
#endif
#include "bsh_wayland.h"
#include "shell.h"
#include "top_panel.h"
#include "homescreen.h"
#include "settings.h"
#include "launch_context.h"
#include "window_manager.h"
#include "input_method.h"

#define BANANUI_SHELL_APP_ID "de.abscue.obp.Bananui.Shell"

static gint app_command_line(GApplication *self, GVariantDict *options,
		struct bsh_shell *shell)
{
	return -1;
}

static void
notify_ready (struct bsh_shell *shell)
{
  BshWayland *wl = bsh_wayland_get_default ();
  struct phosh_private *pp = bsh_wayland_get_phosh_private (wl);

  bsh_session_manager_register (shell->session_manager,
                                BANANUI_SHELL_APP_ID,
                                g_getenv ("DESKTOP_AUTOSTART_ID"));
  g_unsetenv ("DESKTOP_AUTOSTART_ID");

#ifdef SYSTEMD
  sd_notify (0, "READY=1");
#endif

  /* notify compositor that we're ready */
 if (pp)
   phosh_private_set_shell_state (pp, PHOSH_PRIVATE_SHELL_STATE_UP);
}

static void
initialize_ui (struct bsh_shell *shell)
{
  if (shell->dialer)
    g_object_unref (shell->dialer);
  if (shell->top_panel)
    destroy_top_panel (shell->top_panel);
  if (shell->homescreen)
    destroy_homescreen (shell->homescreen);
  if (shell->settings)
    destroy_settings (shell->settings);

  shell->dialer = bsh_dialer_new (shell->primary_monitor->wl_output);
  if (!shell->dialer)
    g_error ("Failed to initialize dialer");
  shell->top_panel = create_top_panel (shell, shell->primary_monitor->wl_output, 30);
  if (!shell->top_panel)
    g_error ("Failed to initialize top panel");
  shell->homescreen = create_homescreen (shell, shell->primary_monitor->wl_output);
  if (!shell->homescreen)
    g_error ("Failed to initialize homescreen");
  shell->settings = create_settings (shell, shell->primary_monitor->wl_output);
  if (!shell->settings)
    g_error ("Failed to initialize settings");
}

static void
find_new_primary_monitor (struct bsh_shell *shell)
{
  int i, num = bsh_monitor_manager_get_num_monitors (shell->monitor_manager);

  if (num == 0)
    g_error ("No monitors available!");
  else
    g_debug ("Found %d monitors", num);

  for (i = 0; i < num; i++) {
    BshMonitor *tmp = bsh_monitor_manager_get_monitor (shell->monitor_manager, i);
    if (tmp != shell->primary_monitor && bsh_monitor_is_builtin (tmp)) {
      g_debug ("Setting primary monitor (%s)", tmp->name);
      shell->primary_monitor = tmp;
      return;
    }
  }

  shell->primary_monitor = bsh_monitor_manager_get_monitor (shell->monitor_manager, 0);
  g_debug ("Falling back to non-builtin primary monitor (%s)",
           shell->primary_monitor->name);
}

static void
on_monitor_added (struct bsh_shell *shell, BshMonitor *monitor)
{
  g_debug ("Monitor added (%s)", monitor->name);
}

static void
on_monitor_removed (struct bsh_shell *shell, BshMonitor *monitor)
{
  if (shell->primary_monitor == monitor) {
    g_debug ("Primary monitor removed (%s)", monitor->name);
    find_new_primary_monitor (shell);
    initialize_ui (shell);
  } else {
    g_debug ("Monitor removed (%s)", monitor->name);
  }
}

void
bsh_shell_set_primary_monitor (struct bsh_shell *shell, BshMonitor *monitor)
{
  if (shell->primary_monitor != monitor) {
    g_debug ("Setting primary monitor (%s)", monitor->name);
    shell->primary_monitor = monitor;
    initialize_ui (shell);
  }
}

static void app_activate(GApplication *app, struct bsh_shell *shell)
{
	if(shell->activated){
		return;
	}
	shell->activated = 1;
	g_application_hold(app); /* Shell should run forever */

	shell->disp = bGetWaylandDisplay(bGetDefaultDisplay());
	if(!shell->disp)
		g_error("Failed to get wayland display");

	shell->monitor_manager = bsh_monitor_manager_new(shell);
	if(!shell->monitor_manager)
		g_error("Failed to initialize monitor manager");

	g_signal_connect_swapped (shell->monitor_manager,
			"monitor-added",
			G_CALLBACK (on_monitor_added),
			shell);
	g_signal_connect_swapped (shell->monitor_manager,
			"monitor-removed",
			G_CALLBACK (on_monitor_removed),
			shell);
	bsh_wayland_roundtrip (bsh_wayland_get_default ());
	find_new_primary_monitor(shell);

	initialize_ui(shell);

	shell->session_manager = bsh_session_manager_new();
	if(!shell->session_manager)
		g_error("Failed to initialize session manager");
	shell->launch_context = bsh_launch_context_new(shell);
	if(!shell->launch_context)
		g_error("Failed to initialize launch context");
	shell->window_manager = create_window_manager(shell);
	if(!shell->window_manager)
		g_error("Failed to initialize window manager");
	shell->input_method = create_input_method(shell);
	if(!shell->input_method)
		g_error("Failed to initialize input method");

	homescreen_show(shell->homescreen);
	notify_ready(shell);
}

int main(int argc, char **argv)
{
	struct bsh_shell shell = {};

	bDefaultTheme(bLoadScript("themes/shell.ipt"));

	shell.app = g_application_new(BANANUI_SHELL_APP_ID,
			G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(shell.app, "activate",
			G_CALLBACK(app_activate), &shell);
	g_signal_connect(shell.app, "handle-local-options",
			G_CALLBACK(app_command_line), &shell);

	return g_application_run(shell.app, argc, argv);
}
