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
#define G_LOG_DOMAIN "keybinding-manager"

#include <stdlib.h>
#include <glib.h>
#include "shell.h"
#include "keybinding_manager.h"
#include "homescreen.h"
#include "screencopy-client-protocol.h"
#include "phosh-private-client-protocol.h"

struct bsh_keybinding_manager {
	struct bsh_shell *shell;
	struct phosh_private_keyboard_event *ppke;
	const char *homescreen_key;
	unsigned int homescreen_ok : 1;
	uint32_t homescreen_action_id;
	const char *overview_key;
	unsigned int overview_ok : 1;
	uint32_t overview_action_id;
};

static void handle_accelerator_activated(void *data,
		struct phosh_private_keyboard_event *ppke,
		uint32_t action_id, uint32_t timestamp)
{
	struct bsh_keybinding_manager *kbm = data;
	g_debug("activated [%d]", action_id);
	if(kbm->homescreen_ok && action_id == kbm->homescreen_action_id){
		homescreen_show(kbm->shell->homescreen);
	}
	else if(kbm->overview_ok && action_id == kbm->overview_action_id){
		homescreen_show_overview(kbm->shell->homescreen);
	}
}

static void handle_grab_success(void *data,
		struct phosh_private_keyboard_event *ppke,
		const char *accelerator, uint32_t action_id)
{
	struct bsh_keybinding_manager *kbm = data;
	g_debug("grab %s [%d]", accelerator, action_id);
	if(0 == strcmp(accelerator, kbm->homescreen_key)){
		kbm->homescreen_ok = 1;
		kbm->homescreen_action_id = action_id;
	}
	else if(0 == strcmp(accelerator, kbm->overview_key)){
		kbm->overview_ok = 1;
		kbm->overview_action_id = action_id;
	}
}

static void handle_grab_failed(void *data,
		struct phosh_private_keyboard_event *ppke,
		const char *accelerator, uint32_t error)
{
	g_debug("grab %s failed: error %d", accelerator, error);
}

static void handle_ungrab_failed(void *data,
		struct phosh_private_keyboard_event *ppke,
		uint32_t action_id, uint32_t error)
{
	g_debug("ungrab [%d] failed: error %d", action_id, error);
}

static void handle_ungrab_success(void *data,
		struct phosh_private_keyboard_event *ppke,
		uint32_t action_id)
{
	struct bsh_keybinding_manager *kbm = data;
	g_debug("ungrab [%d]", action_id);
	if(action_id == kbm->homescreen_action_id){
		kbm->homescreen_ok = 0;
	}
	else if(action_id == kbm->overview_action_id){
		kbm->overview_ok = 0;
	}
}

struct phosh_private_keyboard_event_listener
keyboard_event_listener = {
	.accelerator_activated_event = handle_accelerator_activated,
	.grab_failed_event = handle_grab_failed,
	.grab_success_event = handle_grab_success,
	.ungrab_failed_event = handle_ungrab_failed,
	.ungrab_success_event = handle_ungrab_success,
};

struct bsh_keybinding_manager *create_keybinding_manager(struct bsh_shell *shell)
{
	struct bsh_keybinding_manager *kbm =
		calloc(1, sizeof(struct bsh_keybinding_manager));
	/*
	 * TODO: phosh_private keyboard event listeners do not support arbitrary
	 * key combinations. This should be re-implemented using keyboard grabs.
	 */
	kbm->shell = shell;
	if(!shell->wl_interfaces.phosh_private) return kbm;
	kbm->ppke = phosh_private_get_keyboard_event(
			shell->wl_interfaces.phosh_private);
	phosh_private_keyboard_event_add_listener(kbm->ppke,
			&keyboard_event_listener, kbm);
	kbm->homescreen_key = "<Alt>Down";
	kbm->overview_key = "MenuKB";
	phosh_private_keyboard_event_grab_accelerator_request(kbm->ppke,
			kbm->homescreen_key);
	phosh_private_keyboard_event_grab_accelerator_request(kbm->ppke,
			kbm->overview_key);
	return kbm;
}
