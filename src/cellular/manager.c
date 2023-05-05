/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * with parts taken from
 * https://gitlab.gnome.org/GNOME/calls/-/blob/main/plugins/provider/mm/calls-mm-provider.c
 * Copyright (C) 2018 Purism SPC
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

#define G_LOG_DOMAIN "bsh-cellular-manager"

#include "manager.h"

#include <libmm-glib.h>

enum {
  BSH_CELLULAR_MANAGER_PROP_0,
  BSH_CELLULAR_MANAGER_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_CELLULAR_MANAGER_PROP_LAST_PROP];

typedef struct _BshModem {
  BshCellularManager *manager;
  MMModem            *modem;
  GPtrArray          *slots;
  unsigned int        slot_index_base;
} BshModem;

struct _BshCellularManager {
  GObject parent;

  unsigned int   watch_id;
  MMManager     *mm;
  GList         *modems;
  unsigned int   next_slot;
};

G_DEFINE_TYPE (BshCellularManager, bsh_cellular_manager, G_TYPE_OBJECT)


static void
bsh_cellular_manager_get_property (GObject    *object,
                                   guint       property_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  switch (property_id) {
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
bsh_cellular_manager_set_property (GObject      *object,
                                   guint         property_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  switch (property_id) {
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
interface_added_cb (BshCellularManager *self,
                    GDBusObject        *object,
                    GDBusInterface     *interface)
{
  const char *name = g_dbus_interface_get_info (interface)->name;
  const char *path = g_dbus_object_get_object_path (object);

  g_debug ("Interface %s added on object %s", name, path);
}


static void
interface_removed_cb (BshCellularManager *self,
                      GDBusObject        *object,
                      GDBusInterface     *interface)
{
  g_debug ("Interface %s removed from object %s",
           g_dbus_interface_get_info (interface)->name,
           g_dbus_object_get_object_path (object));
}


static void
sim_slots_cb (MMModem            *modem,
              GAsyncResult       *res,
              BshModem           *data)
{
  g_autoptr(GError)   error = NULL;
  GPtrArray          *slots = mm_modem_list_sim_slots_finish (modem, res, &error);
  BshCellularManager *self = data->manager;

  if (!slots) {
    g_warning ("Failed to list SIM slots: %s", error->message);
    return;
  }

  g_ptr_array_unref (data->slots);
  data->slots = slots;

  if (data->slot_index_base == 0) {
    data->slot_index_base = self->next_slot;
    self->next_slot += slots->len;
  }
}


static void
object_added_cb (BshCellularManager *self,
                 GDBusObject        *object)
{
  GList    *ifaces, *iface;
  MMObject *mm_obj;
  MMModem  *modem;
  BshModem *data = g_new0 (BshModem, 1);

  ifaces = g_dbus_object_get_interfaces (object);
  for (iface = ifaces; iface; iface = iface->next) {
    interface_added_cb (self, object, G_DBUS_INTERFACE (iface->data));
  }

  g_assert (MM_IS_OBJECT (object));
  mm_obj = MM_OBJECT (object);
  modem = mm_object_get_modem (mm_obj);

  g_debug ("Found modem: %s %s",
           mm_modem_get_manufacturer (modem),
           mm_modem_get_model (modem));

  data->manager = self;
  data->modem = modem;
  self->modems = g_list_append (self->modems, data);

  mm_modem_list_sim_slots (modem,
                           NULL,
                           (GAsyncReadyCallback) sim_slots_cb,
                           data);

  g_list_free_full (ifaces, g_object_unref);
}


static void
object_removed_cb (BshCellularManager *self,
                   GDBusObject        *object)
{
  MMObject *mm_obj;
  MMModem  *modem;
  GList    *m;

  g_assert (MM_IS_OBJECT (object));
  mm_obj = MM_OBJECT (object);
  modem = mm_object_get_modem (mm_obj);

  for (m = self->modems; m; m = m->next) {
    BshModem *data = m->data;
    if (data->modem == modem) {
      if (data->slots) {
        if (data->slot_index_base + data->slots->len == self->next_slot)
          self->next_slot -= data->slots->len;
        g_ptr_array_unref (data->slots);
      }
      self->modems = g_list_delete_link (self->modems, m);
      break;
    }
  }

  g_debug ("Modem removed: %s %s",
           mm_modem_get_manufacturer (modem),
           mm_modem_get_model (modem));
}


static void
add_mm_objects (BshCellularManager *self)
{
  GList *objects, *object;

  objects = g_dbus_object_manager_get_objects (G_DBUS_OBJECT_MANAGER (self->mm));
  for (object = objects; object; object = object->next) {
    object_added_cb (self, G_DBUS_OBJECT (object->data));
  }

  g_list_free_full (objects, g_object_unref);
}


static void
mm_manager_new_cb (GDBusConnection    *connection,
                   GAsyncResult       *res,
                   BshCellularManager *self)
{
  g_autoptr(GError) error = NULL;

  self->mm = mm_manager_new_finish (res, &error);
  if (!self->mm) {
    g_warning ("Error creating ModemManager object: %s", error->message);
    return;
  }

  g_debug ("Got ModemManager object");

  g_signal_connect_swapped (G_DBUS_OBJECT_MANAGER (self->mm),
                            "interface-added",
                            G_CALLBACK (interface_added_cb), self);
  g_signal_connect_swapped (G_DBUS_OBJECT_MANAGER (self->mm),
                            "interface-removed",
                            G_CALLBACK (interface_removed_cb), self);
  g_signal_connect_swapped (G_DBUS_OBJECT_MANAGER (self->mm),
                            "object-added",
                            G_CALLBACK (object_added_cb), self);
  g_signal_connect_swapped (G_DBUS_OBJECT_MANAGER (self->mm),
                            "object-removed",
                            G_CALLBACK (object_removed_cb), self);
  add_mm_objects (self);
}


static void
mm_appeared_cb (GDBusConnection    *connection,
                const char         *name,
                const char         *name_owner,
                BshCellularManager *self)
{
  g_debug ("ModemManager appeared on bus");

  mm_manager_new (connection,
                  G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
                  NULL,
                  (GAsyncReadyCallback) mm_manager_new_cb,
                  self);
}


static void
mm_vanished_cb (GDBusConnection    *connection,
                const char         *name,
                BshCellularManager *self)
{
  g_debug ("ModemManager vanished");
}


static void
bsh_cellular_manager_constructed (GObject *object)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  G_OBJECT_CLASS (bsh_cellular_manager_parent_class)->constructed (object);

  self->watch_id =
    g_bus_watch_name (G_BUS_TYPE_SYSTEM,
                      MM_DBUS_SERVICE,
                      G_BUS_NAME_WATCHER_FLAGS_AUTO_START,
                      (GBusNameAppearedCallback) mm_appeared_cb,
                      (GBusNameVanishedCallback) mm_vanished_cb,
                      self, NULL);
}


static void
bsh_cellular_manager_dispose (GObject *object)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  g_clear_handle_id (&self->watch_id, g_bus_unwatch_name);

  G_OBJECT_CLASS (bsh_cellular_manager_parent_class)->dispose (object);
}


static void
bsh_cellular_manager_class_init (BshCellularManagerClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->constructed = bsh_cellular_manager_constructed;
  object_class->dispose = bsh_cellular_manager_dispose;

  object_class->get_property = bsh_cellular_manager_get_property;
  object_class->set_property = bsh_cellular_manager_set_property;

  g_object_class_install_properties (object_class, BSH_CELLULAR_MANAGER_PROP_LAST_PROP, props);
}


static void
bsh_cellular_manager_init (BshCellularManager *self)
{
}


BshCellularManager *
bsh_cellular_manager_get_default (void)
{
  static BshCellularManager *instance;

  if (instance == NULL) {
    instance = g_object_new (BSH_TYPE_CELLULAR_MANAGER, NULL);
    g_object_add_weak_pointer (G_OBJECT (instance), (gpointer *)&instance);
  }
  return instance;
}


static BshSIMSlot *
make_slot (MMSim *sim, unsigned int index)
{
  BshSIMSlot *slot = g_new0 (BshSIMSlot, 1);
  slot->index = index;
  if (sim)
    slot->imsi = mm_sim_dup_imsi (sim);
  return slot;
}


static void
free_slot (BshSIMSlot *slot)
{
  g_free (slot->imsi);
  g_free (slot);
}


GPtrArray *
bsh_cellular_manager_get_sim_slots (BshCellularManager *self)
{
  GPtrArray *slots = g_ptr_array_new_with_free_func ((GDestroyNotify) free_slot);
  GList     *m;
  for (m = self->modems; m; m = m->next) {
    BshModem     *modem = m->data;
    unsigned int  i;

    if (!modem->slots)
      continue;

    for (i = 0; i < modem->slots->len; i++) {
      MMSim *sim = g_ptr_array_index (modem->slots, i);
      g_ptr_array_add (slots, make_slot (sim, modem->slot_index_base + i));
    }
  }
  return slots;
}
