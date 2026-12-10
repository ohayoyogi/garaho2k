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
#include <unistd.h>

#include "call.h"
#include "cellular_manager.h"
#include "dbus/modem-dbus.h"
#include "homescreen.h"
#include "shell.h"
#include "shell_ini.h"
#include "sysd_client.h"

/* While mobile data is wanted but not up, try to start it this often. */
#define DATA_RETRY_SECONDS 30

enum {
  BSH_CELLULAR_MANAGER_PROP_0,
  BSH_CELLULAR_MANAGER_PROP_SLOTS,
  BSH_CELLULAR_MANAGER_PROP_DATA_ACTIVE,
  BSH_CELLULAR_MANAGER_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_CELLULAR_MANAGER_PROP_LAST_PROP];
/* "airplane-mode-applied" (gboolean on): Wi-Fi and Bluetooth were just blocked or unblocked. */
static guint airplane_applied_signal;

struct _BshCellularManager {
  GObject parent;

  unsigned int        watch_id;
  GDBusObjectManager *object_manager, *config_object_manager;
  GHashTable         *slots, *calls, *slot_config;
  gboolean            power_save;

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


/* Hold a kernel wake lock while there is a call, so that nothing puts the
 * system to sleep under a ringing or ongoing call (system sleep goes through
 * the wakeup_count handshake, which a held wake lock refuses). Best effort:
 * there may be no /sys/power/wake_lock. */
static void
update_call_wake_lock (BshCellularManager *self)
{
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

/* Bring the radios and mobile data in line with shell.ini. Called whenever the file,
 * the slots or a network's state change, and to retry. */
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
  } else if (WROOMD_DBUS_IS_WROOMD_NETWORK(iface)) {
    g_debug ("Removed network at %s", path);
    g_hash_table_remove (self->networks, path);
    schedule_reconcile (self, 0);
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
  /* A call that ends removes its whole object, which the object manager
   * reports only here (not as interface-removed); so does wroomd exiting. */
  if (g_hash_table_remove (self->calls, path))
    update_call_wake_lock (self);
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

  g_clear_handle_id (&self->reconcile_id, g_source_remove);
  g_clear_handle_id (&self->retry_id, g_source_remove);
  for (guint i = 0; i < G_N_ELEMENTS (self->ini_monitors); i++)
    g_clear_object (&self->ini_monitors[i]);
  g_clear_object (&self->object_manager);
  g_clear_pointer (&self->slots, g_hash_table_unref);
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
