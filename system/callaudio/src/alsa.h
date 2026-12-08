/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "audio.h"
AudioBackend *alsa_backend_new(const char *card, const char *pcm, GSourceFunc lost, gpointer data);
void alsa_backend_free(AudioBackend *backend);
