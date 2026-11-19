/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio.h"

static const char *codec[] = {
    "RX1 MIX1 INP1", "RX2 MIX1 INP1", "RX3 MIX1 INP1", "RX3 MIX1 INP2",
    "SPK DAC Switch", "EAR_S", "HPHL", "HPHR", "RDAC2 MUX",
    "RX1 Digital Volume", "RX3 Digital Volume", "DEC1 MUX", "CIC1 MUX", "ADC1 Volume",
    "TX1 Digital Volume"
};
#define DOWNLINK "PRI_MI2S_RX Voice Mixer VoLTE"
#define UPLINK "VoLTE Capture Mixer TERT_MI2S_TX"
/* Mute in the codec: with the uplink mixer off the modem sends no uplink voice and the
 * network drops the call about 15 s later. 84 is 0 dB, 0 is the muted minimum. */
#define TX_GAIN "TX1 Digital Volume"
struct Audio {
    AudioBackend *backend;
    gboolean connected, changed, configured, speaker, muted;
    guint volume;
    GVariant *saved[G_N_ELEMENTS(codec)];
};
Audio *audio_new(AudioBackend *backend)
{
    Audio *a = g_new0(Audio, 1);
    a->backend = backend;
    return a;
}
static gboolean set(Audio *a, const char *name, const char *choice, long value, GError **error)
{
    return a->backend->set(a->backend->data, name, choice, value, error);
}
static gboolean outputs_off(Audio *a, GError **error)
{
    return set(a, "RX3 MIX1 INP1", "ZERO", 0, error) &&
           set(a, "RX3 MIX1 INP2", "ZERO", 0, error) &&
           set(a, "SPK DAC Switch", NULL, 0, error) &&
           set(a, "EAR_S", "ZERO", 0, error) &&
           set(a, "HPHL", "ZERO", 0, error) &&
           set(a, "HPHR", "ZERO", 0, error);
}
gboolean audio_apply(Audio *a, const char *output, gboolean muted, guint volume, GError **error)
{
    g_return_val_if_fail(a->connected && a->changed, FALSE);
    gboolean speaker = g_str_equal(output, "speaker");
    gboolean route_changed = !a->configured || a->speaker != speaker;
    long gain = volume ? 84 - (10 - volume) * 4 : 0;
    if (route_changed && !outputs_off(a, error)) return FALSE;
    if ((route_changed || volume != a->volume) &&
        !set(a, speaker ? "RX3 Digital Volume" : "RX1 Digital Volume", NULL, gain, error)) return FALSE;
    if (route_changed) {
        if (speaker) {
            if (!set(a, "RX3 MIX1 INP1", "RX1", 0, error) ||
                !set(a, "RX3 MIX1 INP2", "RX2", 0, error) ||
                !set(a, "SPK DAC Switch", NULL, 1, error)) return FALSE;
        } else {
            if (!set(a, "RDAC2 MUX", "RX1", 0, error) ||
                !set(a, "EAR_S", "Switch", 0, error)) return FALSE;
        }
    }
    if ((!a->configured || muted != a->muted) && !set(a, TX_GAIN, NULL, muted ? 0 : 84, error)) return FALSE;
    a->configured = TRUE;
    a->speaker = speaker;
    a->muted = muted;
    a->volume = volume;
    return TRUE;
}
/* Preserve the first error but continue restoring the other controls. */
static void keep_error(GError **first, GError *next)
{
    if (!*first) *first = next;
    else g_clear_error(&next);
}
gboolean audio_close(Audio *a, GError **error)
{
    GError *first = NULL, *next = NULL;
    AudioBackend *b = a->backend;
    if (a->connected) {
        b->stop(b->data);
        if (a->changed) {
            if (!set(a, DOWNLINK, NULL, 0, &next)) keep_error(&first, g_steal_pointer(&next));
            if (!set(a, UPLINK, NULL, 0, &next)) keep_error(&first, g_steal_pointer(&next));
            for (guint i = G_N_ELEMENTS(codec); i > 0; i--)
                if (a->saved[i-1] && !b->write(b->data, codec[i-1], a->saved[i-1], &next))
                    keep_error(&first, g_steal_pointer(&next));
        }
        b->disconnect(b->data);
    }
    for (guint i = 0; i < G_N_ELEMENTS(codec); i++) g_clear_pointer(&a->saved[i], g_variant_unref);
    a->connected = a->changed = a->configured = FALSE;
    if (first) { g_propagate_error(error, first); return FALSE; }
    return TRUE;
}
gboolean audio_open(Audio *a, const char *output, gboolean muted, guint volume, GError **error)
{
    AudioBackend *b = a->backend;
    g_return_val_if_fail(!a->connected, FALSE);
    if (!b->connect(b->data, error)) return FALSE;
    a->connected = TRUE;
    for (guint i = 0; i < G_N_ELEMENTS(codec); i++) {
        a->saved[i] = b->read(b->data, codec[i], error);
        if (!a->saved[i]) goto fail;
    }
    a->changed = TRUE;
    if (!outputs_off(a, error) ||
        !set(a, "RX1 MIX1 INP1", "RX1", 0, error) ||
        !set(a, "RX2 MIX1 INP1", "RX2", 0, error) ||
        !set(a, "DEC1 MUX", "ADC1", 0, error) ||
        !set(a, "CIC1 MUX", "AMIC", 0, error) ||
        !set(a, "ADC1 Volume", NULL, 6, error) ||
        !audio_apply(a, output, muted, volume, error) ||
        !set(a, DOWNLINK, NULL, 1, error) || !set(a, UPLINK, NULL, 1, error) ||
        !b->start(b->data, error)) goto fail;
    return TRUE;
fail:
    /* Keep the original failure; close still attempts every rollback. */
    audio_close(a, NULL);
    return FALSE;
}
void audio_free(Audio *a)
{
    audio_close(a, NULL);
    g_free(a);
}
