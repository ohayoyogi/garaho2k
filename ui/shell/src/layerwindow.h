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
#ifndef _LAYERWINDOW_H_
#define _LAYERWINDOW_H_

#include <bananui/window.h>
#include <stdint.h>
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

typedef void (*bLayerFocusCallback)(bWindow *window, int focused, void *data);
void bLayerSetFocusCallback(bLayerFocusCallback callback, void *data);
void bLayerSetLayer(bWindow *window, int layer);
/* Partial presentation: the window's redraw handler clears the canvas itself (keep=1)
 * and reports what it changed with bLayerSetDamage (surface units). */
void bLayerSetKeepCanvas(bWindow *window, int keep);
/* Called after each layer window is created (height 0: as tall as the output). Layer
 * surfaces in the same layer stack in the order they were made, so a window that must
 * stay on top has to be made again after a new one. */
void bLayerSetCreatedHook(void (*hook)(const char *namespace, int layer, int height));
void bLayerSetDamage(bWindow *window, double x, double y, double w, double h);

bWindow *bCreateLayerWindow(const char *namespace,
		struct wl_output *output,
		int w, int h, int layer,
		int margin_top, int margin_left,
		int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone,
		unsigned int keyboard_interactivity);
bWindow *bCreateOpaqueLayerWindow(const char *namespace,
		struct wl_output *output,
		int w, int h, int layer,
		int margin_top, int margin_left,
		int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone,
		unsigned int keyboard_interactivity);

bWindow *bCreateTextInputLayerWindow(const char *namespace, struct wl_output *output,
    int layer, int margin_top, unsigned int anchor, unsigned int keyboard_interactivity,
    uint32_t hint, uint32_t purpose);

#endif
