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
#define G_LOG_DOMAIN "registry"

#include <bananui/bananui.h>
#include "screencopy-client-protocol.h"
#include "phosh-private-client-protocol.h"
#include "foreign-toplevel-management-client-protocol.h"
#include "input-method-client-protocol.h"
#include "virtual-keyboard-client-protocol.h"
#include "shell.h"
#include "registry.h"

struct bsh_registry {
	struct bsh_shell *shell;
	struct wl_registry *wl_reg;
};

static void registry_handle_global(void *data,
		struct wl_registry *wl_reg, uint32_t name,
		const char *interface, uint32_t version)
{
	struct bsh_registry *reg = data;
	if(0 == strcmp(interface, "wl_output")){
		struct wl_output *output = wl_registry_bind(
				wl_reg, name, &wl_output_interface, 2);
		g_hash_table_insert(reg->shell->wl_interfaces.outputs,
				GINT_TO_POINTER(name), output);
	}
	else if(0 == strcmp(interface, "wl_seat")){
		reg->shell->wl_interfaces.seat = wl_registry_bind(
				wl_reg, name, &wl_seat_interface, 1);
	}
	else if(0 == strcmp(interface, "phosh_private")){
		reg->shell->wl_interfaces.phosh_private = wl_registry_bind(
				wl_reg, name, &phosh_private_interface, 6);
	}
	else if(0 == strcmp(interface,
				zwlr_foreign_toplevel_manager_v1_interface.name))
	{
		reg->shell->wl_interfaces.foreign_toplevel_manager =
			wl_registry_bind(
				wl_reg, name,
				&zwlr_foreign_toplevel_manager_v1_interface,
				2);
	}
	else if(0 == strcmp(interface, zwp_input_method_manager_v2_interface.name))
	{
		reg->shell->wl_interfaces.input_method_manager =
			wl_registry_bind(
				wl_reg, name,
				&zwp_input_method_manager_v2_interface,
				1);
	}
	else if(0 == strcmp(interface, zwp_virtual_keyboard_manager_v1_interface.name))
	{
		reg->shell->wl_interfaces.virtual_keyboard_manager =
			wl_registry_bind(
				wl_reg, name,
				&zwp_virtual_keyboard_manager_v1_interface,
				1);
	}
}

static void registry_handle_global_remove(void *data,
		struct wl_registry *wl_reg, uint32_t name)
{
	struct bsh_registry *reg = data;
	g_hash_table_remove(reg->shell->wl_interfaces.outputs,
			GINT_TO_POINTER(name));
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_handle_global,
	.global_remove = registry_handle_global_remove,
};

struct bsh_registry *create_registry(struct bsh_shell *shell)
{
	struct bsh_registry *reg = calloc(1, sizeof(struct bsh_registry));
	reg->shell = shell;
	reg->wl_reg = wl_display_get_registry(shell->disp);
	wl_registry_add_listener(reg->wl_reg, &registry_listener, reg);
	wl_display_roundtrip(shell->disp);
	return reg;
}
