/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <linux/input-event-codes.h>
#include "im_clear.h"
#include "im_kana.h"
#include "im_mode.h"
#include "im_shortcuts.h"
#include "im_symbols.h"
#include "input_method_private.h"
#include "key_router.h"
#include "system_menus.h"

/* How a press was handled, kept with its action code until the release. */
#define PRESS_CONSUMED (1U << 31)	/* not forwarded to the app */
#define PRESS_ROUTED (1U << 30)		/* by a handler below, not by the keymap */

static bool any_release(uint32_t key, bool consumed)
{
	return true;
}

static bool power_release(uint32_t key, bool consumed)
{
	return key == KEY_POWER;
}

static bool hold_release(uint32_t key, bool consumed)
{
	return key >= KEY_F3 && key <= KEY_F7;
}

static bool clear_release(uint32_t key, bool consumed)
{
	return key == KEY_BACKSPACE && consumed;
}

/* In order: the first handler to return true has consumed the key.
 *
 * Every handler sees presses. The release of a key whose press was seen goes only to
 * the handlers whose release() wants it, because they time how long the key is held
 * (or, for the input dialog, pair it with the press). A release without a press is
 * offered to all of them. */
static const struct {
	bool (*handle)(struct bsh_input_method *im, uint32_t key, bool down);
	bool (*release)(uint32_t key, bool consumed);
} handlers[] = {
	{ im_compose_key },			/* never consumes: ends a pending letter */
	{ im_dialog_key, any_release },		/* the input dialog's own keys */
	{ im_power_key, power_release },	/* power key; every key while a menu is open */
	{ im_symbols_key },			/* every key while the symbol table is open */
	{ im_mode_key },			/* likewise the mode chooser; candidate pages */
	{ im_shortcut_key, hold_release },	/* F1-F3, side, mail and browser */
	{ im_editing_key, clear_release },	/* clear, newline, # */
	{ im_back_pending },			/* # steps a pending letter back */
	{ im_kana_pound_key },			/* # in a reading, even as post-conversion key */
	{ im_post_key },			/* post-conversion */
	{ im_handle_kana_key },			/* kana and conversion */
	/* then im_handle_key(): the keymap */
};

bool bsh_key_router_dispatch(struct bsh_input_method *im, GHashTable *pressed,
			     uint32_t time, uint32_t key, uint32_t action, bool down)
{
	gpointer saved;
	bool routed = false, consumed;

	if (!down && g_hash_table_lookup_extended(pressed, GUINT_TO_POINTER(key), NULL, &saved)) {
		/* Retain the press binding across mode, modifier and focus changes. */
		action = GPOINTER_TO_UINT(saved);
		g_hash_table_remove(pressed, GUINT_TO_POINTER(key));
		routed = action & PRESS_ROUTED;
		consumed = action & PRESS_CONSUMED;
		action &= ~(PRESS_ROUTED | PRESS_CONSUMED);
		for (guint i = 0; i < G_N_ELEMENTS(handlers); i++) {
			if (handlers[i].release && handlers[i].release(action, consumed) &&
			    handlers[i].handle(im, action, false))
				return true;
		}
		if (!routed && im_handle_key(im, time, action, false))
			consumed = true;
		return consumed;
	}

	for (guint i = 0; i < G_N_ELEMENTS(handlers) && !routed; i++)
		routed = handlers[i].handle(im, action, down);
	consumed = routed || im_handle_key(im, time, action, down);
	if (down)
		g_hash_table_insert(pressed, GUINT_TO_POINTER(key),
				GUINT_TO_POINTER(action | (consumed ? PRESS_CONSUMED : 0) |
					(routed ? PRESS_ROUTED : 0)));
	return consumed;
}

void bsh_key_router_swallow(GHashTable *pressed, uint32_t key, uint32_t action)
{
	g_hash_table_insert(pressed, GUINT_TO_POINTER(key),
			GUINT_TO_POINTER(action | PRESS_CONSUMED | PRESS_ROUTED));
}
