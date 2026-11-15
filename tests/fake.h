/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "../src/audio.h"
typedef struct {
    AudioBackend backend;
    GHashTable *controls, *original;
    GPtrArray *events;
    guint attempts, opens, closes, fail_at, operations;
    gboolean connected, running, available, fail_start;
} Fake;
void fake_init(Fake *fake);
void fake_clear(Fake *fake);
void fake_recreate_card(Fake *fake);
void fake_assert_restored(Fake *fake);
gint64 fake_value(Fake *fake, const char *name);
