/* SPDX-License-Identifier: LGPL-3.0-or-later */
#ifndef BANANUI_SYSTEMSOFTKEYS_H
#define BANANUI_SYSTEMSOFTKEYS_H
#include <bananui/window.h>

/* Replace all four labels in reading order. NULL means an empty cell.
 * Returns FALSE if the shell is unavailable or the update cannot be sent;
 * callers may then draw their own labels. The next call retries connection. */
gboolean bSetSystemSoftkeys(bWindow *window, const char *tl, const char *tr,
                            const char *bl, const char *br);
#endif
