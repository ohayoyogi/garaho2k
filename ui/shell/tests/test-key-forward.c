/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "key_forward.h"
#include <linux/input-event-codes.h>

static void check(GHashTable *pressed, uint32_t input, uint32_t expected)
{
	bDeviceRole role = bDeviceKeyRole(input);
	g_assert_cmpuint(bsh_forward_key(pressed, input, TRUE, role), ==, expected);
	g_assert_cmpuint(bsh_forward_key(pressed, input, FALSE, role), ==, expected);
}

int main(int argc, char **argv)
{
	g_assert_cmpint(argc, ==, 2);
	GHashTable *pressed = g_hash_table_new(g_direct_hash, g_direct_equal);
	if (g_str_equal(argv[1], "kyf31")) {
		for (uint32_t key = 0; key <= KEY_MAX; key++)
			check(pressed, key, key);
	} else {
		const uint32_t cases[][2] = {
			{KEY_F9, KEY_F1}, {KEY_F10, KEY_F2}, {KEY_F11, KEY_F3},
			{KEY_F12, KEY_F4}, {KEY_F13, KEY_F5}, {KEY_F14, KEY_F6},
			{KEY_F15, KEY_F7}, {KEY_F16, KEY_CAMERA}, {KEY_F17, KEY_BACKSPACE},
			{KEY_F18, KEY_ENTER}, {KEY_F19, KEY_1}, {KEY_F8, KEY_F8},
			{KEY_NUMERIC_2, KEY_NUMERIC_2}
		};
		for (guint i = 0; i < G_N_ELEMENTS(cases); i++)
			check(pressed, cases[i][0], cases[i][1]);
		/* A changed role, or a repeated down, must not change the release. */
		g_assert_cmpuint(bsh_forward_key(pressed, KEY_F9, TRUE, B_DEVICE_SOFT_LEFT), ==, KEY_F1);
		g_assert_cmpuint(bsh_forward_key(pressed, KEY_F9, TRUE, B_DEVICE_MAIL), ==, KEY_F1);
		g_assert_cmpuint(bsh_forward_key(pressed, KEY_F9, FALSE, B_DEVICE_NONE), ==, KEY_F1);
		check(pressed, KEY_F9, KEY_F1);
	}
	g_assert_cmpuint(g_hash_table_size(pressed), ==, 0);
	g_hash_table_unref(pressed);
	return 0;
}
