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

#include "dbus/wroomd-dbus.h"

G_BEGIN_DECLS

#define BSH_TYPE_CELLULAR_MANAGER bsh_cellular_manager_get_type()

G_DECLARE_FINAL_TYPE (BshCellularManager, bsh_cellular_manager, BSH, CELLULAR_MANAGER, GObject)

BshCellularManager *bsh_cellular_manager_get_default     (void);
GPtrArray          *bsh_cellular_manager_get_sim_slots   (BshCellularManager   *self);
gboolean bsh_cellular_slot_is_selectable (WroomdDBusWroomdSlot *slot);
WroomdDBusWroomdSlot *bsh_cellular_manager_get_emergency_slot (BshCellularManager *self,
                                                             const char *number);
const char         *bsh_cellular_manager_get_slot_name   (BshCellularManager   *self,
                                                          WroomdDBusWroomdSlot *slot);
gboolean            bsh_cellular_manager_is_modem_locked (BshCellularManager   *self);
gboolean            bsh_cellular_manager_has_calls       (BshCellularManager   *self);
void bsh_cellular_manager_start_power_save (BshCellularManager *self, gboolean asleep);
void                bsh_cellular_manager_set_power_save  (BshCellularManager   *self,
                                                          gboolean              on);
void                bsh_cellular_manager_hangup_calls    (BshCellularManager   *self);
void                bsh_cellular_manager_accept_calls    (BshCellularManager   *self);
gboolean            bsh_cellular_manager_get_airplane_mode (BshCellularManager *self);
gboolean            bsh_cellular_manager_get_data_active (BshCellularManager *self);
gboolean            bsh_cellular_manager_set_airplane_mode (BshCellularManager *self,
                                                            gboolean            on);

gboolean bsh_cellular_manager_uses_mm (void);
gboolean bsh_cellular_manager_action_finish (GObject *source, GAsyncResult *result, GError **error);
void bsh_cellular_manager_call_action (WroomdDBusWroomdCall *call, gboolean accept,
                                      GAsyncReadyCallback callback, gpointer data);
void bsh_cellular_manager_dial (WroomdDBusWroomdSlot *slot, const char *number,
                               GAsyncReadyCallback callback, gpointer data);
void bsh_cellular_manager_unlock (WroomdDBusWroomdSlot *slot, const char *kind, const char *pin,
                                 GAsyncReadyCallback callback, gpointer data);
void bsh_cellular_manager_set_slot_active (WroomdDBusWroomdSlot *slot, gboolean active,
                                          GAsyncReadyCallback callback, gpointer data);

G_END_DECLS
