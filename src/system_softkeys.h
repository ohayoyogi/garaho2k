/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
struct wl_output;
struct bsh_system_softkeys;
#define BSH_SOFTKEY_HEIGHT 40
struct bsh_system_softkeys *system_softkeys_create(struct wl_output *output);
void system_softkeys_destroy(struct bsh_system_softkeys *bar);
void system_softkeys_set(struct bsh_system_softkeys *bar, const char *const labels[4]);
