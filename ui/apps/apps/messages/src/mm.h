/* SPDX-License-Identifier: MIT */
#pragma once
#include <gio/gio.h>

#define MM "org.freedesktop.ModemManager1"
#define MM_ROOT "/org/freedesktop/ModemManager1"
#define MM_MODEM MM ".Modem"
#define MM_MESSAGING MM_MODEM ".Messaging"
#define MM_SMS MM ".Sms"

enum { MM_MODEM_ENABLED = 6, MM_MODEM_UNLOCKED = 1 };
enum { MM_SMS_RECEIVING = 2, MM_SMS_RECEIVED = 3 };

static inline gboolean mm_enabled(void)
{
    return g_strcmp0(g_getenv("BANANUI_MODEM_BACKEND"), "mm") == 0;
}
