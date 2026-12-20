/* SPDX-License-Identifier: MIT */
#pragma once
#include <gio/gio.h>

#define MM "org.freedesktop.ModemManager1"
#define MM_ROOT "/org/freedesktop/ModemManager1"
#define MM_MODEM MM ".Modem"
#define MM_VOICE MM_MODEM ".Voice"
#define MM_CALL MM ".Call"

enum { MM_MODEM_ENABLED = 6, MM_MODEM_UNLOCKED = 1 };
enum {
    MM_CALL_ACTIVE = 4,
    MM_CALL_HELD = 5,
    MM_CALL_TERMINATED = 7,
    MM_DIRECTION_INCOMING = 1,
    MM_DIRECTION_OUTGOING = 2,
};

static inline gboolean mm_enabled(void)
{
    return g_strcmp0(g_getenv("BANANUI_MODEM_BACKEND"), "mm") == 0;
}
