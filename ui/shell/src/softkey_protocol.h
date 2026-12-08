/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>
#define SOFTKEY_LINE_LIMIT 4096
struct softkey_client {
    char *app_id, *title, *labels[4];
    guint64 updated;
};
enum softkey_result { SOFTKEY_BAD, SOFTKEY_OK, SOFTKEY_BYE };
void softkey_client_clear(struct softkey_client *client);
enum softkey_result softkey_parse(struct softkey_client *client, const char *line, guint64 *serial);
const struct softkey_client *softkey_select(GList *clients, const char *app_id, const char *title);
