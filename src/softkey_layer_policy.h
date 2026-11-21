/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Ignore a late leave from a layer which has already lost focus. */
static inline int softkey_layer_focus(void **current, void *window, int focused)
{
    if (focused) *current = window;
    else if (*current == window) *current = 0;
    return *current != 0;
}
