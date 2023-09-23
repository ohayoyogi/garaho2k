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

struct bsh_shell;

BshNotificationManager *bsh_notification_manager_new (struct bsh_shell *shell);

G_END_DECLS
