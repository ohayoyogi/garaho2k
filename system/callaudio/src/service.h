/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "audio.h"
#define CALLAUDIO_NAME "de.abscue.obp.CallAudio"
#define CALLAUDIO_PATH "/de/abscue/obp/CallAudio"
#define WROOMD_NAME "de.abscue.obp.Wroomd"
#define WROOMD_PATH "/de/abscue/obp/Wroomd"
#define CALL_IFACE WROOMD_NAME ".Call"
typedef struct Service Service;
Service *service_new(GDBusConnection *bus, AudioBackend *backend, GSourceFunc failed, gpointer data, GError **error);
void service_free(Service *service);
/* Called only from the owning GLib main context. */
gboolean service_audio_lost(gpointer service);
