#pragma once

#include <glib.h>
#include <string.h>

/* Cycles end at a newline or NUL, just like the keymap action strings. */
static inline const char *im_cycle_previous(const char *cycle, const char *current)
{
	if (current == cycle) {
		const char *end = cycle + strcspn(cycle, "\n");
		return g_utf8_find_prev_char(cycle, end);
	}
	return g_utf8_find_prev_char(cycle, current);
}
