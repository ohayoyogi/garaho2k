/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "kb-store.h"

typedef enum { KB_UA_DEFAULT, KB_UA_AU, KB_UA_DOCOMO, KB_UA_SOFTBANK, KB_UA_COUNT } KbUa;
char *kb_site_ua_host (const char *uri);
KbUa kb_site_ua_get (KbStore *store, const char *uri);
void kb_site_ua_set (KbStore *store, const char *uri, KbUa ua);
const char *kb_site_ua_string (KbStore *store, const char *uri, const char *fallback);
