/*
 * Based on src/session-manager.h from phosh
 *
 * Copyright (C) 2020 Purism SPC
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "dbus/bsh-end-session-dialog-dbus.h"

#include <glib-object.h>
#include <gio/gio.h>

G_BEGIN_DECLS

#define BSH_TYPE_SESSION_MANAGER     bsh_session_manager_get_type ()

G_DECLARE_FINAL_TYPE (BshSessionManager, bsh_session_manager,
                      BSH, SESSION_MANAGER, BshDBusEndSessionDialogSkeleton)

BshSessionManager *bsh_session_manager_new (void);
gboolean bsh_session_manager_is_active (BshSessionManager *self);
void     bsh_session_manager_register (BshSessionManager *self, const gchar *app_id, const gchar *startup_id);
void     bsh_session_manager_logout (BshSessionManager *self);
void     bsh_session_manager_shutdown (BshSessionManager *self);
void     bsh_session_manager_reboot (BshSessionManager *self);

void     bsh_session_manager_export_end_session (BshSessionManager *self,
                                                 GDBusConnection *connection);

G_END_DECLS
