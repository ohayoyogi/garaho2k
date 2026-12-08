/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
struct softkey_server;
typedef void (*softkey_update_func)(const char *const labels[4], void *data);
struct softkey_server *softkey_server_create(softkey_update_func update, void *data);
void softkey_server_focus(struct softkey_server *server, const char *app_id, const char *title);
void softkey_server_refresh(struct softkey_server *server);
