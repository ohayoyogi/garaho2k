/*
 * This file is part of bananui.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#ifndef _BANANUI_WINDOW_H_
#define _BANANUI_WINDOW_H_

#include <cairo.h>
#include <bananui/input_method.h>
#include <bananui/display.h>
#include <bananui/utils.h>
#include <bananui/keys.h>
#include <gio/gio.h>

typedef struct bsWindow {
	const struct bsWindowOps *ops;
	bDisplay *disp;
	void *private;

	bEventHandler *keydown, *keyup, *fullscreenchange,
		*focusin, *focusout, *redraw, *destroy_guard;

	struct xkb_state *xkbstate;
	cairo_t *renderer;

	int width, height, key_repeat_rate, key_repeat_delay;
	xkb_keycode_t keycode;
	int timerfd;
	unsigned int closing : 1;
	unsigned int focused : 1;

	unsigned int watch;
} bWindow;

typedef struct bsWindowOps {
	int (*init)(bWindow *wnd, const char *title, const char *app_id,
			int fullscreen, int width, int height);
	void (*destroy)(bWindow *wnd);
	void (*request_frame)(bWindow *wnd);
	bInputMethod* (*get_input_method)(bWindow *wnd);
} bWindowOps;

typedef struct bsKeyEvent {
	bWindow *wnd;
	xkb_keycode_t keycode;
	xkb_keysym_t sym;
	int is_repeat, seqnum;
} bKeyEvent;

bWindow *bCreateWindow2(const char *title, const char *app_id,
		int fullscreen,
		int width, int height, bDisplay *disp,
		const bWindowOps *ops);
bWindow *bCreateWindow(const char *title, const char *app_id);
bWindow *bCreateFullscreenWindow(const char *title, const char *app_id);
bWindow *bCreateSizedWindow(const char *title, const char *app_id,
		int width, int height);
void bWindowKey(bWindow *wnd, xkb_keycode_t kc, enum xkb_key_direction dir);
void bStopKeyRepeat(bWindow *wnd);
void bRequestFrame(bWindow *wnd);
void bDestroyWindow(bWindow *wnd);
bInputMethod *bGetInputMethod(bWindow *wnd);

#endif
