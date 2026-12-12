/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <glib.h>

gboolean kb_flash_is_response (const char *uri, const char *mime, gboolean supported);
char *kb_flash_dup_query (const char *uri);
