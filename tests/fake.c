/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fake.h"
static gboolean check(Fake *f, const char *operation, GError **error)
{
    g_ptr_array_add(f->events, g_strdup(operation));
    f->operations++;
    if (!f->available || (f->fail_at && f->operations == f->fail_at)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "疑似ALSA障害");
        return FALSE;
    }
    return TRUE;
}
static gboolean connect_card(gpointer data, GError **error)
{
    Fake *f = data;
    f->attempts++;
    g_assert_false(f->connected);
    if (!check(f, "connect", error)) return FALSE;
    f->connected = TRUE;
    return TRUE;
}
static void disconnect(gpointer data)
{
    Fake *f = data;
    g_assert_false(f->running);
    f->connected = FALSE;
    g_ptr_array_add(f->events, g_strdup("disconnect"));
}
static GVariant *read_control(gpointer data, const char *name, GError **error)
{
    Fake *f = data;
    g_assert_true(f->connected);
    if (!check(f, "read", error)) return NULL;
    GVariant *v = g_hash_table_lookup(f->controls, name);
    g_assert_nonnull(v);
    return g_variant_ref(v);
}
static gboolean write_control(gpointer data, const char *name, GVariant *value, GError **error)
{
    Fake *f = data;
    g_assert_true(f->connected);
    if (!check(f, "restore", error)) return FALSE;
    g_hash_table_replace(f->controls, g_strdup(name), g_variant_ref(value));
    return TRUE;
}
static gboolean set_control(gpointer data, const char *name, const char *choice, long value, GError **error)
{
    Fake *f = data;
    g_assert_true(f->connected);
    if (!check(f, name, error)) return FALSE;
    /* Distinct raw enum values make routing assertions unambiguous. */
    const char *choices[] = { "ZERO", "RX1", "RX2", "Switch", "ADC1", "AMIC" };
    if (choice) {
        gboolean found = FALSE;
        for (guint i = 0; i < G_N_ELEMENTS(choices); i++)
            if (g_str_equal(choice, choices[i])) { value = i; found = TRUE; break; }
        g_assert_true(found);
    }
    GVariant *old = g_hash_table_lookup(f->controls, name);
    g_assert_nonnull(old);
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("ax"));
    for (guint i = 0; i < g_variant_n_children(old); i++) g_variant_builder_add(&b, "x", (gint64)value);
    g_hash_table_replace(f->controls, g_strdup(name), g_variant_ref_sink(g_variant_builder_end(&b)));
    return TRUE;
}
static gboolean start(gpointer data, GError **error)
{
    Fake *f = data;
    g_assert_false(f->running);
    g_assert_cmpint(fake_value(f, "PRI_MI2S_RX Voice Mixer VoLTE"), ==, 1);
    if (!check(f, "start", error)) return FALSE;
    if (f->fail_start) { g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "疑似PCM開始障害"); return FALSE; }
    f->running = TRUE;
    f->opens++;
    return TRUE;
}
static void stop(gpointer data)
{
    Fake *f = data;
    if (f->running) { f->closes++; f->running = FALSE; }
    g_ptr_array_add(f->events, g_strdup("stop"));
}
void fake_init(Fake *f)
{
    *f = (Fake) {0};
    f->available = TRUE;
    f->controls = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_variant_unref);
    f->original = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_variant_unref);
    f->events = g_ptr_array_new_with_free_func(g_free);
    const char *names[] = {
        "RX1 MIX1 INP1", "RX2 MIX1 INP1", "RX3 MIX1 INP1", "RX3 MIX1 INP2",
        "SPK DAC Switch", "EAR_S", "HPHL", "HPHR", "RDAC2 MUX", "RX1 Digital Volume",
        "RX3 Digital Volume", "DEC1 MUX", "CIC1 MUX", "ADC1 Volume", "TX1 Digital Volume",
        "PRI_MI2S_RX Audio Mixer MultiMedia1", "PRI_MI2S_RX Voice Mixer VoLTE", "VoLTE Capture Mixer TERT_MI2S_TX"
    };
    for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
        gint64 values[] = { 20 + i, 50 + i };
        if (i >= 16) values[0] = values[1] = 0;
        GVariant *v = g_variant_ref_sink(g_variant_new_fixed_array(G_VARIANT_TYPE_INT64, values, 2, sizeof(gint64)));
        g_hash_table_insert(f->controls, g_strdup(names[i]), v);
        g_hash_table_insert(f->original, g_strdup(names[i]), g_variant_ref(v));
    }
    f->backend = (AudioBackend) { f, connect_card, disconnect, read_control, write_control, set_control, start, stop };
}
gint64 fake_value(Fake *f, const char *name)
{
    GVariant *v = g_hash_table_lookup(f->controls, name);
    g_assert_nonnull(v);
    gint64 result;
    g_variant_get_child(v, 0, "x", &result);
    return result;
}
void fake_assert_restored(Fake *f)
{
    g_assert_false(f->running);
    g_assert_false(f->connected);
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, f->original);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        GVariant *current = g_hash_table_lookup(f->controls, key);
        if (!g_variant_equal(current, value)) g_error("設定が復元されていません：%s", (char *)key);
    }
}
void fake_recreate_card(Fake *f)
{
    g_assert_false(f->running);
    g_assert_false(f->connected);
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, f->original);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        gint64 values[2];
        g_variant_get_child(value, 0, "x", &values[0]);
        g_variant_get_child(value, 1, "x", &values[1]);
        if (!g_str_equal(key, "PRI_MI2S_RX Voice Mixer VoLTE") &&
            !g_str_equal(key, "VoLTE Capture Mixer TERT_MI2S_TX")) {
            values[0] += 3;
            values[1] += 7;
        }
        GVariant *v = g_variant_ref_sink(g_variant_new_fixed_array(G_VARIANT_TYPE_INT64, values, 2, sizeof(gint64)));
        g_hash_table_replace(f->controls, g_strdup(key), v);
        g_hash_table_iter_replace(&iter, g_variant_ref(v));
    }
    f->available = TRUE;
}
void fake_clear(Fake *f)
{
    fake_assert_restored(f);
    g_hash_table_unref(f->controls);
    g_hash_table_unref(f->original);
    g_ptr_array_unref(f->events);
}
