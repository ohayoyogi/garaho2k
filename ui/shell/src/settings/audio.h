#ifndef BSH_SETTINGS_AUDIO_H
#define BSH_SETTINGS_AUDIO_H

#include <glib.h>

gboolean audio_send_manner(gboolean suppress);
void audio_read(int *volume, gboolean *muted);
gboolean audio_set(gboolean mute, int value, GError **error);

#endif
