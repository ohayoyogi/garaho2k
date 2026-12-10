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
#include <bananui/bananui.h>
#include <bananui/device.h>
#include <linux/input-event-codes.h>
#include "input_method_private.h"
#include "im_keymap.h"
#include "input_key_names.h"

#define UNBOUND_ROLE_KEY (1U << 29)

static bool im_parse_key_code(const char *name, unsigned int *code)
{
	if (g_ascii_isdigit(*name)) {
		guint64 value;
		if (g_ascii_string_to_unsigned(name, 10, 0, KEY_MAX, &value, NULL)) {
			*code = value;
			return true;
		}
	} else {
		for (unsigned int i = 0; i < G_N_ELEMENTS(im_input_key_names); i++) {
			if (g_str_equal(name, im_input_key_names[i].name)) {
				*code = im_input_key_names[i].code;
				return *code <= KEY_MAX;
			}
		}
	}
	return false;
}

static void im_add_post_key(struct bsh_input_method *im, unsigned int code)
{
	char *label = NULL;

	im->post_keys[code] = true;
	if (im->post_key_hint)
		return;
	if (code >= KEY_KBD_LCD_MENU1 && code <= KEY_KBD_LCD_MENU5)
		label = g_strdup_printf("LCD%u", code - KEY_KBD_LCD_MENU1 + 1);
	else {
		for (unsigned int i = 0; i < G_N_ELEMENTS(im_input_key_names); i++) {
			if (im_input_key_names[i].code == code && strlen(im_input_key_names[i].name) <= 12) {
				label = g_strdup(im_input_key_names[i].name + 4);
				break;
			}
		}
	}
	if (!label)
		label = g_strdup_printf("K%u", code);
	im->post_key_hint = g_strdup_printf("%s:後変換", label);
	g_free(label);
}

void im_load_config(struct bsh_input_method *im)
{
	char *user_path = g_build_filename(g_get_user_config_dir(), "bananui", "input-method.ini", NULL);
	const char *paths[] = { user_path, "/etc/bananui/input-method.ini" };
	char **names = NULL;

	for (unsigned int i = 0; i < G_N_ELEMENTS(paths); i++) {
		GKeyFile *file = g_key_file_new();
		GError *error = NULL;

		if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, &error)) {
			if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
				g_warning("Could not read %s: %s", paths[i], error->message);
		} else {
			names = g_key_file_get_string_list(file, "japanese", "post-conversion-key", NULL, &error);
			if (error && !g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_KEY_NOT_FOUND) &&
					!g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_GROUP_NOT_FOUND))
				g_warning("Invalid post-conversion-key in %s: %s", paths[i], error->message);
		}
		g_clear_error(&error);
		g_key_file_unref(file);
		if (names)
			break;
	}
	g_free(user_path);
	if (!names) {
		im_add_post_key(im, KEY_KBD_LCD_MENU2);
		return;
	}
	for (unsigned int i = 0; names[i]; i++) {
		unsigned int code;
		char *name = g_strstrip(names[i]);

		if (!*name)
			continue;
		if (im_parse_key_code(name, &code))
			im_add_post_key(im, code);
		else
			g_warning("Invalid post-conversion-key '%s'; ignoring it", name);
	}
	g_strfreev(names);
}

static void im_add_keymap_key(struct bsh_input_method *im,
		uint32_t keycode, const char *action)
{
	g_hash_table_insert(im->keys, GINT_TO_POINTER(keycode),
			(gpointer) action);
}

void im_load_keymap(struct bsh_input_method *im)
{
	if(im->keys) g_hash_table_unref(im->keys);
	im->keys = g_hash_table_new(g_direct_hash, g_direct_equal);

	im_add_keymap_key(im, KEY_1, "d;\ntz:()$%{|}[\\]+~#`\ntn_1\nt:.,!?1/_-*&@:=<>\"';");
	im_add_keymap_key(im, KEY_2, "d;\ntn_2\ntu:ABC2\nt:abc2");
	im_add_keymap_key(im, KEY_3, "d;\ntn_3\ntu:DEF3\nt:def3");
	im_add_keymap_key(im, KEY_4, "d;\ntn_4\ntu:GHI4\nt:ghi4");
	im_add_keymap_key(im, KEY_5, "d;\nz^v.\ntn_5\ntu:JKL5\nt:jkl5");
	im_add_keymap_key(im, KEY_6, "d;\ntn_6\ntu:MNO6\nt:mno6");
	im_add_keymap_key(im, KEY_7, "d;\ntn_7\ntu:PQRS7\nt:pqrs7");
	im_add_keymap_key(im, KEY_8, "d;\ntn_8\ntu:TUV8\nt:tuv8");
	im_add_keymap_key(im, KEY_9, "d;\ntn_9\ntu:WXYZ9\nt:wxyz9");
	im_add_keymap_key(im, KEY_0, "d:\ntn_0\nt: 0");


	/* Shortcuts */
	im_add_keymap_key(im, KEY_NUMERIC_STAR, "+z");
	im_add_keymap_key(im, KEY_NUMERIC_STAR | RELEASE_KEY, "-z");
	im_add_keymap_key(im, KEY_UP, "z/s.\nvY-.");
	im_add_keymap_key(im, KEY_UP | RELEASE_KEY, "vY0.");
	im_add_keymap_key(im, KEY_DOWN, "z/h.\nvY+.");
	im_add_keymap_key(im, KEY_DOWN | RELEASE_KEY, "vY0.");
	im_add_keymap_key(im, KEY_LEFT, "vX-.");
	im_add_keymap_key(im, KEY_LEFT | RELEASE_KEY, "vX0.");
	im_add_keymap_key(im, KEY_RIGHT, "vX+.");
	im_add_keymap_key(im, KEY_RIGHT | RELEASE_KEY, "vX0.");
	im_add_keymap_key(im, KEY_ENTER, "vMl1.");
	im_add_keymap_key(im, KEY_ENTER | RELEASE_KEY, "vMl0.");
	im_add_keymap_key(im, KEY_MENU, "/o.");

	/* Extra shortcuts for non-phone environments */
	im_add_keymap_key(im, KEY_LEFTALT, "+z");
	im_add_keymap_key(im, KEY_LEFTALT | RELEASE_KEY, "-z");
	im_add_keymap_key(im, KEY_SPACE, "ztd-d;\nzt+d;");
	im_add_keymap_key(im, KEY_RIGHTALT, "ztd-d.\nzta-a+u.\nztu-u+n.\nztn-n.\nzth-h+k.\nztk-k+a.\nzt+h.");
	im_add_keymap_key(im, KEY_COMPOSE, "/o.");
}

uint32_t im_keycode(struct bsh_input_method *im, uint32_t key)
{
	xkb_keysym_t sym;
	/* Translate device roles to the input method's internal key vocabulary. */
	static const uint32_t canonical[] = {
		KEY_KBD_LCD_MENU1, KEY_KBD_LCD_MENU2, KEY_F3, KEY_F4,
		KEY_F5, KEY_F6, KEY_F7, KEY_CAMERA, KEY_BACKSPACE,
		KEY_PICKUP_PHONE, KEY_POWER, KEY_ENTER, KEY_UP, KEY_DOWN,
		KEY_LEFT, KEY_RIGHT, KEY_NUMERIC_STAR, KEY_NUMERIC_POUND,
		KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9
	};
	bDeviceRole role = bDeviceKeyRole(key);
	if (role != B_DEVICE_NONE) return canonical[role];
	/* Keep an unassigned phone key out of the internal role vocabulary;
	 * unhandled events are still forwarded with their original evdev code. */
	if ((key >= KEY_F1 && key <= KEY_F7) || key == KEY_CAMERA ||
	    key == KEY_KBD_LCD_MENU1 || key == KEY_KBD_LCD_MENU2)
		return key | UNBOUND_ROLE_KEY;

	if (key == KEY_OK)
		return KEY_ENTER;
	if (!im->xkb_state)
		return key;
	sym = xkb_state_key_get_one_sym(im->xkb_state, key + 8);
	if (sym >= XKB_KEY_1 && sym <= XKB_KEY_9)
		return KEY_1 + sym - XKB_KEY_1;
	if (sym >= XKB_KEY_KP_1 && sym <= XKB_KEY_KP_9)
		return KEY_1 + sym - XKB_KEY_KP_1;
	if (sym >= XKB_KEY_XF86Numeric1 && sym <= XKB_KEY_XF86Numeric9)
		return KEY_1 + sym - XKB_KEY_XF86Numeric1;
	if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F10)
		return KEY_F1 + sym - XKB_KEY_F1;
	if (sym == XKB_KEY_F11 || sym == XKB_KEY_F12)
		return KEY_F11 + sym - XKB_KEY_F11;
	if (sym >= XKB_KEY_F13 && sym <= XKB_KEY_F24)
		return KEY_F13 + sym - XKB_KEY_F13;
	switch (sym) {
	case XKB_KEY_0:
	case XKB_KEY_KP_0:
	case XKB_KEY_XF86Numeric0:
		return KEY_0;
	case XKB_KEY_numbersign:
	case XKB_KEY_XF86NumericPound:
		return KEY_NUMERIC_POUND;
	case XKB_KEY_asterisk:
	case XKB_KEY_XF86NumericStar:
	case XKB_KEY_KP_Multiply:
		return KEY_NUMERIC_STAR;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		return KEY_ENTER;
	case XKB_KEY_XF86PickupPhone:
		return KEY_PICKUP_PHONE;
	case BANANUI_KEY_EndCall:
		return KEY_POWER;
	case XKB_KEY_BackSpace:
		return KEY_BACKSPACE;
	case XKB_KEY_Up:
		return KEY_UP;
	case XKB_KEY_Down:
		return KEY_DOWN;
	case XKB_KEY_Left:
		return KEY_LEFT;
	case XKB_KEY_Right:
		return KEY_RIGHT;
	case XKB_KEY_XF86WebCam:
		return KEY_CAMERA;
	case BANANUI_KEY_SoftLeft:
		return KEY_KBD_LCD_MENU1;
	case BANANUI_KEY_SoftRight:
		return KEY_KBD_LCD_MENU2;
	default:
		return key;
	}
}
