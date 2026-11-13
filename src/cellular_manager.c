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

#define G_LOG_DOMAIN "bsh-cellular-manager"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "call.h"
#include "cellular_manager.h"
#include "dbus/modem-dbus.h"

enum {
  BSH_CELLULAR_MANAGER_PROP_0,
  BSH_CELLULAR_MANAGER_PROP_SLOTS,
  BSH_CELLULAR_MANAGER_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_CELLULAR_MANAGER_PROP_LAST_PROP];

struct _BshCellularManager {
  GObject parent;

  unsigned int        watch_id;
  GDBusObjectManager *object_manager, *config_object_manager;
  GHashTable         *slots, *calls, *slot_config;
  gboolean            power_save;
};

G_DEFINE_TYPE (BshCellularManager, bsh_cellular_manager, G_TYPE_OBJECT)


/* Hold a kernel wake lock while there is a call, so that nothing puts the
 * system to sleep under a ringing or ongoing call (system sleep goes through
 * the wakeup_count handshake, which a held wake lock refuses). Best effort:
 * there may be no /sys/power/wake_lock. */
static void
update_call_wake_lock (BshCellularManager *self)
{
  const char *file = g_hash_table_size (self->calls) ?
    "/sys/power/wake_lock" : "/sys/power/wake_unlock";
  int fd = open (file, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write (fd, "bananui-call", 12) != 12)
    g_debug ("Cannot update the call wake lock: %s", g_strerror (errno));
  if (fd >= 0)
    close (fd);
}


static void
bsh_cellular_manager_get_property (GObject    *object,
                                   guint       property_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  switch (property_id) {
  case BSH_CELLULAR_MANAGER_PROP_SLOTS:
    g_value_set_boxed (value, self->slots);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
notify_done_cb (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) ret = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source),
                                                           result, &error);
  if (!ret)
    g_warning ("Could not show a received SMS: %s", error->message);
}

/* A received SMS (wroomd has stored it already): show it as a notification. */
static void
message_received_cb (WroomdDBusWroomdSlot *slot,
                     const char           *sender,
                     const char           *text,
                     const char           *time,
                     GVariant             *part,
                     BshCellularManager   *self)
{
  g_autoptr(GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  g_autofree char *summary = NULL;
  guint16 reference;
  guchar total, number;
  GVariantBuilder hints;

  g_variant_get (part, "(qyy)", &reference, &total, &number);
  summary = total > 1 ?
    g_strdup_printf ("SMS %s (%u/%u)", sender && *sender ? sender : "不明", number, total) :
    g_strdup_printf ("SMS %s", sender && *sender ? sender : "不明");
  g_debug ("SMS from %s at %s", sender, time);
  if (!bus)
    return;
  g_variant_builder_init (&hints, G_VARIANT_TYPE ("a{sv}"));
  g_variant_builder_add (&hints, "{sv}", "category", g_variant_new_string ("im.received"));
  g_variant_builder_add (&hints, "{sv}", "resident", g_variant_new_boolean (TRUE));
  g_dbus_connection_call (bus, "org.freedesktop.Notifications",
                          "/org/freedesktop/Notifications",
                          "org.freedesktop.Notifications", "Notify",
                          g_variant_new ("(susssasa{sv}i)", "SMS", 0, "", summary,
                                         text ? text : "", NULL, &hints, 0),
                          G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, -1,
                          NULL, notify_done_cb, NULL);
}

static void
power_save_done_cb (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;

  /* A slot without a card has no subscription to set: not worth a warning. */
  if (!wroomd_dbus_wroomd_slot_call_set_power_save_finish (WROOMD_DBUS_WROOMD_SLOT (source),
                                                          result, &error))
    g_debug ("SetPowerSave: %s", error->message);
}

static void
slot_set_power_save (WroomdDBusWroomdSlot *slot, gboolean on)
{
  if (!wroomd_dbus_wroomd_slot_get_card_present (slot))
    return;
  wroomd_dbus_wroomd_slot_call_set_power_save (slot, on, NULL, power_save_done_cb, NULL);
}

static void
wroomd_interface_added_cb (BshCellularManager *self,
                           GDBusObject        *object,
                           GDBusInterface     *iface)
{
  const char *path = g_dbus_object_get_object_path (object);
  if (WROOMD_DBUS_IS_WROOMD_SLOT(iface)) {
    g_debug ("Found slot at %s", path);
    g_hash_table_insert (self->slots, g_strdup (path), g_object_ref (iface));
    g_signal_connect_object (iface, "message-received",
                             G_CALLBACK (message_received_cb), self, 0);
    /* Also when off: an earlier shell may have left wroomd in power save. */
    slot_set_power_save (WROOMD_DBUS_WROOMD_SLOT (iface), self->power_save);
    g_object_notify_by_pspec (G_OBJECT(self),
                              props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  } else if (WROOMD_DBUS_IS_WROOMD_CALL(iface)) {
    g_debug ("Found call at %s", path);
    g_hash_table_insert (self->calls,
                         g_strdup (path),
                         bsh_call_new (WROOMD_DBUS_WROOMD_CALL(iface)));
    update_call_wake_lock (self);
  }
}


static void
wroomd_interface_removed_cb (BshCellularManager *self,
                             GDBusObject        *object,
                             GDBusInterface     *iface)
{
  const char *path = g_dbus_object_get_object_path (object);
  if (WROOMD_DBUS_IS_WROOMD_SLOT(iface)) {
    g_debug ("Removed slot at %s", path);
    if (g_hash_table_remove (self->slots, path)) {
      g_object_notify_by_pspec (G_OBJECT(self),
                                props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
    }
  } else if (WROOMD_DBUS_IS_WROOMD_CALL(iface)) {
    g_debug ("Removed call at %s", path);
    if (g_hash_table_remove (self->calls, path))
      update_call_wake_lock (self);
  }
}


static void
wroomd_object_added_cb (BshCellularManager *self,
                        GDBusObject        *object)
{
  GList *ifaces, *iface;

  ifaces = g_dbus_object_get_interfaces (object);
  for (iface = ifaces; iface; iface = iface->next) {
    wroomd_interface_added_cb (self, object, G_DBUS_INTERFACE(iface->data));
  }
}


static void
wroomd_object_removed_cb (BshCellularManager *self,
                          GDBusObject        *object)
{
  const char *path = g_dbus_object_get_object_path (object);
  g_debug ("Object %s removed", path);
  if (g_hash_table_remove (self->slots, path)) {
    g_object_notify_by_pspec (G_OBJECT(self),
                              props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  }
  g_hash_table_remove (self->calls, path);
}


static void
add_wroomd_objects (BshCellularManager *self)
{
  GList *objects, *object;

  objects = g_dbus_object_manager_get_objects (self->object_manager);
  for (object = objects; object; object = object->next) {
    wroomd_object_added_cb (self, G_DBUS_OBJECT (object->data));
  }

  g_list_free_full (objects, g_object_unref);
}


static void
wroomd_object_manager_cb (GDBusConnection    *connection,
                          GAsyncResult       *res,
                          BshCellularManager *self)
{
  g_autoptr(GError) error = NULL;

  self->object_manager = wroomd_dbus_object_manager_client_new_for_bus_finish (res, &error);
  if (!self->object_manager) {
    g_warning ("Error creating object manager client: %s", error->message);
    return;
  }

  g_debug ("Got wroomd object manager");

  g_signal_connect_swapped (self->object_manager,
                            "interface-added",
                            G_CALLBACK (wroomd_interface_added_cb), self);
  g_signal_connect_swapped (self->object_manager,
                            "interface-removed",
                            G_CALLBACK (wroomd_interface_removed_cb), self);
  g_signal_connect_swapped (self->object_manager,
                            "object-added",
                            G_CALLBACK (wroomd_object_added_cb), self);
  g_signal_connect_swapped (self->object_manager,
                            "object-removed",
                            G_CALLBACK (wroomd_object_removed_cb), self);

  add_wroomd_objects (self);
}


static void
name_changed_cb (BshCellularManager *self)
{
  g_object_notify_by_pspec (G_OBJECT(self),
                            props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
}


static void
config_object_added_cb (BshCellularManager *self,
                        GDBusObject        *object)
{
  GDBusInterface *interface;
  const char     *path = g_dbus_object_get_object_path (object);

  interface = g_dbus_object_get_interface (object, "de.abscue.obp.Bananui.SIMSlot");
  if (BMODEM_DBUS_IS_SIMSLOT(interface)) {
    BModemDBusSIMSlot *slot        = BMODEM_DBUS_SIMSLOT(interface);
    const char        *wroomd_path = bmodem_dbus_simslot_get_wroomd_path (slot);

    g_debug ("Found configuration for %s at %s", wroomd_path, path);
    g_hash_table_insert (self->slot_config,
		    	 g_strdup (wroomd_path),
			 g_object_ref (interface));
    g_object_notify_by_pspec (G_OBJECT(self),
                              props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
    g_signal_connect_object (slot,
                             "notify::name",
                             G_CALLBACK(name_changed_cb),
                             G_OBJECT(self),
                             G_CONNECT_SWAPPED);
  }
}


static void
config_object_removed_cb (BshCellularManager *self,
                          GDBusObject        *object)
{
  GDBusInterface *interface;
  const char     *path = g_dbus_object_get_object_path (object);

  interface = g_dbus_object_get_interface (object, "de.abscue.obp.Bananui.SIMSlot");
  if (BMODEM_DBUS_IS_SIMSLOT(interface)) {
    BModemDBusSIMSlot *slot        = BMODEM_DBUS_SIMSLOT(interface);
    const char        *wroomd_path = bmodem_dbus_simslot_get_wroomd_path (slot);

    g_debug ("Configuration for %s at %s removed", wroomd_path, path);
    /* wroomd_path is not expected to change */
    g_hash_table_remove (self->slot_config, wroomd_path);
    g_object_notify_by_pspec (G_OBJECT(self),
                              props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  }
}


static void
add_config_objects (BshCellularManager *self)
{
  GList *objects, *object;

  objects = g_dbus_object_manager_get_objects (self->config_object_manager);
  for (object = objects; object; object = object->next) {
    config_object_added_cb (self, G_DBUS_OBJECT (object->data));
  }

  g_list_free_full (objects, g_object_unref);
}


static void
config_object_manager_cb (GDBusConnection    *connection,
                          GAsyncResult       *res,
                          BshCellularManager *self)
{
  g_autoptr(GError) error = NULL;

  self->config_object_manager =
    bmodem_dbus_object_manager_client_new_for_bus_finish (res, &error);
  if (!self->config_object_manager) {
    g_warning ("Error creating object manager client: %s", error->message);
    return;
  }

  g_debug ("Got configuration object manager");

  g_signal_connect_swapped (self->config_object_manager,
                            "object-added",
                            G_CALLBACK (config_object_added_cb), self);
  g_signal_connect_swapped (self->config_object_manager,
                            "object-removed",
                            G_CALLBACK (config_object_removed_cb), self);

  add_config_objects (self);
}


static void
bsh_cellular_manager_constructed (GObject *object)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  G_OBJECT_CLASS (bsh_cellular_manager_parent_class)->constructed (object);

  wroomd_dbus_object_manager_client_new_for_bus (
    G_BUS_TYPE_SYSTEM,
    G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
    "de.abscue.obp.Wroomd",
    "/de/abscue/obp/Wroomd",
    NULL,
    (GAsyncReadyCallback) wroomd_object_manager_cb,
    self);

  bmodem_dbus_object_manager_client_new_for_bus (
    G_BUS_TYPE_SESSION,
    G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
    "de.abscue.obp.Bananui.Modem",
    "/de/abscue/obp/Bananui/SIMSlot",
    NULL,
    (GAsyncReadyCallback) config_object_manager_cb,
    self);
}


static void
bsh_cellular_manager_dispose (GObject *object)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  g_object_unref (self->object_manager);
  g_hash_table_unref (self->slots);

  G_OBJECT_CLASS (bsh_cellular_manager_parent_class)->dispose (object);
}


static void
bsh_cellular_manager_class_init (BshCellularManagerClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->constructed = bsh_cellular_manager_constructed;
  object_class->dispose = bsh_cellular_manager_dispose;

  object_class->get_property = bsh_cellular_manager_get_property;

  props[BSH_CELLULAR_MANAGER_PROP_SLOTS] =
    g_param_spec_boxed ("slots", NULL, NULL,
                        G_TYPE_HASH_TABLE,
                        G_PARAM_READABLE);

  g_object_class_install_properties (object_class, BSH_CELLULAR_MANAGER_PROP_LAST_PROP, props);
}


static void
bsh_cellular_manager_init (BshCellularManager *self)
{
  self->slots = g_hash_table_new_full (g_str_hash,
                                       g_str_equal,
                                       g_free,
                                       g_object_unref);
  self->calls = g_hash_table_new_full (g_str_hash,
                                       g_str_equal,
                                       g_free,
                                       g_object_unref);
  self->slot_config = g_hash_table_new_full (g_str_hash,
                                             g_str_equal,
                                             g_free,
                                             g_object_unref);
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


const char *
bsh_cellular_manager_get_slot_name (BshCellularManager   *self,
                                    WroomdDBusWroomdSlot *slot)
{
  GDBusObject       *obj  = g_dbus_interface_get_object (G_DBUS_INTERFACE(slot));
  const char        *path = g_dbus_object_get_object_path (obj);
  BModemDBusSIMSlot *conf = g_hash_table_lookup (self->slot_config, path);

  return conf ? bmodem_dbus_simslot_get_name (conf) : path;
}

static int
compare_slot_paths (gconstpointer a, gconstpointer b, gpointer user_data)
{
  BshCellularManager   *self          = user_data;
  WroomdDBusWroomdSlot *const *slot_a = a;
  WroomdDBusWroomdSlot *const *slot_b = b;

  return strcmp (
    bsh_cellular_manager_get_slot_name (self, *slot_a),
    bsh_cellular_manager_get_slot_name (self, *slot_b));
}


GPtrArray *
bsh_cellular_manager_get_sim_slots (BshCellularManager *self)
{
  GPtrArray      *slots = g_ptr_array_new ();
  GHashTableIter  slot_iter;
  void *path;
  void *slot;

  g_hash_table_iter_init (&slot_iter, self->slots);
  while (g_hash_table_iter_next (&slot_iter, &path, &slot)) {
    g_ptr_array_add (slots, slot);
  }

  g_ptr_array_sort_with_data (slots, compare_slot_paths, self);

  return slots;
}


gboolean
bsh_cellular_manager_is_modem_locked (BshCellularManager *self)
{
  GHashTableIter slot_iter;
  void *path;
  void *slot;

  g_hash_table_iter_init (&slot_iter, self->slots);
  while (g_hash_table_iter_next (&slot_iter, &path, &slot)) {
    if (0 != strcmp ("none", wroomd_dbus_wroomd_slot_get_lock (slot)))
      return TRUE;
  }

  return FALSE;
}


/* The screen is off: let the modem stop reporting network state changes, which
 * would otherwise wake a sleeping phone for nothing shown. Calls and SMS still come. */
void
bsh_cellular_manager_set_power_save (BshCellularManager *self, gboolean on)
{
  GHashTableIter iter;
  void *path;
  void *slot;

  if (self->power_save == on)
    return;
  self->power_save = on;
  g_hash_table_iter_init (&iter, self->slots);
  while (g_hash_table_iter_next (&iter, &path, &slot))
    slot_set_power_save (slot, on);
}


gboolean
bsh_cellular_manager_has_calls (BshCellularManager *self)
{
  return g_hash_table_size (self->calls) != 0;
}


void
bsh_cellular_manager_hangup_calls (BshCellularManager *self)
{
  GHashTableIter iter;
  void *path;
  void *call;

  g_hash_table_iter_init (&iter, self->calls);
  while (g_hash_table_iter_next (&iter, &path, &call))
    bsh_call_hangup (call);
}


void
bsh_cellular_manager_accept_calls (BshCellularManager *self)
{
  GHashTableIter iter;
  void *path;
  void *call;

  g_hash_table_iter_init (&iter, self->calls);
  while (g_hash_table_iter_next (&iter, &path, &call))
    bsh_call_accept (call);
}

