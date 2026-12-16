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
#include <linux/rfkill.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "call.h"
#include "cellular_manager.h"
#include "dbus/modem-dbus.h"
#include "homescreen.h"
#include "shell.h"
#include "shell_ini.h"
#include "sysd_client.h"
#include "sys_dir.h"

/* While mobile data is wanted but not up, try to start it this often. */
#define DATA_RETRY_SECONDS 30
#define POWER_SAVE_RETRY_MAX_SECONDS 60
#define POWER_SAVE_RETRY_WINDOW_SECONDS 300

#define MM_NAME "org.freedesktop.ModemManager1"
#define MM_PATH "/org/freedesktop/ModemManager1"
static const char mm_call_iface[] = MM_NAME ".Call";
static const char mm_bearer_iface[] = MM_NAME ".Bearer";
/* The single SIM uses the existing session service's configuration key. */
#define MM_SLOT_PATH "/de/abscue/obp/Wroomd/qrtr/0"

enum { MM_POWER_LOW = 2, MM_POWER_ON = 3 };
enum { MM_SIM_PIN = 2, MM_SIM_PUK = 4 };
enum { MM_LOCKED = 2, MM_DISABLED = 3, MM_ENABLED = 6, MM_TERMINATED = 7 };

enum {
  BSH_CELLULAR_MANAGER_PROP_0,
  BSH_CELLULAR_MANAGER_PROP_SLOTS,
  BSH_CELLULAR_MANAGER_PROP_DATA_ACTIVE,
  BSH_CELLULAR_MANAGER_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_CELLULAR_MANAGER_PROP_LAST_PROP];
/* "airplane-mode-applied" (gboolean on): Wi-Fi and Bluetooth were just blocked or unblocked. */
static guint airplane_applied_signal, calls_changed_signal;

struct _BshCellularManager {
  GObject parent;

  unsigned int        watch_id;
  GDBusObjectManager *object_manager, *config_object_manager;
  GHashTable         *slots, *calls, *slot_config;
  gboolean            power_save, power_started;
  GDBusConnection    *power_bus;
  guint               power_sub[2];
  guint               power_save_retry;
  guint               power_save_retry_delay;
  gint64              power_save_retry_until;
  GDBusObject         *mm_modem;
  GHashTable          *mm_children;
  GCancellable        *mm_radio_pending, *mm_data_pending, *mm_action_cancel;
  gboolean            mm_data_connecting;

  /* Airplane mode ([radio] airplane) and mobile data ([cellular] data, apn) */
  GHashTable         *networks;            /* path -> WroomdDBusWroomdNetwork */
  GFileMonitor       *ini_monitors[2];
  guint               reconcile_id, retry_id;
  int                 rfkill_applied;      /* -1: not yet */
  GCancellable       *airplane_request;
  int                 radio_applied;       /* -1: not yet, or a slot came since */
  gboolean            data_requested;      /* Start sent, the call not seen to end */
  gint64              data_requested_at;
  char               *data_path, *data_apn;
  gboolean            data_active;         /* a network has an address (top panel) */
};

G_DEFINE_TYPE (BshCellularManager, bsh_cellular_manager, G_TYPE_OBJECT)

static void schedule_reconcile (BshCellularManager *self, guint delay_ms);
static void message_received_cb (WroomdDBusWroomdSlot *slot, const char *sender,
                                 const char *text, const char *time, GVariant *part,
                                 BshCellularManager *self);


/* Hold a kernel wake lock while there is a call, so that nothing puts the
 * system to sleep under a ringing or ongoing call (system sleep goes through
 * the wakeup_count handshake, which a held wake lock refuses). Best effort:
 * there may be no /sys/power/wake_lock. */
static void
calls_changed (BshCellularManager *self)
{
  g_signal_emit (self, calls_changed_signal, 0);
  if (geteuid () != 0) {
    bsh_sysd_hold (BSH_SYSD_CALL, g_hash_table_size (self->calls) > 0);
    return;
  }
  const char *file = g_hash_table_size (self->calls) ?
    "/sys/power/wake_lock" : "/sys/power/wake_unlock";
  int fd = open (file, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write (fd, "bananui-call", 12) != 12)
    g_debug ("Cannot update the call wake lock: %s", g_strerror (errno));
  if (fd >= 0)
    close (fd);
}


/* MM exports these objects separately from the modem's ObjectManager. */
typedef struct {
  GCancellable *cancel;
  GDBusProxy *proxy;
  const char *interface;
  guint delete_id;
  gboolean terminated;
} MmChild;

static void
mm_child_free (gpointer data)
{
  MmChild *child = data;

  g_cancellable_cancel (child->cancel);
  g_object_unref (child->cancel);
  g_clear_handle_id (&child->delete_id, g_source_remove);
  g_clear_object (&child->proxy);
  g_free (child);
}

gboolean
bsh_cellular_manager_uses_mm (void)
{
  return g_strcmp0 (g_getenv ("BANANUI_MODEM_BACKEND"), "mm") == 0;
}

static GVariant *
mm_property (GDBusProxy *proxy, const char *name, const char *type)
{
  GVariant *value = proxy ? g_dbus_proxy_get_cached_property (proxy, name) : NULL;

  if (value && !g_variant_is_of_type (value, G_VARIANT_TYPE (type)))
    g_clear_pointer (&value, g_variant_unref);
  return value;
}

static guint
mm_uint (GDBusProxy *proxy, const char *name)
{
  g_autoptr(GVariant) value = mm_property (proxy, name, "u");
  return value ? g_variant_get_uint32 (value) : 0;
}

static int
mm_int (GDBusProxy *proxy, const char *name)
{
  g_autoptr(GVariant) value = mm_property (proxy, name, "i");
  return value ? g_variant_get_int32 (value) : 0;
}

static GDBusProxy *
mm_modem_interface (BshCellularManager *self, const char *interface)
{
  return self->mm_modem ?
    G_DBUS_PROXY (g_dbus_object_get_interface (self->mm_modem, interface)) : NULL;
}

static void
mm_update_slot (BshCellularManager *self, GDBusProxy *modem, WroomdDBusWroomdSlot *slot)
{
  g_autoptr(GDBusProxy) gpp = mm_modem_interface (self, MM_NAME ".Modem.Modem3gpp");
  g_autoptr(GVariant) sim = mm_property (modem, "Sim", "o");
  g_autoptr(GVariant) operator = mm_property (gpp, "OperatorName", "s");
  g_autoptr(GVariant) quality = mm_property (modem, "SignalQuality", "(ub)");
  g_autoptr(GVariant) retries = mm_property (modem, "UnlockRetries", "a{uu}");
  guint strength = 0, pin = 0, puk = 0, lock = mm_uint (modem, "UnlockRequired");
  guint access = mm_uint (modem, "AccessTechnologies");
  guint registration = mm_uint (gpp, "RegistrationState");
  gboolean roaming = registration == 5 || registration == 7 || registration == 10;
  gboolean registered = roaming || registration == 1 || registration == 6 || registration == 9;
  GVariantBuilder codes;

  /* Values and masks follow MMModemLock and MMModemAccessTechnology. */
  if (retries) {
    GVariantIter iter;
    guint kind, remaining;

    g_variant_iter_init (&iter, retries);
    while (g_variant_iter_next (&iter, "{uu}", &kind, &remaining)) {
      if (kind == MM_SIM_PIN) pin = remaining;
      if (kind == MM_SIM_PUK) puk = remaining;
    }
  }
  if (quality)
    g_variant_get (quality, "(ub)", &strength, NULL);

  g_variant_builder_init (&codes, G_VARIANT_TYPE ("a(s(buu))"));
  g_variant_builder_add (&codes, "(s(buu))", "pin", lock == 1, pin, puk);
  g_object_freeze_notify (G_OBJECT (slot));
  wroomd_dbus_wroomd_slot_set_card_present (slot,
    sim && strcmp (g_variant_get_string (sim, NULL), "/") != 0);
  wroomd_dbus_wroomd_slot_set_lock (slot, lock == MM_SIM_PIN ? "pin" :
                                  lock == MM_SIM_PUK ? "puk" : "none");
  wroomd_dbus_wroomd_slot_set_codes (slot, g_variant_builder_end (&codes));
  int state = mm_int (modem, "State");
  wroomd_dbus_wroomd_slot_set_priority (slot, state == MM_LOCKED || state >= MM_ENABLED);
  wroomd_dbus_wroomd_slot_set_network_state (slot, registered ? "registered" : "unknown");
  wroomd_dbus_wroomd_slot_set_network_operator (slot,
    operator ? g_variant_get_string (operator, NULL) : "");
  wroomd_dbus_wroomd_slot_set_roaming (slot, roaming);
  wroomd_dbus_wroomd_slot_set_signal (slot, MIN (strength, 100));
  wroomd_dbus_wroomd_slot_set_network_technology (slot,
    access & ((1u << 14) | (1u << 16) | (1u << 17)) ? "lte" :
    access & (0x1fu << 5) ? "umts" : access & (0xfu << 1) ? "gsm" : "");
  g_object_thaw_notify (G_OBJECT (slot));
}

static void
mm_call_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, NULL);

  /* An MM error can contain modem or subscriber data. */
  if (!reply)
    g_debug ("ModemManager %s failed", (const char *) data);
}

static gboolean
mm_delete_call (gpointer data)
{
  GTask *task = data;
  BshCellularManager *self = g_task_get_source_object (task);
  const char *path = g_task_get_task_data (task);
  MmChild *child = g_hash_table_lookup (self->mm_children, path);
  g_autoptr(GDBusProxy) voice = mm_modem_interface (self, MM_NAME ".Modem.Voice");

  child->delete_id = 0;
  if (voice)
    g_dbus_proxy_call (voice, "DeleteCall", g_variant_new ("(o)", path),
                       G_DBUS_CALL_FLAGS_NONE, -1, NULL, mm_call_done, "DeleteCall");
  return G_SOURCE_REMOVE;
}

static void
mm_update_call (BshCellularManager *self, MmChild *child, int state)
{
  static const char *states[] = {
    "unknown", "initializing", "ringing", "ringing", "active", "hold", "waiting", "ending"
  };
  const char *path = g_dbus_proxy_get_object_path (child->proxy);
  const char *label = state >= 0 && state < G_N_ELEMENTS (states) ? states[state] : states[0];
  g_autoptr(GVariant) number = mm_property (child->proxy, "Number", "s");
  WroomdDBusWroomdCall *call;
  int direction = mm_int (child->proxy, "Direction");

  if (child->terminated)
    return;

  /* Keep the skeleton with the child so State changes can reach the call card. */
  WroomdDBusWroomdCall *model = g_object_get_data (G_OBJECT (child->proxy), "shell-call");
  if (model)
    call = g_object_ref (model);
  else if (direction == 1 || direction == 2 || state == MM_TERMINATED)
    call = wroomd_dbus_wroomd_call_skeleton_new ();
  else
    return;

  g_object_freeze_notify (G_OBJECT (call));
  wroomd_dbus_wroomd_call_set_number (call, number ? g_variant_get_string (number, NULL) : "");
  wroomd_dbus_wroomd_call_set_direction (call, direction == 1 ? "incoming" :
                                        direction == 2 ? "outgoing" : "unknown");
  wroomd_dbus_wroomd_call_set_state (call, label);
  g_object_thaw_notify (G_OBJECT (call));

  if (state == MM_TERMINATED) {
    GTask *task = g_task_new (self, NULL, NULL, NULL);

    child->terminated = TRUE;
    g_task_set_task_data (task, g_strdup (path), g_free);
    /* Let calllogd record TERMINATED before removing the remote object. */
    child->delete_id = g_timeout_add_full (G_PRIORITY_DEFAULT, 2000,
                                          mm_delete_call, task, g_object_unref);
    if (g_hash_table_remove (self->calls, path))
      calls_changed (self);
  } else if (!model) {
    g_object_set_data_full (G_OBJECT (child->proxy), "shell-call",
                            g_object_ref (call), g_object_unref);
    g_object_set_data_full (G_OBJECT (call), "mm-path", g_strdup (path), g_free);
    g_hash_table_insert (self->calls, g_strdup (path), bsh_call_new (call));
    calls_changed (self);
  }
  g_object_unref (call);
}

static void
mm_child_changed (GDBusProxy *proxy, GVariant *changed, GStrv invalidated,
                  BshCellularManager *self)
{
  const char *path = g_dbus_proxy_get_object_path (proxy);
  MmChild *child = g_hash_table_lookup (self->mm_children, path);

  if (!child || child->proxy != proxy)
    return;
  if (child->interface == mm_call_iface)
    mm_update_call (self, child, mm_int (proxy, "State"));
  else if (child->interface == mm_bearer_iface)
    schedule_reconcile (self, 0);
}

static void
mm_child_signal (GDBusProxy *proxy, const char *sender, const char *signal,
                 GVariant *parameters, BshCellularManager *self)
{
  int state;

  /* The signal can arrive before the cached State property is updated. */
  if (strcmp (signal, "StateChanged") ||
      !g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(iiu)")))
    return;
  g_variant_get (parameters, "(iiu)", NULL, &state, NULL);
  if (state == MM_TERMINATED) {
    MmChild *child = g_hash_table_lookup (self->mm_children, g_dbus_proxy_get_object_path (proxy));
    if (child && child->proxy == proxy)
      mm_update_call (self, child, state);
  }
}

static void
mm_child_ready (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GTask) task = data;
  BshCellularManager *self = g_task_get_source_object (task);
  const char *path = g_task_get_task_data (task);
  MmChild *child = g_hash_table_lookup (self->mm_children, path);
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_finish (result, NULL);

  if (!child || child->cancel != g_task_get_cancellable (task))
    return;
  if (!proxy) {
    g_hash_table_remove (self->mm_children, path);
    return;
  }
  child->proxy = g_object_ref (proxy);
  g_signal_connect_object (proxy, "g-properties-changed", G_CALLBACK (mm_child_changed), self, 0);
  if (child->interface == mm_call_iface)
    g_signal_connect_object (proxy, "g-signal", G_CALLBACK (mm_child_signal), self, 0);
  mm_child_changed (proxy, NULL, NULL, self);
}

static void
mm_follow_child (BshCellularManager *self, GDBusProxy *parent,
                 const char *path, const char *interface)
{
  if (g_hash_table_contains (self->mm_children, path))
    return;

  MmChild *child = g_new0 (MmChild, 1);
  child->interface = interface;
  child->cancel = g_cancellable_new ();
  g_hash_table_insert (self->mm_children, g_strdup (path), child);

  g_autofree char *owner = g_dbus_proxy_get_name_owner (parent);
  GTask *task = g_task_new (self, child->cancel, NULL, NULL);
  g_task_set_task_data (task, g_strdup (path), g_free);
  g_dbus_proxy_new (g_dbus_proxy_get_connection (parent), G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
                    NULL, owner ? owner : g_dbus_proxy_get_name (parent), path, interface,
                    child->cancel, mm_child_ready, task);
}

static void
mm_follow_paths (BshCellularManager *self, GDBusProxy *parent, const char *property,
                 const char *interface)
{
  g_autoptr(GVariant) value = mm_property (parent, property, "ao");
  g_autofree const char **paths = value ? g_variant_get_objv (value, NULL) : NULL;
  GHashTableIter iter;
  void *path, *entry;

  g_hash_table_iter_init (&iter, self->mm_children);
  while (g_hash_table_iter_next (&iter, &path, &entry)) {
    MmChild *child = entry;
    if (child->interface != interface || (paths && g_strv_contains (paths, path)))
      continue;
    if (interface == mm_call_iface && g_hash_table_remove (self->calls, path))
      calls_changed (self);
    g_hash_table_iter_remove (&iter);
  }
  for (guint i = 0; paths && paths[i]; i++)
    mm_follow_child (self, parent, paths[i], interface);
}

static void
mm_sync (BshCellularManager *self)
{
  g_autoptr(GDBusProxy) modem = mm_modem_interface (self, MM_NAME ".Modem");
  g_autoptr(GDBusProxy) voice = mm_modem_interface (self, MM_NAME ".Modem.Voice");

  if (modem) {
    WroomdDBusWroomdSlot *slot = g_hash_table_lookup (self->slots, MM_SLOT_PATH);
    const char *lock = wroomd_dbus_wroomd_slot_get_lock (slot);
    gboolean unlocked = g_strcmp0 (lock, "none") == 0;

    mm_update_slot (self, modem, slot);
    if (unlocked && bsh_cellular_manager_is_modem_locked (self))
      g_object_notify_by_pspec (G_OBJECT (self), props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  }
  mm_follow_paths (self, voice, "Calls", mm_call_iface);
  mm_follow_paths (self, modem, "Bearers", mm_bearer_iface);
  schedule_reconcile (self, 0);
}

static void
mm_refresh (BshCellularManager *self)
{
  GDBusObject *modem = NULL;
  GList *objects = g_dbus_object_manager_get_objects (self->object_manager);

  for (GList *it = objects; it; it = it->next) {
    g_autoptr(GDBusInterface) iface = g_dbus_object_get_interface (it->data, MM_NAME ".Modem");
    if (iface && (!modem || it->data == self->mm_modem))
      modem = it->data;
  }
  if (modem != self->mm_modem) {
    g_set_object (&self->mm_modem, modem);
    if (self->mm_action_cancel)
      g_cancellable_cancel (self->mm_action_cancel);
    g_clear_object (&self->mm_action_cancel);
    if (modem)
      self->mm_action_cancel = g_cancellable_new ();
    if (g_hash_table_size (self->calls)) {
      g_hash_table_remove_all (self->calls);
      calls_changed (self);
    }
    g_hash_table_remove_all (self->mm_children);
    g_hash_table_remove_all (self->slots);
    g_hash_table_remove_all (self->networks);
    self->radio_applied = -1;
    self->data_requested = FALSE;
    g_clear_pointer (&self->data_apn, g_free);
    if (self->mm_radio_pending)
      g_cancellable_cancel (self->mm_radio_pending);
    if (self->mm_data_pending)
      g_cancellable_cancel (self->mm_data_pending);
    g_clear_object (&self->mm_radio_pending);
    g_clear_object (&self->mm_data_pending);
    if (modem) {
      g_hash_table_insert (self->slots, g_strdup (MM_SLOT_PATH),
                            wroomd_dbus_wroomd_slot_skeleton_new ());
      g_hash_table_insert (self->networks, g_strdup (MM_SLOT_PATH),
                            wroomd_dbus_wroomd_network_skeleton_new ());
    }
    mm_sync (self);
    g_object_notify_by_pspec (G_OBJECT (self), props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  } else {
    mm_sync (self);
  }
  g_list_free_full (objects, g_object_unref);
}

static void
mm_properties_changed (BshCellularManager *self, GDBusObjectProxy *object)
{
  if (G_DBUS_OBJECT (object) == self->mm_modem)
    mm_sync (self);
}

static void
mm_modem_signal (BshCellularManager *self, GDBusObjectProxy *object, GDBusProxy *proxy,
                 const char *sender, const char *signal, GVariant *parameters)
{
  const char *path;

  if (G_DBUS_OBJECT (object) != self->mm_modem)
    return;

  const char *interface = g_dbus_proxy_get_interface_name (proxy);
  if (!strcmp (interface, MM_NAME ".Modem.Voice") &&
      g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(o)"))) {
    g_variant_get (parameters, "(&o)", &path);
    if (!strcmp (signal, "CallAdded")) {
      mm_follow_child (self, proxy, path, mm_call_iface);
    } else if (!strcmp (signal, "CallDeleted")) {
      if (g_hash_table_remove (self->calls, path))
        calls_changed (self);
      g_hash_table_remove (self->mm_children, path);
    }
  }
}

static void
mm_manager_ready (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshCellularManager) self = data;

  self->object_manager = g_dbus_object_manager_client_new_for_bus_finish (result, NULL);
  if (!self->object_manager) {
    g_warning ("Could not watch ModemManager");
    return;
  }
  g_signal_connect_object (self->object_manager, "object-added",
                           G_CALLBACK (mm_refresh), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->object_manager, "object-removed",
                           G_CALLBACK (mm_refresh), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->object_manager, "interface-added",
                           G_CALLBACK (mm_refresh), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->object_manager, "interface-removed",
                           G_CALLBACK (mm_refresh), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->object_manager, "interface-proxy-properties-changed",
                           G_CALLBACK (mm_properties_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->object_manager, "interface-proxy-signal",
                           G_CALLBACK (mm_modem_signal), self, G_CONNECT_SWAPPED);
  mm_refresh (self);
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
  case BSH_CELLULAR_MANAGER_PROP_DATA_ACTIVE:
    g_value_set_boolean (value, self->data_active);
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

#define MESSAGES_DESKTOP_ID "org.bananui.Messages"

/* wroomd keeps its direct, per-fragment notification path. Only MM uses smsd for notifications. */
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
  if (!bsh_cellular_manager_uses_mm ())
    g_debug ("SMS from %s at %s", sender, time);
  if (!bus)
    return;
  g_variant_builder_init (&hints, G_VARIANT_TYPE ("a{sv}"));
  g_variant_builder_add (&hints, "{sv}", "category", g_variant_new_string ("x-bananui.sms"));
  g_variant_builder_add (&hints, "{sv}", "resident", g_variant_new_boolean (TRUE));
  /* Opening the notification opens the messages app. */
  g_variant_builder_add (&hints, "{sv}", "desktop-entry", g_variant_new_string (MESSAGES_DESKTOP_ID));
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

/* BANANUI_RFKILL_DIR, by default /sys/class/rfkill. Set but empty, airplane mode
 * touches neither rfkill nor the DHCP client: for running the shell on a development
 * host (screenshots), where both would be the host's own. */
static const char *
rfkill_root (void)
{
  const char *root = g_getenv ("BANANUI_RFKILL_DIR");
  if (!root)
    return "/sys/class/rfkill";
  return *root ? root : NULL;
}

/* Airplane mode turns off Wi-Fi and Bluetooth (rfkill soft block) and the modem's radio
 * (wroomd SetRadioPower, which also ends data calls). Best effort. */
static void
set_rfkill (gboolean block)
{
  const char *root = rfkill_root ();
  g_autoptr(GDir) dir = root ? g_dir_open (root, 0, NULL) : NULL;
  const char *name;

  /* The shell starts before the Wi-Fi chip is there (wlan0 comes once the modem has
   * started WCNSS), so the loop below blocked nothing at boot and Wi-Fi connected in
   * airplane mode. CHANGE_ALL also sets the kernel's default for the type, which a
   * device registered later starts with. Only on the real /sys/class/rfkill. */
  if (root && !g_getenv ("BANANUI_RFKILL_DIR")) {
    int fd = open ("/dev/rfkill", O_WRONLY | O_CLOEXEC);
    const guint8 types[] = { RFKILL_TYPE_WLAN, RFKILL_TYPE_BLUETOOTH };

    for (guint i = 0; fd >= 0 && i < G_N_ELEMENTS (types); i++) {
      struct rfkill_event ev = { .type = types[i], .op = RFKILL_OP_CHANGE_ALL,
                                 .soft = block ? 1 : 0 };
      if (write (fd, &ev, sizeof ev) != sizeof ev)
        g_warning ("Cannot %s rfkill type %u: %s", block ? "block" : "unblock",
                   types[i], g_strerror (errno));
    }
    if (fd < 0)
      g_debug ("/dev/rfkill: %s", g_strerror (errno));
    else
      close (fd);
  }

  while (dir && (name = g_dir_read_name (dir))) {
    g_autofree char *type_path = g_build_filename (root, name, "type", NULL);
    g_autofree char *soft_path = g_build_filename (root, name, "soft", NULL);
    g_autofree char *type = NULL;
    int fd;

    if (!g_file_get_contents (type_path, &type, NULL, NULL))
      continue;
    g_strstrip (type);
    if (!g_str_equal (type, "wlan") && !g_str_equal (type, "bluetooth"))
      continue;
    /* A sysfs attribute: written in place (g_file_set_contents would rename a new file
     * over it). */
    fd = open (soft_path, O_WRONLY | O_CLOEXEC);
    if (fd < 0 || write (fd, block ? "1" : "0", 1) != 1)
      g_warning ("Cannot %s %s (%s): %s", block ? "block" : "unblock", name, type,
                 g_strerror (errno));
    if (fd >= 0)
      close (fd);
  }
}

/* Blocking Wi-Fi takes wlan0 down, which drops its routes, and the DHCP client only
 * puts them back when it renews: ask it to renew (SIGUSR1 to busybox udhcpc) once
 * wpa_supplicant has had time to associate again. */
static gboolean
renew_dhcp_cb (gpointer data)
{
  g_autoptr(GDir) dir = rfkill_root () ? g_dir_open ("/proc", 0, NULL) : NULL;
  const char *name;

  while (dir && (name = g_dir_read_name (dir))) {
    g_autofree char *path = g_build_filename ("/proc", name, "comm", NULL);
    g_autofree char *comm = NULL;
    char *end;
    long pid = strtol (name, &end, 10);

    if (*end || pid <= 0 || !g_file_get_contents (path, &comm, NULL, NULL))
      continue;
    if (g_str_equal (g_strstrip (comm), "udhcpc"))
      kill ((pid_t) pid, SIGUSR1);
  }
  return G_SOURCE_REMOVE;
}

static void
airplane_warning (const char *text)
{
  BshShell *shell = bsh_shell_get_default ();
  if (!shell)
    return;
  GDBusConnection *bus = shell->notification_manager ?
    g_dbus_interface_skeleton_get_connection (G_DBUS_INTERFACE_SKELETON (shell->notification_manager)) : NULL;
  /* DHCP can fail after the home screen has been covered by another app. */
  if (bus) {
    g_dbus_connection_call (bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                            "org.freedesktop.Notifications", "Notify",
                            g_variant_new ("(susssasa{sv}i)", "設定", 0, "", text, "",
                                           NULL, NULL, -1),
                            NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
  } else if (shell->homescreen) {
    homescreen_toast (shell->homescreen, text);
  }
}

static void
radio_power_done_cb (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;

  if (!wroomd_dbus_wroomd_slot_call_set_radio_power_finish (WROOMD_DBUS_WROOMD_SLOT (source),
                                                            result, &error)) {
    g_warning ("SetRadioPower: %s", error->message);
    if (geteuid () != 0)
      airplane_warning ("モバイル通信の電波を切り替えられませんでした");
  }
}

static void
network_call_done_cb (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) ret = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, &error);

  if (!ret)
    g_warning ("%s: %s", (const char *) data, error->message);
}

static gboolean
network_is_active (WroomdDBusWroomdNetwork *net)
{
  return !g_strcmp0 (wroomd_dbus_wroomd_network_get_ipv4_state (net), "active") ||
         !g_strcmp0 (wroomd_dbus_wroomd_network_get_ipv6_state (net), "active");
}

/* The network to use for mobile data: the modem's default profile (1), else the first. */
static const char *
default_network (BshCellularManager *self)
{
  g_autoptr(GList) paths = g_list_sort (g_hash_table_get_keys (self->networks),
                                        (GCompareFunc) strcmp);

  for (GList *it = paths; it; it = it->next)
    if (g_str_has_suffix (it->data, "/net/1"))
      return it->data;
  return paths ? paths->data : NULL;
}

static void
update_data_active (BshCellularManager *self)
{
  GHashTableIter iter;
  void *net;
  gboolean active = FALSE;

  g_hash_table_iter_init (&iter, self->networks);
  while (!active && g_hash_table_iter_next (&iter, NULL, &net))
    active = network_is_active (net);
  if (active == self->data_active)
    return;
  self->data_active = active;
  g_object_notify_by_pspec (G_OBJECT (self), props[BSH_CELLULAR_MANAGER_PROP_DATA_ACTIVE]);
}

static void
stop_data (BshCellularManager *self)
{
  WroomdDBusWroomdNetwork *net = self->data_path ?
    g_hash_table_lookup (self->networks, self->data_path) : NULL;

  if (net) {
    g_debug ("Stopping mobile data on %s", self->data_path);
    g_dbus_proxy_call (G_DBUS_PROXY (net), "Stop", NULL, G_DBUS_CALL_FLAGS_NONE, -1,
                       NULL, network_call_done_cb, (gpointer) "Stop");
  }
  self->data_requested = FALSE;
  g_clear_pointer (&self->data_path, g_free);
  g_clear_pointer (&self->data_apn, g_free);
}

static gboolean
retry_cb (gpointer data)
{
  BshCellularManager *self = data;

  self->retry_id = 0;
  schedule_reconcile (self, 0);
  return G_SOURCE_REMOVE;
}

static void
airplane_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshCellularManager) self = data;
  g_autoptr(GError) error = NULL;
  g_autofree char *reply = bsh_sysd_finish (result, &error);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  g_clear_object (&self->airplane_request);
  if (!g_strcmp0 (reply, "ok")) {
    if (self->rfkill_applied)
      g_signal_emit (self, airplane_applied_signal, 0, TRUE);
    return;
  }
  gboolean dhcp_failed = !g_strcmp0 (reply, "error dhcp-renew");
  if (!dhcp_failed)
    self->rfkill_applied = -1;
  g_warning ("Cannot apply airplane mode: %s", error ? error->message : reply);
  airplane_warning (dhcp_failed ? "Wi-Fiの接続を更新できませんでした" :
                                   "機内モードを切り替えられませんでした");
}

static void
apply_airplane (BshCellularManager *self, gboolean airplane)
{
  g_debug ("Wi-Fi and Bluetooth %s", airplane ? "off" : "on");
  if (geteuid () != 0 && rfkill_root ()) {
    if (self->airplane_request)
      g_cancellable_cancel (self->airplane_request);
    g_clear_object (&self->airplane_request);
    self->airplane_request = g_cancellable_new ();
    self->rfkill_applied = airplane;
    bsh_sysd_request (airplane ? "airplane 1" : "airplane 0",
                      airplane ? 500 : 32000, self->airplane_request,
                      airplane_done, g_object_ref (self));
    /* Unblocking starts at once, while the daemon checks DHCP 10 and 30 s later. */
    if (!airplane)
      g_signal_emit (self, airplane_applied_signal, 0, FALSE);
    return;
  }

  if (geteuid () == 0) {
    set_rfkill (airplane);
    if (!airplane && self->rfkill_applied == TRUE) {
      g_timeout_add_seconds (10, renew_dhcp_cb, NULL);
      g_timeout_add_seconds (30, renew_dhcp_cb, NULL);
    }
  }
  self->rfkill_applied = airplane;
  g_signal_emit (self, airplane_applied_signal, 0, airplane);
}

/* Read a literal assignment, without executing the shell defaults file. */
static char *
mm_default_apn (void)
{
  char buffer[8192];
  g_autofree char *apn = NULL;
  struct stat st;
  int fd = open ("/etc/default/wroomd", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  ssize_t len = -1;

  if (fd >= 0) {
    if (fstat (fd, &st) == 0 && S_ISREG (st.st_mode) && st.st_size < sizeof buffer)
      len = read (fd, buffer, sizeof buffer);
    close (fd);
  }
  if (len < 0 || len == sizeof buffer || memchr (buffer, 0, len))
    return NULL;
  buffer[len] = 0;
  g_auto(GStrv) lines = g_strsplit (buffer, "\n", -1);

  for (guint i = 0; lines[i]; i++) {
    char *line = g_strstrip (lines[i]);
    if (g_str_has_prefix (line, "export") && g_ascii_isspace (line[6]))
      line = g_strchug (line + 6);
    char *equal = strchr (line, '=');
    if (!equal)
      continue;
    *equal = 0;
    if (strcmp (g_strchomp (line), "WROOMD_DEFAULT_APN") != 0)
      continue;
    char *value = g_strchug (equal + 1);
    char *end = (*value == '\'' || *value == '"') ? strchr (value + 1, *value) :
      value + strcspn (value, " \t\r");
    g_clear_pointer (&apn, g_free);
    if (*value != '#' && end)
      apn = g_strndup (value + (*value == '\'' || *value == '"'),
                       end - value - (*value == '\'' || *value == '"'));
  }
  return g_steal_pointer (&apn);
}

typedef enum { MM_RADIO_DISABLE, MM_RADIO_LOW, MM_RADIO_ENABLE } MmRadioStep;

static void
mm_radio_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GTask) task = data;
  BshCellularManager *self = g_task_get_source_object (task);
  MmRadioStep step = GPOINTER_TO_INT (g_task_get_task_data (task));
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, NULL);

  if (self->mm_radio_pending != g_task_get_cancellable (task))
    return;
  if (reply && step == MM_RADIO_DISABLE)
    self->radio_applied = -1;
  if (reply && step == MM_RADIO_DISABLE &&
      bsh_shell_ini_get_boolean ("radio", "airplane", FALSE)) {
    /* Disabling leaves the radio powered until LOW is requested separately. */
    g_task_set_task_data (task, GINT_TO_POINTER (MM_RADIO_LOW), NULL);
    g_dbus_proxy_call (G_DBUS_PROXY (source), "SetPowerState", g_variant_new ("(u)", MM_POWER_LOW),
                       G_DBUS_CALL_FLAGS_NONE, 90000, self->mm_radio_pending, mm_radio_done,
                       g_steal_pointer (&task));
    return;
  }
  g_clear_object (&self->mm_radio_pending);
  if (reply) {
    GDBusProxy *modem = G_DBUS_PROXY (source);
    guint power = mm_uint (modem, "PowerState");
    gboolean airplane = bsh_shell_ini_get_boolean ("radio", "airplane", FALSE);

    /* Wait for a property update or the retry timer if power has yet to settle. */
    if (airplane != (step != MM_RADIO_ENABLE) ||
        power == (airplane ? MM_POWER_LOW : MM_POWER_ON))
      schedule_reconcile (self, 0);
  } else {
    g_warning ("ModemManager %s failed", step == MM_RADIO_LOW ? "SetPowerState" : "Enable");
    if (geteuid () != 0)
      airplane_warning ("モバイル通信の電波を切り替えられませんでした");
  }
}

static void
mm_data_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GTask) task = data;
  BshCellularManager *self = g_task_get_source_object (task);
  gboolean start = GPOINTER_TO_INT (g_task_get_task_data (task));
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, NULL);

  if (self->mm_data_pending != g_task_get_cancellable (task))
    return;
  g_clear_object (&self->mm_data_pending);
  if (reply && !start) {
    self->data_requested = FALSE;
    g_clear_pointer (&self->data_apn, g_free);
  }
  if (reply)
    schedule_reconcile (self, 200);
  else
    g_debug ("ModemManager %s failed", start ? "Connect" : "Disconnect");
}

static void
mm_set_data (BshCellularManager *self, GDBusProxy *simple, gboolean start, const char *apn)
{
  GVariant *args;
  const char *method;

  self->mm_data_connecting = start;
  self->mm_data_pending = g_cancellable_new ();
  GTask *task = g_task_new (self, self->mm_data_pending, NULL, NULL);
  g_task_set_task_data (task, GINT_TO_POINTER (start), NULL);
  if (start) {
    GVariantBuilder properties;

    g_variant_builder_init (&properties, G_VARIANT_TYPE_VARDICT);
    if (apn && *apn && g_utf8_validate (apn, -1, NULL))
      g_variant_builder_add (&properties, "{sv}", "apn", g_variant_new_string (apn));
    /* MM_BEARER_IP_FAMILY_IPV4. The network hook configures IPv4. */
    g_variant_builder_add (&properties, "{sv}", "ip-type", g_variant_new_uint32 (1));
    method = "Connect";
    args = g_variant_new ("(a{sv})", &properties);
    self->data_requested = TRUE;
    self->data_requested_at = g_get_monotonic_time ();
    g_free (self->data_apn);
    self->data_apn = g_strdup (apn);
  } else {
    method = "Disconnect";
    args = g_variant_new ("(o)", "/");
  }
  g_dbus_proxy_call (simple, method, args, G_DBUS_CALL_FLAGS_NONE, 180000,
                     self->mm_data_pending, mm_data_done, task);
}

static void
mm_reconcile (BshCellularManager *self, gboolean airplane, gboolean want, const char *apn)
{
  g_autoptr(GDBusProxy) modem = mm_modem_interface (self, MM_NAME ".Modem");
  g_autoptr(GDBusProxy) simple = mm_modem_interface (self, MM_NAME ".Modem.Simple");
  g_autofree char *fallback = NULL;
  WroomdDBusWroomdNetwork *network = g_hash_table_lookup (self->networks, MM_SLOT_PATH);
  GHashTableIter iter;
  void *value;
  gboolean connected = FALSE, loading_bearer = FALSE;
  int state = mm_int (modem, "State");
  guint power = mm_uint (modem, "PowerState");

  g_hash_table_iter_init (&iter, self->mm_children);
  while (g_hash_table_iter_next (&iter, NULL, &value)) {
    MmChild *child = value;
    if (child->interface != mm_bearer_iface)
      continue;
    g_autoptr(GVariant) active = mm_property (child->proxy, "Connected", "b");
    loading_bearer |= !child->proxy;
    connected |= active && g_variant_get_boolean (active);
  }
  if (network)
    wroomd_dbus_wroomd_network_set_ipv4_state (network, connected ? "active" : "idle");
  update_data_active (self);
  g_clear_handle_id (&self->retry_id, g_source_remove);
  if (!modem)
    return;

  if (simple && !want && self->mm_data_pending && self->mm_data_connecting) {
    /* Disconnect cancels the server-side attempt. Replacing the request's
     * cancellable makes its eventual Connect completion stale. */
    g_clear_object (&self->mm_data_pending);
    mm_set_data (self, simple, FALSE, NULL);
  }

  /* Remember a successful enable across manual slot deactivation. */
  if (power == MM_POWER_LOW)
    self->radio_applied = FALSE;
  else if (power != MM_POWER_ON)
    self->radio_applied = -1;
  else if (state >= MM_ENABLED)
    self->radio_applied = TRUE;
  else if (self->radio_applied == FALSE)
    self->radio_applied = -1;
  /* MM allows disabling and requesting LOW while locked. Enabling powers
   * the radio back up, but must wait for the SIM to be unlocked. */
  if (self->radio_applied != !airplane && !self->mm_radio_pending &&
      ((airplane && state == MM_LOCKED) || state == MM_DISABLED || state >= MM_ENABLED)) {
    self->mm_radio_pending = g_cancellable_new ();
    GTask *task = g_task_new (self, self->mm_radio_pending, NULL, NULL);
    g_task_set_task_data (task, GINT_TO_POINTER (airplane ? MM_RADIO_DISABLE : MM_RADIO_ENABLE), NULL);
    g_dbus_proxy_call (modem, "Enable", g_variant_new ("(b)", !airplane),
                       G_DBUS_CALL_FLAGS_NONE, 90000, self->mm_radio_pending, mm_radio_done, task);
  }

  if (want && (!apn || !*apn))
    apn = fallback = mm_default_apn ();
  if (simple && !self->mm_data_pending && !loading_bearer) {
    if ((!want && (self->data_requested || connected)) ||
        (self->data_requested && g_strcmp0 (self->data_apn, apn))) {
      mm_set_data (self, simple, FALSE, NULL);
    } else if (want && !connected && self->radio_applied == TRUE && state >= MM_ENABLED &&
               (!self->data_requested ||
                g_get_monotonic_time () - self->data_requested_at >= DATA_RETRY_SECONDS * G_USEC_PER_SEC)) {
      mm_set_data (self, simple, TRUE, apn);
    }
  }
  if ((want && !connected) || (!want && (connected || self->data_requested)) ||
      self->radio_applied != !airplane)
    self->retry_id = g_timeout_add_seconds (DATA_RETRY_SECONDS, retry_cb, self);
}

/* Reapply shell.ini when the file or modem state changes, and when retrying. */
static void
reconcile (BshCellularManager *self)
{
  gboolean airplane = bsh_shell_ini_get_boolean ("radio", "airplane", FALSE);
  gboolean want = bsh_shell_ini_get_boolean ("cellular", "data", FALSE) && !airplane;
  g_autofree char *apn = bsh_shell_ini_get_string ("cellular", "apn");
  const char *path = default_network (self);
  WroomdDBusWroomdNetwork *net = path ? g_hash_table_lookup (self->networks, path) : NULL;
  GHashTableIter iter;
  void *key, *slot;

  if (bsh_cellular_manager_uses_mm ()) {
    if (self->rfkill_applied != airplane)
      apply_airplane (self, airplane);
    mm_reconcile (self, airplane, want, apn);
    return;
  }
  update_data_active (self);
  if (self->rfkill_applied != airplane)
    apply_airplane (self, airplane);
  if (self->radio_applied != !airplane && g_hash_table_size (self->slots)) {
    g_debug ("Modem radio %s", airplane ? "off" : "on");
    g_hash_table_iter_init (&iter, self->slots);
    while (g_hash_table_iter_next (&iter, &key, &slot)) {
      wroomd_dbus_wroomd_slot_call_set_radio_power (slot, !airplane, NULL,
                                                    radio_power_done_cb, NULL);
      break; /* the whole modem */
    }
    self->radio_applied = !airplane;
  }

  g_clear_handle_id (&self->retry_id, g_source_remove);
  if (!want) {
    /* Also a call this shell did not start (it was restarted while one was up). */
    if (!self->data_requested && net && network_is_active (net) && !self->data_path)
      self->data_path = g_strdup (path);
    if (self->data_requested || self->data_path)
      stop_data (self);
    return;
  }
  /* A changed APN takes a new call. */
  if (self->data_requested && g_strcmp0 (self->data_apn, apn ? apn : "")) {
    stop_data (self);
    self->retry_id = g_timeout_add_seconds (2, retry_cb, self);
    return;
  }
  if (net && network_is_active (net))
    return;
  if (net && (!self->data_requested ||
              g_get_monotonic_time () - self->data_requested_at >=
              (DATA_RETRY_SECONDS - 1) * G_USEC_PER_SEC)) {
    g_debug ("Starting mobile data on %s (APN %s)", path, apn && *apn ? apn : "of the profile");
    wroomd_dbus_wroomd_network_call_start_with_apn (net, apn ? apn : "", NULL,
                                                    (GAsyncReadyCallback) network_call_done_cb,
                                                    (gpointer) "StartWithApn");
    self->data_requested = TRUE;
    self->data_requested_at = g_get_monotonic_time ();
    g_free (self->data_path);
    self->data_path = g_strdup (path);
    g_free (self->data_apn);
    self->data_apn = g_strdup (apn ? apn : "");
  }
  /* Until the call is up (no network yet, a failed start, a dropped call). */
  self->retry_id = g_timeout_add_seconds (DATA_RETRY_SECONDS, retry_cb, self);
}

static gboolean
reconcile_cb (gpointer data)
{
  BshCellularManager *self = data;

  self->reconcile_id = 0;
  reconcile (self);
  return G_SOURCE_REMOVE;
}

static void
schedule_reconcile (BshCellularManager *self, guint delay_ms)
{
  g_clear_handle_id (&self->reconcile_id, g_source_remove);
  self->reconcile_id = g_timeout_add (delay_ms, reconcile_cb, self);
}

static void
network_state_changed_cb (BshCellularManager *self)
{
  schedule_reconcile (self, 200);
}

static void
ini_changed_cb (BshCellularManager *self)
{
  schedule_reconcile (self, 200);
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
    /* wroomd puts the modem online when it starts: apply airplane mode again. */
    self->radio_applied = -1;
    schedule_reconcile (self, 0);
    g_object_notify_by_pspec (G_OBJECT(self),
                              props[BSH_CELLULAR_MANAGER_PROP_SLOTS]);
  } else if (WROOMD_DBUS_IS_WROOMD_NETWORK(iface)) {
    g_debug ("Found network at %s", path);
    g_hash_table_insert (self->networks, g_strdup (path), g_object_ref (iface));
    g_signal_connect_object (iface, "notify::ipv4-state",
                             G_CALLBACK (network_state_changed_cb), self, G_CONNECT_SWAPPED);
    g_signal_connect_object (iface, "notify::ipv6-state",
                             G_CALLBACK (network_state_changed_cb), self, G_CONNECT_SWAPPED);
    schedule_reconcile (self, 500);
  } else if (WROOMD_DBUS_IS_WROOMD_CALL(iface)) {
    g_debug ("Found call at %s", path);
    g_hash_table_insert (self->calls,
                         g_strdup (path),
                         bsh_call_new (WROOMD_DBUS_WROOMD_CALL(iface)));
    calls_changed (self);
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
  } else if (WROOMD_DBUS_IS_WROOMD_NETWORK(iface)) {
    g_debug ("Removed network at %s", path);
    g_hash_table_remove (self->networks, path);
    schedule_reconcile (self, 0);
  } else if (WROOMD_DBUS_IS_WROOMD_CALL(iface)) {
    g_debug ("Removed call at %s", path);
    if (g_hash_table_remove (self->calls, path))
      calls_changed (self);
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
  /* A call that ends removes its whole object, which the object manager
   * reports only here (not as interface-removed); so does wroomd exiting. */
  if (g_hash_table_remove (self->calls, path))
    calls_changed (self);
  if (g_hash_table_remove (self->networks, path))
    schedule_reconcile (self, 0);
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
                          BshCellularManager *manager)
{
  g_autoptr(BshCellularManager) self = manager;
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

  {
    g_autofree char *user = g_build_filename (g_get_user_config_dir (), "bananui", "shell.ini", NULL);
    const char *paths[] = { user, "/etc/bananui/shell.ini" };

    for (guint i = 0; i < G_N_ELEMENTS (paths); i++) {
      g_autoptr(GFile) file = g_file_new_for_path (paths[i]);

      self->ini_monitors[i] = g_file_monitor_file (file, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
      if (self->ini_monitors[i])
        g_signal_connect_swapped (self->ini_monitors[i], "changed",
                                  G_CALLBACK (ini_changed_cb), self);
    }
  }
  /* Wi-Fi and Bluetooth follow airplane mode even before wroomd is there. */
  schedule_reconcile (self, 0);

  if (bsh_cellular_manager_uses_mm ()) {
    self->mm_children = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, mm_child_free);
    g_dbus_object_manager_client_new_for_bus (
      G_BUS_TYPE_SYSTEM, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,
      MM_NAME, MM_PATH, NULL, NULL, NULL, NULL, mm_manager_ready, g_object_ref (self));
  } else {
    wroomd_dbus_object_manager_client_new_for_bus (
      G_BUS_TYPE_SYSTEM,
      G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
      "de.abscue.obp.Wroomd",
      "/de/abscue/obp/Wroomd",
      NULL,
      (GAsyncReadyCallback) wroomd_object_manager_cb,
      self);
  }

  bmodem_dbus_object_manager_client_new_for_bus (
    G_BUS_TYPE_SESSION,
    G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
    "de.abscue.obp.Bananui.Modem",
    "/de/abscue/obp/Bananui/SIMSlot",
    NULL,
    (GAsyncReadyCallback) config_object_manager_cb,
    g_object_ref (self));
}


static void
bsh_cellular_manager_dispose (GObject *object)
{
  BshCellularManager *self = BSH_CELLULAR_MANAGER (object);

  g_clear_handle_id (&self->reconcile_id, g_source_remove);
  g_clear_handle_id (&self->retry_id, g_source_remove);
  for (guint i = 0; i < G_N_ELEMENTS (self->ini_monitors); i++)
    g_clear_object (&self->ini_monitors[i]);
  g_clear_object (&self->object_manager);
  g_clear_object (&self->config_object_manager);
  g_clear_handle_id (&self->power_save_retry, g_source_remove);
  if (self->power_bus) {
    for (guint i = 0; i < G_N_ELEMENTS (self->power_sub); i++)
      if (self->power_sub[i])
        g_dbus_connection_signal_unsubscribe (self->power_bus, self->power_sub[i]);
    g_clear_object (&self->power_bus);
  }
  if (self->mm_children) {
    if (g_hash_table_size (self->calls)) {
      g_hash_table_remove_all (self->calls);
      calls_changed (self);
    }
    g_clear_pointer (&self->mm_children, g_hash_table_unref);
    g_clear_object (&self->mm_modem);
    if (self->mm_action_cancel)
      g_cancellable_cancel (self->mm_action_cancel);
    g_clear_object (&self->mm_action_cancel);
    g_clear_object (&self->mm_radio_pending);
    g_clear_object (&self->mm_data_pending);
  }
  g_clear_pointer (&self->slots, g_hash_table_unref);
  g_clear_pointer (&self->slot_config, g_hash_table_unref);
  g_clear_pointer (&self->calls, g_hash_table_unref);
  g_clear_pointer (&self->networks, g_hash_table_unref);
  g_clear_pointer (&self->data_path, g_free);
  g_clear_pointer (&self->data_apn, g_free);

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
  props[BSH_CELLULAR_MANAGER_PROP_DATA_ACTIVE] =
    g_param_spec_boolean ("data-active", NULL, NULL, FALSE,
                          G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY);

  g_object_class_install_properties (object_class, BSH_CELLULAR_MANAGER_PROP_LAST_PROP, props);
  calls_changed_signal = g_signal_new ("calls-changed", G_TYPE_FROM_CLASS (klass),
                                       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  airplane_applied_signal = g_signal_new ("airplane-mode-applied", G_TYPE_FROM_CLASS (klass),
                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                          G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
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
  self->networks = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
  self->rfkill_applied = -1;
  self->radio_applied = -1;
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
  const char        *path = obj ? g_dbus_object_get_object_path (obj) : MM_SLOT_PATH;
  BModemDBusSIMSlot *conf = g_hash_table_lookup (self->slot_config, path);

  /* A single SIM can retain its session name across a change of modem transport. */
  if (!obj && !conf && g_hash_table_size (self->slot_config) == 1) {
    GHashTableIter iter;
    gpointer value;

    g_hash_table_iter_init (&iter, self->slot_config);
    if (g_hash_table_iter_next (&iter, NULL, &value))
      conf = value;
  }
  if (conf)
    return bmodem_dbus_simslot_get_name (conf);
  return obj ? path : "SIM";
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
bsh_cellular_slot_is_selectable (WroomdDBusWroomdSlot *slot)
{
  return wroomd_dbus_wroomd_slot_get_card_present (slot) &&
         wroomd_dbus_wroomd_slot_get_priority (slot) != 0 &&
         g_strcmp0 (wroomd_dbus_wroomd_slot_get_lock (slot), "none") == 0;
}


WroomdDBusWroomdSlot *
bsh_cellular_manager_get_emergency_slot (BshCellularManager *self, const char *number)
{
  static const char * const emergency[] = { "110", "118", "119", "112", "911", NULL };

  if (!g_strv_contains (emergency, number))
    return NULL;

  /* Keep the normal selection flow whenever a usable SIM is available. */
  g_autoptr(GPtrArray) slots = bsh_cellular_manager_get_sim_slots (self);
  for (guint i = 0; i < slots->len; i++)
    if (bsh_cellular_slot_is_selectable (g_ptr_array_index (slots, i)))
      return NULL;

  return slots->len ? g_ptr_array_index (slots, 0) : NULL;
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


static gboolean
mm_send_power_save (gpointer data)
{
  BshCellularManager *self = data;
  gboolean retry = self->power_save_retry != 0;
  gint64 remaining = self->power_save_retry_until - g_get_monotonic_time ();

  self->power_save_retry = 0;
  if (retry && remaining <= 0)
    return G_SOURCE_REMOVE;

  g_autofree char *fifo = bsh_sys_path ("BANANUI_LOGIN1_CONTROL", "login1-control");
  const char *request = self->power_save ? "sleep\n" : "wake\n";
  int fd = open (fifo, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  struct stat st;

  if (fd < 0 && (errno == ENXIO || errno == ENOENT)) {
    guint delay = self->power_save_retry_delay;

    g_debug ("login1 control is not ready");
    /* A missing shim must not keep waking the shell while the screen is off. */
    if (remaining > delay * G_USEC_PER_SEC) {
      self->power_save_retry = g_timeout_add_seconds (delay, mm_send_power_save, self);
      self->power_save_retry_delay = MIN (delay * 2, POWER_SAVE_RETRY_MAX_SECONDS);
    }
    return G_SOURCE_REMOVE;
  }
  if (fd >= 0 && (fstat (fd, &st) < 0 || !S_ISFIFO (st.st_mode))) {
    close (fd);
    fd = -1;
    errno = EINVAL;
  }
  if (fd < 0 || write (fd, request, strlen (request)) != (ssize_t) strlen (request))
    g_warning ("Cannot send login1 control request: %s", g_strerror (errno));
  if (fd >= 0)
    close (fd);
  return G_SOURCE_REMOVE;
}

static void
mm_sync_power (BshCellularManager *self)
{
  g_clear_handle_id (&self->power_save_retry, g_source_remove);
  self->power_save_retry_delay = 2;
  self->power_save_retry_until =
    g_get_monotonic_time () + POWER_SAVE_RETRY_WINDOW_SECONDS * G_USEC_PER_SEC;
  mm_send_power_save (self);
}

static void
power_owner_changed (GDBusConnection *bus, const char *sender, const char *path,
                     const char *iface, const char *signal, GVariant *args, gpointer data)
{
  const char *name, *old, *owner;

  g_variant_get (args, "(&s&s&s)", &name, &old, &owner);
  if (*owner && (!strcmp (name, "org.freedesktop.login1") || !strcmp (name, MM_NAME)))
    mm_sync_power (data);
}

/* homescreen_show wakes before the initial lid query. Send only the final snapshot.
 * NameOwnerChanged, unlike a name watch, does not replay existing owners. */
void
bsh_cellular_manager_start_power_save (BshCellularManager *self, gboolean asleep)
{
  if (!bsh_cellular_manager_uses_mm () || self->power_started)
    return;
  self->power_started = TRUE;
  self->power_save = asleep;
  self->power_bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, NULL);
  /* Match each name: every client connecting to the system bus also changes an owner. */
  static const char *const names[] = { "org.freedesktop.login1", MM_NAME };
  for (guint i = 0; self->power_bus && i < G_N_ELEMENTS (names); i++)
    self->power_sub[i] = g_dbus_connection_signal_subscribe (
      self->power_bus, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
      "/org/freedesktop/DBus", names[i], G_DBUS_SIGNAL_FLAGS_NONE, power_owner_changed, self, NULL);
  mm_sync_power (self);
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
  if (bsh_cellular_manager_uses_mm ()) {
    if (self->power_started)
      mm_sync_power (self);
    return;
  }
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



/* Whether mobile data is up: a wroomd network has an IPv4 or IPv6 address. */
gboolean
bsh_cellular_manager_get_data_active (BshCellularManager *self)
{
  return self->data_active;
}

/* As last applied (cheap enough for the top panel to ask on every update). */
gboolean
bsh_cellular_manager_get_airplane_mode (BshCellularManager *self)
{
  if (self->rfkill_applied >= 0)
    return self->rfkill_applied;
  return bsh_shell_ini_get_boolean ("radio", "airplane", FALSE);
}


/* Saved in shell.ini ([radio] airplane), so it lasts across restarts; the file monitor
 * would apply it, but do it now, so that the caller reads the new state back. */
gboolean
bsh_cellular_manager_set_airplane_mode (BshCellularManager *self, gboolean on)
{
  g_autoptr(GError) error = NULL;

  if (!bsh_shell_ini_set ("radio", "airplane", on ? "true" : "false", &error)) {
    g_warning ("Cannot save airplane mode: %s", error->message);
    if (geteuid () != 0)
      airplane_warning ("機内モードを保存できませんでした");
    return FALSE;
  }
  g_clear_handle_id (&self->reconcile_id, g_source_remove);
  reconcile (self);
  return TRUE;
}

/* The UI uses the same result callback with either kind of model. */
gboolean
bsh_cellular_manager_action_finish (GObject *source, GAsyncResult *result, GError **error)
{
  if (!G_IS_DBUS_PROXY (source))
    return g_task_propagate_boolean (G_TASK (result), error);

  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, error);
  return reply != NULL;
}

static void
mm_action_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GTask) task = data;
  g_autoptr(GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, NULL);

  if (reply)
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "ModemManager request failed");
}

static void
mm_start_call (GObject *source, GAsyncResult *result, gpointer data)
{
  GTask *task = data;
  g_autoptr(GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, NULL);
  const char *owner = g_task_get_task_data (task);
  const char *path;

  /* A late CreateCall reply must not start a call after modem replacement. */
  if (g_task_return_error_if_cancelled (task)) {
    g_object_unref (task);
    return;
  }
  if (!reply) {
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "ModemManager CreateCall failed");
    g_object_unref (task);
    return;
  }
  g_variant_get (reply, "(&o)", &path);
  g_dbus_connection_call (G_DBUS_CONNECTION (source), owner,
                          path, mm_call_iface, "Start", NULL, G_VARIANT_TYPE_UNIT,
                          G_DBUS_CALL_FLAGS_NONE, -1, g_task_get_cancellable (task), mm_action_done, task);
}

static void
mm_action (GObject *model, GDBusProxy *modem, const char *path, const char *interface,
           const char *method, GVariant *args, GCancellable *cancel,
           GAsyncReadyCallback callback, gpointer data)
{
  GTask *task = g_task_new (model, cancel, callback, data);
  gboolean dial = strcmp (method, "CreateCall") == 0;

  g_autofree char *owner = modem ? g_dbus_proxy_get_name_owner (modem) : NULL;

  if (!owner || !path) {
    if (args)
      g_variant_unref (g_variant_ref_sink (args));
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "ModemManager object is unavailable");
    g_object_unref (task);
    return;
  }
  if (dial)
    g_task_set_task_data (task, g_strdup (owner), g_free);
  g_dbus_connection_call (g_dbus_proxy_get_connection (modem), owner,
                          path, interface, method, args, dial ? G_VARIANT_TYPE ("(o)") : G_VARIANT_TYPE_UNIT,
                          G_DBUS_CALL_FLAGS_NONE, -1, cancel, dial ? mm_start_call : mm_action_done, task);
}

void
bsh_cellular_manager_call_action (WroomdDBusWroomdCall *call, gboolean accept,
                                  GAsyncReadyCallback callback, gpointer data)
{
  const char *method = accept ? "Accept" : "Hangup";

  if (G_IS_DBUS_PROXY (call)) {
    g_dbus_proxy_call (G_DBUS_PROXY (call), method, NULL, G_DBUS_CALL_FLAGS_NONE, -1,
                       NULL, callback, data);
    return;
  }
  BshCellularManager *self = bsh_cellular_manager_get_default ();
  const char *path = g_object_get_data (G_OBJECT (call), "mm-path");
  MmChild *child = path ? g_hash_table_lookup (self->mm_children, path) : NULL;
  GDBusProxy *proxy = child && child->proxy && !child->terminated &&
    g_object_get_data (G_OBJECT (child->proxy), "shell-call") == call ? child->proxy : NULL;

  mm_action (G_OBJECT (call), proxy, path, mm_call_iface, method, NULL, proxy ? child->cancel : NULL,
             callback, data);
}

void
bsh_cellular_manager_dial (WroomdDBusWroomdSlot *slot, const char *number,
                           GAsyncReadyCallback callback, gpointer data)
{
  if (G_IS_DBUS_PROXY (slot)) {
    wroomd_dbus_wroomd_slot_call_dial (slot, number, NULL, callback, data);
    return;
  }
  BshCellularManager *self = bsh_cellular_manager_get_default ();
  g_autoptr(GDBusProxy) voice = NULL;
  GVariantBuilder properties;

  if (slot == g_hash_table_lookup (self->slots, MM_SLOT_PATH))
    voice = mm_modem_interface (self, MM_NAME ".Modem.Voice");
  g_variant_builder_init (&properties, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&properties, "{sv}", "number", g_variant_new_string (number));
  mm_action (G_OBJECT (slot), voice, voice ? g_dbus_proxy_get_object_path (voice) : NULL,
             MM_NAME ".Modem.Voice", "CreateCall", g_variant_new ("(a{sv})", &properties),
             self->mm_action_cancel, callback, data);
}

void
bsh_cellular_manager_unlock (WroomdDBusWroomdSlot *slot, const char *kind, const char *pin,
                             GAsyncReadyCallback callback, gpointer data)
{
  if (G_IS_DBUS_PROXY (slot)) {
    wroomd_dbus_wroomd_slot_call_unlock (slot, kind, pin, NULL, callback, data);
    return;
  }
  BshCellularManager *self = bsh_cellular_manager_get_default ();
  g_autoptr(GDBusProxy) modem = NULL;

  if (slot == g_hash_table_lookup (self->slots, MM_SLOT_PATH))
    modem = mm_modem_interface (self, MM_NAME ".Modem");
  g_autoptr(GVariant) sim = mm_property (modem, "Sim", "o");
  const char *path = sim ? g_variant_get_string (sim, NULL) : NULL;

  mm_action (G_OBJECT (slot), modem, g_strcmp0 (path, "/") == 0 ? NULL : path,
             MM_NAME ".Sim", "SendPin", g_variant_new ("(s)", pin),
             self->mm_action_cancel, callback, data);
}

void
bsh_cellular_manager_set_slot_active (WroomdDBusWroomdSlot *slot, gboolean active,
                                      GAsyncReadyCallback callback, gpointer data)
{
  if (G_IS_DBUS_PROXY (slot)) {
    g_dbus_proxy_call (G_DBUS_PROXY (slot), active ? "Activate" : "Deactivate",
                       NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, callback, data);
    return;
  }
  BshCellularManager *self = bsh_cellular_manager_get_default ();
  g_autoptr(GDBusProxy) modem = NULL;

  if (slot == g_hash_table_lookup (self->slots, MM_SLOT_PATH) &&
      (!active || !bsh_cellular_manager_get_airplane_mode (self)))
    modem = mm_modem_interface (self, MM_NAME ".Modem");
  mm_action (G_OBJECT (slot), modem, modem ? g_dbus_proxy_get_object_path (modem) : NULL,
             MM_NAME ".Modem", "Enable", g_variant_new ("(b)", active),
             self->mm_action_cancel, callback, data);
}
