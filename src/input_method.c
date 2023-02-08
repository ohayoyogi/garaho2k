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
#define G_LOG_DOMAIN "input-method"

#include <glib.h>
#include "input-method-client-protocol.h"
#include "shell.h"
#include "top_panel.h"
#include "input_method.h"

enum im_status {
	IM_STATUS_CAPITALIZE,
	IM_STATUS_UPPERCASE,
	IM_STATUS_LOWERCASE,
	IM_STATUS_NUMERIC,
	IM_STATUS_PREDICTIVE
};

struct bsh_input_method {
	struct bsh_shell *shell;
	struct zwp_input_method_v2 *input_method;
	enum im_status status;
	uint32_t serial;
};

static const char *get_status_string(struct bsh_input_method *im)
{
	switch(im->status){
		case IM_STATUS_CAPITALIZE:
			return "Ab";
		case IM_STATUS_LOWERCASE:
			return "ab";
		case IM_STATUS_UPPERCASE:
			return "AB";
		case IM_STATUS_NUMERIC:
			return "12";
		case IM_STATUS_PREDICTIVE:
			return "T9";
	}
	return NULL;
}

static void handle_activate(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;
	g_debug("Activating");
	set_top_panel_input_method_status(im->shell->top_panel, get_status_string(im));
}

static void handle_deactivate(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;
	g_debug("Deactivating");
	set_top_panel_input_method_status(im->shell->top_panel, NULL);
}

static void handle_surrounding_text(void *data,
		struct zwp_input_method_v2 *input_method, const char *text,
		uint32_t cursor, uint32_t anchor)
{
	g_debug("Surrounding text: %s", text);
}

static void handle_text_change_cause(void *data,
		struct zwp_input_method_v2 *input_method, uint32_t cause)
{
}

static void handle_content_type(void *data,
		struct zwp_input_method_v2 *input_method,
		uint32_t hint, uint32_t purpose)
{
	g_debug("Content type: 0x%03x %u", hint, purpose);
}

static void handle_done(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;
	im->serial++;
}

static void handle_unavailable(void *data, struct zwp_input_method_v2 *input_method)
{
}

static const struct zwp_input_method_v2_listener input_method_listener = {
	.activate = handle_activate,
	.deactivate = handle_deactivate,
	.surrounding_text = handle_surrounding_text,
	.text_change_cause = handle_text_change_cause,
	.content_type = handle_content_type,
	.done = handle_done,
	.unavailable = handle_unavailable
};

struct bsh_input_method *create_input_method(struct bsh_shell *shell)
{
	struct bsh_input_method *im = calloc(1, sizeof(struct bsh_input_method));
	im->shell = shell;
	im->status = IM_STATUS_CAPITALIZE;
	im->input_method = zwp_input_method_manager_v2_get_input_method(
			im->shell->wl_interfaces.input_method_manager,
			im->shell->wl_interfaces.seat);
	zwp_input_method_v2_add_listener(im->input_method,
			&input_method_listener, im);
	return im;
}
