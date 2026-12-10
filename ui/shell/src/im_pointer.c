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
#define G_LOG_DOMAIN "bsh-input-method"

#include <glib.h>
#include "bsh_wayland.h"
#include "im_pointer.h"
#include "shell.h"

struct im_pointer {
	struct zwlr_virtual_pointer_v1 *virtual_pointer;
	uint32_t move_timestamp;
	unsigned int move_timeout;
	int move_x, move_y;
};

struct im_pointer *im_pointer_new(void)
{
	return g_new0(struct im_pointer, 1);
}

static gboolean vp_move_handler(gpointer user_data)
{
	BshShell *shell = bsh_shell_get_default();
	struct im_pointer *pointer = user_data;

	if (!pointer->virtual_pointer)
		return G_SOURCE_REMOVE;

	zwlr_virtual_pointer_v1_motion(pointer->virtual_pointer,
				       pointer->move_timestamp,
				       pointer->move_x * 1000,
				       pointer->move_y * 1000);
	zwlr_virtual_pointer_v1_frame(pointer->virtual_pointer);
	wl_display_flush(shell->disp);
	pointer->move_timestamp += 50;

	return G_SOURCE_CONTINUE;
}

static void vp_move_reschedule(struct im_pointer *pointer)
{
	if (!pointer->move_x && !pointer->move_y && pointer->move_timeout) {
		g_source_remove(pointer->move_timeout);
		pointer->move_timeout = 0;
	} else if (!pointer->move_timeout && (pointer->move_x || pointer->move_y)) {
		pointer->move_timeout = g_timeout_add(50, vp_move_handler, pointer);
	}
}

void vp_move_x(struct im_pointer *pointer, uint32_t time, int d)
{
	pointer->move_x = d;
	pointer->move_timestamp = time;
	vp_move_reschedule(pointer);
}

void vp_move_y(struct im_pointer *pointer, uint32_t time, int d)
{
	pointer->move_y = d;
	pointer->move_timestamp = time;
	vp_move_reschedule(pointer);
}

void vp_button(struct im_pointer *pointer, uint32_t time, uint32_t code, int pressed)
{
	BshShell *shell = bsh_shell_get_default();

	if (!pointer->virtual_pointer)
		return;

	zwlr_virtual_pointer_v1_button(pointer->virtual_pointer,
				       time, code, pressed
				       ? WL_POINTER_BUTTON_STATE_PRESSED
				       : WL_POINTER_BUTTON_STATE_RELEASED);
	zwlr_virtual_pointer_v1_frame(pointer->virtual_pointer);
	wl_display_flush(shell->disp);
}

void vp_enable(struct im_pointer *pointer)
{
	BshWayland *wl = bsh_wayland_get_default();
	if (pointer->virtual_pointer)
		return;
	pointer->virtual_pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(
			bsh_wayland_get_zwlr_virtual_pointer_manager_v1(wl),
			bsh_wayland_get_wl_seat(wl));
}

void vp_disable(struct im_pointer *pointer)
{
	g_clear_pointer(&pointer->virtual_pointer, zwlr_virtual_pointer_v1_destroy);
}
