/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "key_forward.h"
#include <linux/input-event-codes.h>

/* Keep the device defaults (including their aliases) unchanged. New bindings
 * use the first default code; the KYF31 side key has no generic default. */
static uint32_t canonical_key(uint32_t key, bDeviceRole role)
{
	static const uint32_t canonical[B_DEVICE_ROLE_COUNT] = {
		KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7,
		KEY_CAMERA, KEY_BACKSPACE, KEY_PICKUP_PHONE, KEY_HANGUP_PHONE,
		KEY_ENTER, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
		KEY_NUMERIC_STAR, KEY_NUMERIC_POUND,
		KEY_0, KEY_1, KEY_2, KEY_3, KEY_4,
		KEY_5, KEY_6, KEY_7, KEY_8, KEY_9
	};
	if (role < 0 || role >= B_DEVICE_ROLE_COUNT)
		return key;
	if ((role == B_DEVICE_SOFT_LEFT && key == KEY_KBD_LCD_MENU1) ||
	    (role == B_DEVICE_SOFT_RIGHT && key == KEY_KBD_LCD_MENU2) ||
	    (role == B_DEVICE_END && (key == KEY_END || key == KEY_POWER)) ||
	    (role == B_DEVICE_OK && (key == KEY_KPENTER || key == KEY_OK)) ||
	    (role == B_DEVICE_STAR && key == KEY_KPASTERISK) ||
	    (role >= B_DEVICE_0 && role <= B_DEVICE_9 &&
	     key == (uint32_t)(KEY_NUMERIC_0 + role - B_DEVICE_0)))
		return key;
	return canonical[role];
}

uint32_t bsh_forward_key(GHashTable *pressed, uint32_t key, gboolean down,
                         bDeviceRole role)
{
	gpointer value;
	if (g_hash_table_lookup_extended(pressed, GUINT_TO_POINTER(key), NULL, &value)) {
		uint32_t result = GPOINTER_TO_UINT(value);
		if (!down)
			g_hash_table_remove(pressed, GUINT_TO_POINTER(key));
		return result;
	}
	uint32_t result = canonical_key(key, role);
	if (down)
		g_hash_table_insert(pressed, GUINT_TO_POINTER(key), GUINT_TO_POINTER(result));
	return result;
}
