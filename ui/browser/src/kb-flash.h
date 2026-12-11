/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <glib.h>

gboolean kb_flash_is_response (const char *uri, const char *mime, gboolean supported);
gboolean kb_flash_is_http_url (const char *uri);
