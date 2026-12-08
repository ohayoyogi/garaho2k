/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>

/* Turns the keypad touch sensor off or back on, and says which it now is.
 * The state lives in TOUCHPAD_OFF_FLAG, which a udev rule turns into
 * LIBINPUT_IGNORE_DEVICE, so it survives restarts. */
#define TOUCHPAD_OFF_FLAG "/etc/bananui/touchpad-off"
void bsh_touchpad_toggle(void);
