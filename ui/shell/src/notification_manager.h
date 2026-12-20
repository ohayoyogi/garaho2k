/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#pragma once

#include "dbus/notify-dbus.h"

G_BEGIN_DECLS

#define BSH_TYPE_NOTIFICATION_MANAGER bsh_notification_manager_get_type()
G_DECLARE_FINAL_TYPE (BshNotificationManager, bsh_notification_manager,
                      BSH, NOTIFICATION_MANAGER, BshNotifyDBusNotificationsSkeleton)

BshNotificationManager *bsh_notification_manager_new (void);
void bsh_notification_manager_watch_sms (BshNotificationManager *self, gboolean mm);

/* Active/new notifications, not application unread-message counts. */
typedef struct {
  guint id;
  guint64 revision;
  char *sender, *app_name, *summary, *body, *desktop_entry;
  char **actions;
  gboolean resident;
  guint indicator;
  GObject *popup;
  guint timeout;
  BshNotificationManager *manager;
} BshStoredNotification;

void bsh_notification_manager_add_missed_call(BshNotificationManager *self, const char *number);
void bsh_notification_manager_add_record(BshNotificationManager *self, const char *title,
                                         const char *text, gboolean popup);
void bsh_notification_manager_add_battery_warning(BshNotificationManager *self, const char *message);

guint bsh_notification_manager_count(BshNotificationManager *self);
const BshStoredNotification *bsh_notification_manager_get(BshNotificationManager *self, guint index);
void bsh_notification_manager_dismiss(BshNotificationManager *self, guint id);
gboolean bsh_notification_manager_activate (BshNotificationManager *self,
                                            guint                   id,
                                            gboolean               *launch_queued,
                                            GError                **error);

G_END_DECLS
