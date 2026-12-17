/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <gio/gio.h>

typedef enum {
	BSH_SYSD_CALL,
	BSH_SYSD_LOW_BATTERY,
	BSH_SYSD_RECORD,
} BshSysdLock;

gboolean bsh_sysd_held(BshSysdLock lock);
void bsh_sysd_hold(BshSysdLock lock, gboolean hold);
void bsh_sysd_request(const char *request, guint timeout_ms, GCancellable *cancel,
	GAsyncReadyCallback callback, gpointer data);
char *bsh_sysd_finish(GAsyncResult *result, GError **error);
