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
#define G_LOG_DOMAIN "shell"

#include <stdio.h>
#include <gio/gio.h>
#include <bananui/bananui.h>
#include "screencopy-client-protocol.h"
#include "phosh-private-client-protocol.h"
#include "shell.h"
#include "top_panel.h"
#include "homescreen.h"
#include "launch_context.h"
#include "window_manager.h"
#include "input_method.h"
#include "registry.h"

static const char *app_class[] = {
	"shell",
	"settings",
	NULL
};

static gint app_command_line(GApplication *self, GVariantDict *options,
		struct bsh_shell *shell)
{
	return -1;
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

	shell->wl_interfaces.outputs = g_hash_table_new_full(
			g_direct_hash, g_direct_equal, NULL,
			(GDestroyNotify)wl_output_destroy);

	shell->registry = create_registry(shell);
	if(!shell->registry) g_error("Failed to initialize registry");

	/* registry sets shell->wl_interfaces */

	if(g_hash_table_size(shell->wl_interfaces.outputs) == 0)
		g_warning("No outputs found");

	if(!shell->wl_interfaces.phosh_private)
		g_warning("No phosh_private interface found");
	else {
	       	/* notify compositor that we're ready */
		phosh_private_set_shell_state(
				shell->wl_interfaces.phosh_private,
				PHOSH_PRIVATE_SHELL_STATE_UP);
	}

	shell->top_panel = create_top_panel(shell, NULL, 30);
	if(!shell->top_panel)
		g_error("Failed to initialize top panel");
	shell->homescreen = create_homescreen(shell, NULL);
	if(!shell->homescreen)
		g_error("Failed to initialize homescreen");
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
}

int main(int argc, char **argv)
{
	struct bsh_shell shell = {};

	bGlobalAppClass = app_class;

	shell.app = g_application_new("de.abscue.obp.Bananui.Shell",
			G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(shell.app, "activate",
			G_CALLBACK(app_activate), &shell);
	g_signal_connect(shell.app, "handle-local-options",
			G_CALLBACK(app_command_line), &shell);

	return g_application_run(shell.app, argc, argv);
}
