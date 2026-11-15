/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <gio/gio.h>

typedef struct AudioBackend AudioBackend;
/* Values are arrays of signed 64-bit integers, including every ALSA channel.
 * Enumerations use their raw indices for exact restoration. */
struct AudioBackend {
    gpointer data;
    gboolean (*connect)(gpointer data, GError **error);
    void (*disconnect)(gpointer data);
    GVariant *(*read)(gpointer data, const char *name, GError **error);
    gboolean (*write)(gpointer data, const char *name, GVariant *value, GError **error);
    gboolean (*set)(gpointer data, const char *name, const char *choice, long value, GError **error);
    gboolean (*start)(gpointer data, GError **error);
    void (*stop)(gpointer data);
};
typedef struct Audio Audio;
Audio *audio_new(AudioBackend *backend);
void audio_free(Audio *audio);
gboolean audio_open(Audio *audio, const char *output, gboolean muted, guint volume, GError **error);
gboolean audio_apply(Audio *audio, const char *output, gboolean muted, guint volume, GError **error);
/* Always stops both PCMs, disables voice mixers, and attempts every restore. */
gboolean audio_close(Audio *audio, GError **error);
