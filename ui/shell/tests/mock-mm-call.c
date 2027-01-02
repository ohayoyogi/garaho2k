/* SPDX-License-Identifier: GPL-3.0-or-later
 * Exercise the real cellular manager with a private bus and no compositor.
 */
#include <fcntl.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "call.h"
#include "cellular_manager.h"
#include "homescreen.h"
#include "manner.h"
#include "shell.h"
#include "shell_ini.h"
#include "sysd_client.h"

#define FEEDBACK "org.sigxcpu.Feedback"
#define FEEDBACK_PATH "/org/sigxcpu/Feedback"
#define MM "org.freedesktop.ModemManager1"
#define ROOT "/org/freedesktop/ModemManager1"
#define MODEM MM ".Modem"
#define GPP MODEM ".Modem3gpp"
#define VOICE MODEM ".Voice"
#define SIMPLE MODEM ".Simple"
#define SIM MM ".Sim"
#define CALL MM ".Call"
#define BEARER MM ".Bearer"
#define MANAGER "org.freedesktop.DBus.ObjectManager"
#define SIM_PATH ROOT "/SIM/0"
#define CALL_PATH ROOT "/Call/3"
#define BEARER_PATH ROOT "/Bearer/4"

static const char xml[] =
  "<node>"
  "<interface name='" FEEDBACK "'>"
  "<property name='Profile' type='s' access='read'/>"
  "</interface>"
  "<interface name='" MANAGER "'>"
  "<method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method>"
  "<signal name='InterfacesAdded'><arg type='o'/><arg type='a{sa{sv}}'/></signal>"
  "<signal name='InterfacesRemoved'><arg type='o'/><arg type='as'/></signal>"
  "</interface>"
  "<interface name='" MODEM "'>"
  "<property name='State' type='i' access='read'/>"
  "<property name='StateFailedReason' type='u' access='read'/>"
  "<property name='PowerState' type='u' access='read'/>"
  "<property name='Sim' type='o' access='read'/>"
  "<property name='UnlockRequired' type='u' access='read'/>"
  "<property name='UnlockRetries' type='a{uu}' access='read'/>"
  "<property name='SignalQuality' type='(ub)' access='read'/>"
  "<property name='AccessTechnologies' type='u' access='read'/>"
  "<property name='Bearers' type='ao' access='read'/>"
  "<method name='Enable'><arg type='b' direction='in'/></method>"
  "<method name='SetPowerState'><arg type='u' direction='in'/></method>"
  "</interface>"
  "<interface name='" GPP "'>"
  "<property name='RegistrationState' type='u' access='read'/>"
  "<property name='OperatorName' type='s' access='read'/>"
  "</interface>"
  "<interface name='" VOICE "'>"
  "<property name='Calls' type='ao' access='read'/>"
  "<property name='EmergencyOnly' type='b' access='read'/>"
  "<method name='CreateCall'><arg type='a{sv}' direction='in'/><arg type='o' direction='out'/></method>"
  "<method name='DeleteCall'><arg type='o' direction='in'/></method>"
  "<signal name='CallAdded'><arg type='o'/></signal>"
  "<signal name='CallDeleted'><arg type='o'/></signal>"
  "</interface>"
  "<interface name='" SIMPLE "'>"
  "<method name='Connect'><arg type='a{sv}' direction='in'/><arg type='o' direction='out'/></method>"
  "<method name='Disconnect'><arg type='o' direction='in'/></method>"
  "</interface>"
  "<interface name='" SIM "'>"
  "<method name='SendPin'><arg type='s' direction='in'/></method>"
  "</interface>"
  "<interface name='" CALL "'>"
  "<property name='State' type='i' access='read'/>"
  "<property name='Direction' type='i' access='read'/>"
  "<property name='Number' type='s' access='read'/>"
  "<method name='Accept'/>"
  "<method name='Start'/>"
  "<signal name='StateChanged'><arg type='i'/><arg type='i'/><arg type='u'/></signal>"
  "</interface>"
  "<interface name='" BEARER "'>"
  "<property name='Connected' type='b' access='read'/>"
  "</interface>"
  "</node>";

static const char *const modem_interfaces[] = { MODEM, GPP, VOICE, SIMPLE, NULL };

typedef struct {
  GDBusConnection *bus;
  GDBusNodeInfo *info;
  const char *profile;
  const char *path, *apn, *sim_path;
  const char *create_path, *connect_path;
  char *dialed_number;
  guint modem_ids[4], call_id;
  int state, call_state;
  gboolean listed_bearer, connected, deleted, accepted, checked_apn, delay_connect;
  guint lock, power, enable_count, low_count, disconnect_count;
  guint start_count;
  gboolean outgoing, delay_create;
  GDBusMethodInvocation *pending_connect, *pending_create;
  gint64 terminated_at;
} Mock;

static BshCellularCall *displayed_call;
static gboolean wake_lock;

static gint64 retry_clock;
static guint retry_source, retry_delay;

/* Advance the retry clock and dispatch the timer without waiting minutes. */
gint64 __real_g_get_monotonic_time (void);
gint64 __wrap_g_get_monotonic_time (void)
{
  return retry_clock ? retry_clock : __real_g_get_monotonic_time ();
}

guint __real_g_timeout_add_seconds (guint delay, GSourceFunc callback, gpointer data);
guint __wrap_g_timeout_add_seconds (guint delay, GSourceFunc callback, gpointer data)
{
  guint id = __real_g_timeout_add_seconds (delay, callback, data);
  if (retry_clock) {
    retry_source = id;
    retry_delay = delay;
  }
  return id;
}

/* Observe the non-root wake-lock path without touching sysfs or sysd. */
uid_t __wrap_geteuid (void) { return 1100; }
void bsh_sysd_hold (BshSysdLock lock, gboolean hold)
{
  g_assert_cmpint (lock, ==, BSH_SYSD_CALL);
  wake_lock = hold;
}

void bsh_sysd_request (const char *request, guint timeout, GCancellable *cancel,
                       GAsyncReadyCallback callback, gpointer data)
{
  g_assert_not_reached ();
}

char *bsh_sysd_finish (GAsyncResult *result, GError **error)
{
  g_assert_not_reached ();
}

BshShell *bsh_shell_get_default (void) { return NULL; }
void homescreen_toast (struct bsh_homescreen *hs, const char *text) {}

BshCall *bsh_call_new (BshCellularCall *call)
{
  g_set_object (&displayed_call, call);
  return (BshCall *) g_object_new (G_TYPE_OBJECT, NULL);
}

static void action_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;
  g_assert_true (bsh_cellular_manager_action_finish (source, result, &error));
  g_assert_no_error (error);
  if (data)
    *(gboolean *) data = TRUE;
}

void bsh_call_accept (BshCall *call)
{
  bsh_cellular_manager_call_action (displayed_call, TRUE, action_done, NULL);
}

void bsh_call_hangup (BshCall *call) { g_assert_not_reached (); }

static GVariant *
get_property (GDBusConnection *bus, const char *sender, const char *path, const char *interface,
              const char *property, GError **error, gpointer data)
{
  Mock *mock = data;
  const char *calls[] = { mock->call_id ? CALL_PATH : NULL, NULL };
  const char *bearers[] = { mock->listed_bearer ? BEARER_PATH : NULL, NULL };

  if (!strcmp (property, "Profile")) return g_variant_new_string (mock->profile);
  if (!strcmp (property, "State"))
    return g_variant_new_int32 (!strcmp (interface, CALL) ? mock->call_state : mock->state);
  if (!strcmp (property, "StateFailedReason")) return g_variant_new_uint32 (mock->state == -1 ? 2 : 0);
  if (!strcmp (property, "EmergencyOnly")) return g_variant_new_boolean (mock->state <= 2);
  if (!strcmp (property, "Sim")) return g_variant_new_object_path (mock->sim_path);
  if (!strcmp (property, "UnlockRequired")) return g_variant_new_uint32 (mock->lock);
  if (!strcmp (property, "PowerState")) return g_variant_new_uint32 (mock->power);
  if (!strcmp (property, "UnlockRetries")) return g_variant_new_parsed ("{uint32 2: uint32 3}");
  if (!strcmp (property, "SignalQuality")) return g_variant_new ("(ub)", mock->state == -1 ? 0u : 67u, TRUE);
  if (!strcmp (property, "AccessTechnologies")) return g_variant_new_uint32 (1u << 14);
  if (!strcmp (property, "RegistrationState")) return g_variant_new_uint32 (mock->state >= 8 ? 5 : 0);
  if (!strcmp (property, "OperatorName")) return g_variant_new_string ("Test operator");
  if (!strcmp (property, "Calls")) return g_variant_new_objv (calls, -1);
  if (!strcmp (property, "Bearers")) return g_variant_new_objv (bearers, -1);
  if (!strcmp (property, "Connected")) return g_variant_new_boolean (mock->connected);
  if (!strcmp (property, "Direction")) return g_variant_new_int32 (mock->outgoing ? 2 : 1);
  if (!strcmp (property, "Number")) return g_variant_new_string (mock->outgoing ? mock->dialed_number : "090-0000-0001");
  g_assert_not_reached ();
}

static GVariant *
modem_properties (Mock *mock, gboolean new_data_interfaces)
{
  GVariantBuilder interfaces;
  g_variant_builder_init (&interfaces, G_VARIANT_TYPE ("a{sa{sv}}"));
  for (guint i = 0; modem_interfaces[i]; i++) {
    if (!mock->modem_ids[i] || (new_data_interfaces && i != 1 && i != 3))
      continue;
    const char *name = modem_interfaces[i];
    GDBusInterfaceInfo *iface = g_dbus_node_info_lookup_interface (mock->info, name);
    GVariantBuilder props;

    g_variant_builder_init (&props, G_VARIANT_TYPE_VARDICT);
    for (guint p = 0; iface->properties && iface->properties[p]; p++) {
      const char *key = iface->properties[p]->name;
      g_variant_builder_add (&props, "{sv}", key,
                             get_property (mock->bus, NULL, mock->path, name, key, NULL, mock));
    }
    g_variant_builder_add (&interfaces, "{sa{sv}}", name, &props);
  }
  return g_variant_builder_end (&interfaces);
}

static void
emit (Mock *mock, const char *path, const char *interface, const char *signal, GVariant *args)
{
  g_autoptr(GError) error = NULL;
  g_assert_true (g_dbus_connection_emit_signal (mock->bus, NULL, path, interface, signal, args, &error));
  g_assert_no_error (error);
}

static void
changed (Mock *mock, const char *path, const char *interface, const char *property)
{
  GVariantBuilder props;
  g_variant_builder_init (&props, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&props, "{sv}", property,
                         get_property (mock->bus, NULL, path, interface, property, NULL, mock));
  /* PropertiesChanged always carries an array, even without invalidated names. */
  emit (mock, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
        g_variant_new ("(sa{sv}@as)", interface, &props, g_variant_new_strv (NULL, 0)));
}

static void
call_state (Mock *mock, int state, guint reason)
{
  int old = mock->call_state;
  mock->call_state = state;
  emit (mock, CALL_PATH, CALL, "StateChanged", g_variant_new ("(iiu)", old, state, reason));
  changed (mock, CALL_PATH, CALL, "State");
}

static guint register_interface (Mock *mock, const char *path, const char *interface);

static void
method_call (GDBusConnection *bus, const char *sender, const char *path, const char *interface,
             const char *method, GVariant *args, GDBusMethodInvocation *invocation, gpointer data)
{
  Mock *mock = data;
  GVariant *reply = NULL;

  if (!strcmp (method, "GetManagedObjects")) {
    GVariantBuilder objects;
    g_variant_builder_init (&objects, G_VARIANT_TYPE ("a{oa{sa{sv}}}"));
    g_variant_builder_add (&objects, "{o@a{sa{sv}}}", mock->path, modem_properties (mock, FALSE));
    reply = g_variant_new ("(a{oa{sa{sv}}})", &objects);
  } else if (!strcmp (method, "SendPin")) {
    mock->lock = 1;
    mock->state = 3;
    changed (mock, mock->path, MODEM, "UnlockRequired");
    changed (mock, mock->path, MODEM, "State");
    mock->modem_ids[1] = register_interface (mock, mock->path, GPP);
    mock->modem_ids[3] = register_interface (mock, mock->path, SIMPLE);
    emit (mock, ROOT, MANAGER, "InterfacesAdded",
          g_variant_new ("(o@a{sa{sv}})", mock->path, modem_properties (mock, TRUE)));
  } else if (!strcmp (method, "CreateCall")) {
    g_autoptr(GVariant) props = g_variant_get_child_value (args, 0);
    g_clear_pointer (&mock->dialed_number, g_free);
    g_assert_true (g_variant_lookup (props, "number", "s", &mock->dialed_number));
    mock->create_path = mock->path;
    g_assert_cmpstr (path, ==, mock->path);
    if (mock->delay_create) {
      mock->pending_create = invocation;
      return;
    }
    g_assert_cmpuint (mock->call_id, ==, 0);
    mock->outgoing = TRUE;
    mock->call_state = 0;
    mock->call_id = register_interface (mock, CALL_PATH, CALL);
    changed (mock, mock->path, VOICE, "Calls");
    emit (mock, mock->path, VOICE, "CallAdded", g_variant_new ("(o)", CALL_PATH));
    reply = g_variant_new ("(o)", CALL_PATH);
  } else if (!strcmp (method, "Start")) {
    mock->start_count++;
    call_state (mock, 1, 1);
  } else if (!strcmp (method, "Accept")) {
    mock->accepted = TRUE;
    call_state (mock, 4, 3);
  } else if (!strcmp (method, "DeleteCall")) {
    const char *call;
    g_variant_get (args, "(&o)", &call);
    g_assert_cmpstr (call, ==, CALL_PATH);
    g_assert_cmpint (mock->call_state, ==, 7);
    g_assert_cmpint (g_get_monotonic_time () - mock->terminated_at, >=, 1800 * 1000);
    g_assert_true (g_dbus_connection_unregister_object (bus, mock->call_id));
    mock->call_id = 0;
    mock->deleted = TRUE;
    changed (mock, mock->path, VOICE, "Calls");
    emit (mock, mock->path, VOICE, "CallDeleted", g_variant_new ("(o)", CALL_PATH));
  } else if (!strcmp (method, "Connect")) {
    g_autoptr(GVariant) props = g_variant_get_child_value (args, 0);
    const char *apn = NULL;
    guint family = 0;
    g_assert_true (g_variant_lookup (props, "apn", "&s", &apn));
    g_assert_cmpstr (apn, ==, mock->apn);
    g_assert_true (g_variant_lookup (props, "ip-type", "u", &family));
    g_assert_cmpuint (family, ==, 1);
    mock->checked_apn = TRUE;
    mock->connect_path = mock->path;
    g_assert_cmpstr (path, ==, mock->path);
    if (mock->delay_connect) {
      g_assert_null (mock->pending_connect);
      mock->pending_connect = invocation;
      return;
    }
    mock->connected = TRUE;
    changed (mock, BEARER_PATH, BEARER, "Connected");
    if (!mock->listed_bearer) {
      mock->listed_bearer = TRUE;
      changed (mock, mock->path, MODEM, "Bearers");
    }
    reply = g_variant_new ("(o)", BEARER_PATH);
  } else if (!strcmp (method, "Disconnect")) {
    const char *bearer;
    g_variant_get (args, "(&o)", &bearer);
    g_assert_cmpstr (bearer, ==, "/");
    mock->disconnect_count++;
    mock->connected = FALSE;
    /* Disconnect leaves the bearer in the list, so its own proxy must update. */
    changed (mock, BEARER_PATH, BEARER, "Connected");
  } else if (!strcmp (method, "Enable")) {
    gboolean on;
    g_variant_get (args, "(b)", &on);
    mock->enable_count++;
    if (on) {
      g_assert_cmpint (mock->state, ==, 3);
      /* MM's enabling sequence powers up before registering. */
      mock->power = 3;
      changed (mock, mock->path, MODEM, "PowerState");
      mock->state = 8;
    } else if (mock->state != 2) {
      mock->state = 3;
    }
    changed (mock, mock->path, MODEM, "State");
    if (mock->modem_ids[1])
      changed (mock, mock->path, GPP, "RegistrationState");
  } else if (!strcmp (method, "SetPowerState")) {
    guint power;
    g_variant_get (args, "(u)", &power);
    g_assert_cmpuint (power, ==, 2);
    /* The shell must disable first. A locked modem remains locked after disabling. */
    g_assert_true (mock->state == 3 || mock->state == 2);
    g_assert_cmpuint (mock->power, ==, 3);
    mock->low_count++;
    mock->power = power;
    changed (mock, mock->path, MODEM, "PowerState");
  } else {
    g_assert_not_reached ();
  }
  g_dbus_method_invocation_return_value (invocation, reply);
}

static guint
register_interface (Mock *mock, const char *path, const char *interface)
{
  static const GDBusInterfaceVTable vtable = { method_call, get_property, NULL };
  g_autoptr(GError) error = NULL;
  guint id = g_dbus_connection_register_object (mock->bus, path,
    g_dbus_node_info_lookup_interface (mock->info, interface), &vtable, mock, NULL, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (id, !=, 0);
  return id;
}

static void
register_modem (Mock *mock, const char *path)
{
  mock->path = path;
  for (guint i = 0; modem_interfaces[i]; i++)
    if (mock->state >= 3 || i == 0 || i == 2)
      mock->modem_ids[i] = register_interface (mock, path, modem_interfaces[i]);
}

#define WAIT_FOR(condition) G_STMT_START { \
  gint64 deadline = g_get_monotonic_time () + 5 * G_USEC_PER_SEC; \
  while (!(condition) && g_get_monotonic_time () < deadline) { \
    g_main_context_iteration (NULL, FALSE); \
    g_usleep (1000); \
  } \
  g_assert_true (condition); \
} G_STMT_END


static void
action_failed (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;
  g_assert_false (bsh_cellular_manager_action_finish (source, result, &error));
  g_assert_nonnull (error);
  *(gboolean *) data = TRUE;
}

static void
test_emergency_dial (BshCellularManager *cm, Mock *mock, BshCellularSlot *slot,
                     const char *number)
{
  guint starts = mock->start_count;
  gboolean dialed = FALSE;
  g_assert_true (bsh_cellular_manager_get_emergency_slot (cm, number) == slot);
  g_assert_null (bsh_cellular_manager_get_emergency_slot (cm, "090-0000-0001"));
  g_assert_null (bsh_cellular_manager_get_emergency_slot (cm, "1100"));
  g_assert_null (bsh_cellular_manager_get_emergency_slot (cm, "000"));
  bsh_cellular_manager_dial (slot, number, action_done, &dialed);
  WAIT_FOR (dialed);
  g_assert_cmpstr (mock->create_path, ==, mock->path);
  g_assert_cmpstr (mock->dialed_number, ==, number);
  g_assert_cmpuint (mock->start_count, ==, starts + 1);
  WAIT_FOR (displayed_call && !g_strcmp0 (bsh_cellular_call_get_state (displayed_call),
                                         "initializing"));
  g_assert_cmpstr (bsh_cellular_call_get_direction (displayed_call), ==, "outgoing");
  g_assert_true (bsh_cellular_manager_has_calls (cm));
  g_assert_true (wake_lock);
}

static void
acquire_feedback_name (Mock *mock)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) reply = g_dbus_connection_call_sync (mock->bus, "org.freedesktop.DBus",
    "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
    g_variant_new ("(su)", FEEDBACK, 0),
    G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error (error);
  guint result;
  g_variant_get (reply, "(u)", &result);
  g_assert_cmpuint (result, ==, 1);
}

static void
set_profile (Mock *mock, const char *profile)
{
  mock->profile = profile;
  changed (mock, FEEDBACK_PATH, FEEDBACK, "Profile");
  WAIT_FOR (g_str_equal (bsh_manner_profile (), profile));
}

static void
expect_audio (int fd, const char *expected)
{
  char buf[64];
  ssize_t n = 0;
  if (expected) {
    WAIT_FOR (n > 0 || (n = read (fd, buf, sizeof buf)) > 0);
    g_assert_cmpmem (buf, n, expected, strlen (expected));
  }
  g_assert_cmpint (read (fd, buf, sizeof buf), <=, 0);
}

static int
test_profiles (BshCellularManager *cm, Mock *mock, const char *fifo)
{
  int fd = open (fifo, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  g_assert_cmpint (fd, >=, 0);
  bsh_manner_start (cm, NULL);
  expect_audio (fd, "manner 0\n"); /* no feedbackd at startup */
  g_autoptr(GError) error = NULL;
  g_autoptr(GDBusConnection) first = g_dbus_connection_new_for_address_sync (
    g_getenv ("DBUS_SESSION_BUS_ADDRESS"),
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
    NULL, NULL, &error);
  g_assert_no_error (error);
  Mock service = { .bus = first, .info = mock->info, .profile = "full" };
  guint id = register_interface (&service, FEEDBACK_PATH, FEEDBACK);
  acquire_feedback_name (&service);
  expect_audio (fd, "manner 0\n");
  set_profile (&service, "quiet");
  expect_audio (fd, "manner 1\n");
  set_profile (&service, "silent");
  expect_audio (fd, NULL);
  g_assert_true (g_dbus_connection_unregister_object (first, id));
  g_assert_true (g_dbus_connection_close_sync (first, NULL, &error));
  mock->profile = "silent";
  register_interface (mock, FEEDBACK_PATH, FEEDBACK);
  acquire_feedback_name (mock);
  expect_audio (fd, "manner 1\n"); /* no intervening unmute */
  bsh_manner_stop ();
  bsh_manner_start (cm, NULL);
  expect_audio (fd, "manner 1\n");
  close (fd);
  set_profile (mock, "full"); /* no reader for the first attempt */
  fd = open (fifo, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  g_assert_cmpint (fd, >=, 0);
  expect_audio (fd, "manner 0\n");
  return fd;
}

static void
test_modem (void)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GTestDBus) test_bus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml (xml, &error);
  g_assert_no_error (error);
  g_test_dbus_up (test_bus);
  const char *address = g_test_dbus_get_bus_address (test_bus);
  g_setenv ("DBUS_SYSTEM_BUS_ADDRESS", address, TRUE);
  /* The manager keeps the shared system connection; g_test_dbus_down must not make
   * GDBus raise SIGTERM in the test when that bus goes away. */
  g_autoptr(GDBusConnection) shared = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
  g_assert_no_error (error);
  g_dbus_connection_set_exit_on_close (shared, FALSE);

  g_autoptr(GDBusConnection) bus = g_dbus_connection_new_for_address_sync (address,
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
    NULL, NULL, &error);
  g_assert_no_error (error);
  g_autoptr(GVariant) name = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus",
    "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName", g_variant_new ("(su)", MM, 0),
    G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error (error);
  g_assert_nonnull (name);

  g_autofree char *apn = g_uuid_string_random ();
  g_assert_true (bsh_shell_ini_set ("cellular", "apn", apn, &error));
  g_assert_no_error (error);
  Mock mock = { .bus = bus, .info = info, .apn = apn, .sim_path = SIM_PATH, .lock = 2, .state = 2, .power = 3 };
  register_interface (&mock, ROOT, MANAGER);
  guint sim_id = register_interface (&mock, SIM_PATH, SIM);
  guint bearer_id = register_interface (&mock, BEARER_PATH, BEARER);
  register_modem (&mock, ROOT "/Modem/0");

  BshCellularManager *cm = bsh_cellular_manager_get_default ();
  g_autofree char *fifo = g_build_filename (g_get_user_config_dir (), "login1-control", NULL);
  g_setenv ("BANANUI_LOGIN1_CONTROL", fifo, TRUE);
  g_assert_cmpint (mkfifo (fifo, 0600), ==, 0);
  int fd = open (fifo, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  g_assert_cmpint (fd, >=, 0);
  char buffer[16];
  bsh_cellular_manager_start_power_save (cm, TRUE);
  g_assert_cmpint (read (fd, buffer, sizeof buffer), ==, 6);
  g_assert_cmpmem (buffer, 6, "sleep\n", 6);
  /* The subscription to NameOwnerChanged goes out on the shared connection, and the names
   * below on another one. Wait until the bus has the first before sending the second. */
  g_autoptr(GVariant) synced = g_dbus_connection_call_sync (shared, "org.freedesktop.DBus",
    "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetId", NULL, G_VARIANT_TYPE ("(s)"),
    G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error (error);
  g_assert_nonnull (synced);
  for (guint i = 0; i < 2; i++) {
    g_autoptr(GVariant) acquired = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus",
      "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
      g_variant_new ("(su)", "org.freedesktop.login1", 0), G_VARIANT_TYPE ("(u)"),
      G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
    g_assert_no_error (error);
    ssize_t n = 0;
    WAIT_FOR (n > 0 || (n = read (fd, buffer, sizeof buffer)) > 0);
    g_assert_cmpint (n, ==, 6);
    g_assert_cmpmem (buffer, 6, "sleep\n", 6);
    g_autoptr(GVariant) released = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus",
      "/org/freedesktop/DBus", "org.freedesktop.DBus", "ReleaseName",
      g_variant_new ("(s)", "org.freedesktop.login1"), G_VARIANT_TYPE ("(u)"),
      G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
    g_assert_no_error (error);
  }
  WAIT_FOR (bsh_cellular_manager_is_modem_locked (cm));
  g_autoptr(GPtrArray) slots = bsh_cellular_manager_get_sim_slots (cm);
  g_assert_cmpuint (slots->len, ==, 1);
  BshCellularSlot *slot = g_ptr_array_index (slots, 0);
  g_assert_true (bsh_cellular_slot_get_card_present (slot));
  g_assert_cmpstr (bsh_cellular_slot_get_lock (slot), ==, "pin");
  g_autofree char *audio = g_build_filename (g_get_user_config_dir (), "audio-request", NULL);
  g_assert_cmpint (mkfifo (audio, 0600), ==, 0);
  int reader = test_profiles (cm, &mock, audio);
  test_emergency_dial (cm, &mock, slot, "112");
  expect_audio (reader, "manner 1\n");
  call_state (&mock, 4, 3);
  WAIT_FOR (!g_strcmp0 (bsh_cellular_call_get_state (displayed_call), "active"));
  call_state (&mock, 5, 3);
  WAIT_FOR (!g_strcmp0 (bsh_cellular_call_get_state (displayed_call), "hold"));
  expect_audio (reader, NULL);
  mock.terminated_at = g_get_monotonic_time ();
  call_state (&mock, 7, 4);
  WAIT_FOR (mock.deleted);
  expect_audio (reader, "manner 0\n");
  mock.deleted = FALSE;
  mock.outgoing = FALSE;
  g_assert_true (bsh_cellular_manager_set_airplane_mode (cm, TRUE));
  WAIT_FOR (mock.low_count == 1);
  g_assert_cmpuint (mock.enable_count, ==, 1);
  g_assert_cmpuint (mock.power, ==, 2);
  g_assert_cmpint (mock.state, ==, 2);
  g_assert_true (bsh_cellular_manager_set_airplane_mode (cm, FALSE));
  gboolean unlocked = FALSE;
  bsh_cellular_manager_unlock (slot, "pin", "0000", action_done, &unlocked);
  WAIT_FOR (unlocked);
  WAIT_FOR (!bsh_cellular_manager_is_modem_locked (cm));
  WAIT_FOR (!g_strcmp0 (bsh_cellular_slot_get_network_state (slot), "registered"));
  g_assert_null (bsh_cellular_manager_get_emergency_slot (cm, "112"));
  g_assert_true (bsh_cellular_slot_get_roaming (slot));
  g_assert_cmpuint (bsh_cellular_slot_get_signal (slot), ==, 67);
  g_assert_cmpstr (bsh_cellular_slot_get_network_technology (slot), ==, "lte");

  g_assert_cmpuint (mock.enable_count, ==, 2);
  g_assert_cmpuint (mock.power, ==, 3);

  const guint locks[] = { 4, 3, 4, 5, 4, 6, 1 };
  for (guint i = 0; i < G_N_ELEMENTS (locks); i++) {
    mock.lock = locks[i];
    changed (&mock, mock.path, MODEM, "UnlockRequired");
    const char *expected = mock.lock == 4 ? "puk" : "none";
    WAIT_FOR (!g_strcmp0 (bsh_cellular_slot_get_lock (slot), expected));
    g_assert_cmpint (bsh_cellular_manager_is_modem_locked (cm), ==, mock.lock == 4);
  }

  set_profile (&mock, "quiet");
  expect_audio (reader, "manner 1\n");
  mock.call_state = 3;
  mock.call_id = register_interface (&mock, CALL_PATH, CALL);
  changed (&mock, mock.path, VOICE, "Calls");
  emit (&mock, mock.path, VOICE, "CallAdded", g_variant_new ("(o)", CALL_PATH));
  WAIT_FOR (bsh_cellular_manager_has_calls (cm));
  g_assert_true (wake_lock);
  g_assert_cmpstr (bsh_cellular_call_get_state (displayed_call), ==, "ringing");
  g_assert_cmpstr (bsh_cellular_call_get_direction (displayed_call), ==, "incoming");
  bsh_cellular_manager_accept_calls (cm);
  WAIT_FOR (!g_strcmp0 (bsh_cellular_call_get_state (displayed_call), "active"));
  g_assert_true (mock.accepted);
  g_assert_true (wake_lock);
  mock.terminated_at = g_get_monotonic_time ();
  call_state (&mock, 7, 4);
  WAIT_FOR (!bsh_cellular_manager_has_calls (cm));
  g_assert_cmpstr (bsh_cellular_call_get_state (displayed_call), ==, "ending");
  g_assert_false (wake_lock);
  g_assert_false (mock.deleted);
  WAIT_FOR (mock.deleted);

  expect_audio (reader, NULL);
  set_profile (&mock, "full");
  expect_audio (reader, "manner 0\n");
  bsh_manner_stop ();
  close (reader);
  g_unlink (audio);

  mock.delay_connect = TRUE;
  g_assert_true (bsh_shell_ini_set ("cellular", "data", "true", &error));
  g_assert_no_error (error);
  WAIT_FOR (mock.pending_connect != NULL);
  g_assert_true (bsh_shell_ini_set ("cellular", "data", "false", &error));
  g_assert_no_error (error);
  WAIT_FOR (mock.disconnect_count == 1);
  /* Report the cancellation only after the user has asked to connect again. */
  g_assert_true (bsh_shell_ini_set ("cellular", "data", "true", &error));
  g_assert_no_error (error);
  mock.delay_connect = FALSE;
  WAIT_FOR (bsh_cellular_manager_get_data_active (cm));
  g_dbus_method_invocation_return_dbus_error (g_steal_pointer (&mock.pending_connect),
    "org.freedesktop.ModemManager1.Error.Core.Cancelled", "Connection attempt cancelled");
  g_assert_true (mock.checked_apn);
  g_assert_true (bsh_cellular_manager_set_airplane_mode (cm, TRUE));
  WAIT_FOR (mock.low_count == 2 && !bsh_cellular_manager_get_data_active (cm));
  g_assert_true (bsh_cellular_manager_get_airplane_mode (cm));
  g_assert_cmpuint (mock.enable_count, ==, 3);
  g_assert_cmpuint (mock.power, ==, 2);
  g_assert_cmpint (mock.state, ==, 3);
  g_assert_true (bsh_shell_ini_set ("cellular", "data", "false", &error));
  g_assert_no_error (error);
  g_assert_true (bsh_cellular_manager_set_airplane_mode (cm, FALSE));
  WAIT_FOR (mock.enable_count == 4);
  g_assert_cmpuint (mock.power, ==, 3);
  g_assert_cmpint (mock.state, ==, 8);

  /* Keep a call and data active while replacing the modem. */
  mock.call_id = register_interface (&mock, CALL_PATH, CALL);
  mock.call_state = 3;
  changed (&mock, mock.path, VOICE, "Calls");
  WAIT_FOR (bsh_cellular_manager_has_calls (cm));
  BshCellularCall *old_call = g_object_ref (displayed_call);
  g_assert_true (bsh_shell_ini_set ("cellular", "data", "true", &error));
  g_assert_no_error (error);
  WAIT_FOR (bsh_cellular_manager_get_data_active (cm));

  gboolean dial_failed = FALSE;
  mock.delay_create = TRUE;
  BshCellularSlot *old_slot = g_object_ref (slot);
  bsh_cellular_manager_dial (old_slot, "090-0000-0001", action_failed, &dial_failed);
  WAIT_FOR (mock.pending_create != NULL);

  g_assert_true (g_dbus_connection_unregister_object (bus, mock.call_id));
  mock.call_id = 0;
  g_assert_true (g_dbus_connection_unregister_object (bus, sim_id));
  g_assert_true (g_dbus_connection_unregister_object (bus, bearer_id));
  for (guint i = 0; modem_interfaces[i]; i++) {
    g_assert_true (g_dbus_connection_unregister_object (bus, mock.modem_ids[i]));
    mock.modem_ids[i] = 0;
  }
  emit (&mock, ROOT, MANAGER, "InterfacesRemoved",
        g_variant_new ("(o^as)", mock.path, modem_interfaces));
  GHashTable *model_slots = NULL;
  g_object_get (cm, "slots", &model_slots, NULL);
  WAIT_FOR (g_hash_table_size (model_slots) == 0);
  g_assert_null (bsh_cellular_manager_get_emergency_slot (cm, "110"));
  g_assert_false (bsh_cellular_manager_has_calls (cm));
  g_assert_false (wake_lock);
  WAIT_FOR (dial_failed);
  mock.delay_create = FALSE;
  mock.sim_path = "/";
  mock.state = -1;
  mock.lock = 0;
  mock.listed_bearer = FALSE;
  mock.connected = FALSE;
  register_modem (&mock, ROOT "/Modem/1");
  emit (&mock, ROOT, MANAGER, "InterfacesAdded",
        g_variant_new ("(o@a{sa{sv}})", mock.path, modem_properties (&mock, FALSE)));
  WAIT_FOR (g_hash_table_size (model_slots) == 1);
  g_hash_table_unref (model_slots);
  g_clear_pointer (&slots, g_ptr_array_unref);
  slots = bsh_cellular_manager_get_sim_slots (cm);
  slot = g_ptr_array_index (slots, 0);
  g_assert_true (slot != old_slot);
  g_assert_false (bsh_cellular_slot_get_card_present (slot));
  g_assert_false (bsh_cellular_manager_is_modem_locked (cm));
  g_assert_cmpstr (bsh_cellular_slot_get_network_state (slot), ==, "unknown");
  g_assert_cmpstr (bsh_cellular_slot_get_network_operator (slot), ==, "");
  g_assert_cmpuint (bsh_cellular_slot_get_signal (slot), ==, 0);
  WAIT_FOR (!bsh_cellular_manager_get_data_active (cm));

  gboolean stale_slot = FALSE;
  bsh_cellular_manager_dial (old_slot, "090-0000-0001", action_failed, &stale_slot);
  WAIT_FOR (stale_slot);

  test_emergency_dial (cm, &mock, slot, "110");
  gboolean stale_call = FALSE;
  bsh_cellular_manager_call_action (old_call, TRUE, action_failed, &stale_call);
  WAIT_FOR (stale_call);
  /* Even a successful late reply pointing to a live call must not start it. */
  g_dbus_method_invocation_return_value (g_steal_pointer (&mock.pending_create),
                                        g_variant_new ("(o)", CALL_PATH));

  mock.sim_path = ROOT "/SIM/1";
  mock.lock = 1;
  mock.state = 8;
  register_interface (&mock, mock.sim_path, SIM);
  register_interface (&mock, BEARER_PATH, BEARER);
  mock.modem_ids[1] = register_interface (&mock, mock.path, GPP);
  mock.modem_ids[3] = register_interface (&mock, mock.path, SIMPLE);
  emit (&mock, ROOT, MANAGER, "InterfacesAdded",
        g_variant_new ("(o@a{sa{sv}})", mock.path, modem_properties (&mock, TRUE)));
  changed (&mock, mock.path, MODEM, "Sim");
  changed (&mock, mock.path, MODEM, "State");
  changed (&mock, mock.path, MODEM, "UnlockRequired");
  changed (&mock, mock.path, MODEM, "SignalQuality");
  WAIT_FOR (bsh_cellular_manager_get_data_active (cm));
  g_assert_cmpstr (mock.connect_path, ==, ROOT "/Modem/1");
  g_assert_cmpstr (bsh_cellular_slot_get_network_state (slot), ==, "registered");
  g_assert_cmpstr (bsh_cellular_slot_get_network_operator (slot), ==, "Test operator");
  g_assert_cmpuint (bsh_cellular_slot_get_signal (slot), ==, 67);
  g_assert_true (bsh_cellular_slot_get_card_present (slot));
  g_assert_cmpuint (mock.start_count, ==, 2);
  g_free (mock.dialed_number);
  g_object_unref (old_slot);
  g_object_unref (old_call);
  g_clear_object (&displayed_call);
  g_assert_cmpint (read (fd, buffer, sizeof buffer), <=, 0);
  close (fd);
  g_unlink (fifo);
  g_object_unref (cm);
  g_dbus_connection_close_sync (bus, NULL, NULL);
  g_test_dbus_down (test_bus);
}

static void
test_power_fifo (void)
{
  g_autofree char *fifo = g_build_filename (g_get_user_config_dir (), "login1-control", NULL);
  char buffer[8];
  g_assert_cmpint (mkfifo (fifo, 0600), ==, 0);
  int fd = open (fifo, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  g_assert_cmpint (fd, >=, 0);
  g_setenv ("BANANUI_LOGIN1_CONTROL", fifo, TRUE);

  BshCellularManager *cm = bsh_cellular_manager_get_default ();
  bsh_cellular_manager_start_power_save (cm, FALSE);
  bsh_cellular_manager_set_power_save (cm, FALSE);
  g_assert_cmpint (read (fd, buffer, sizeof buffer), ==, 5);
  g_assert_cmpmem (buffer, 5, "wake\n", 5);
  bsh_cellular_manager_set_power_save (cm, TRUE);
  g_assert_cmpint (read (fd, buffer, sizeof buffer), ==, 6);
  g_assert_cmpmem (buffer, 6, "sleep\n", 6);
  bsh_cellular_manager_set_power_save (cm, FALSE);
  g_assert_cmpint (read (fd, buffer, sizeof buffer), ==, 5);
  g_assert_cmpmem (buffer, 5, "wake\n", 5);
  close (fd);
  g_unlink (fifo);
  g_object_unref (cm);
}

static void
dispatch_power_retry (guint delay)
{
  GSource *source = g_main_context_find_source_by_id (NULL, retry_source);
  g_assert_nonnull (source);
  g_assert_cmpuint (retry_delay, ==, delay);
  g_source_ref (source);
  retry_source = 0;
  retry_clock += delay * G_USEC_PER_SEC;
  /* Dispatch only this timer. The fixture has no buses, so unrelated
   * object manager callbacks would report connection failures. */
  g_source_set_priority (source, G_PRIORITY_HIGH);
  g_source_set_ready_time (source, 0);
  while (!g_source_is_destroyed (source))
    g_main_context_iteration (NULL, FALSE);
  g_source_unref (source);
}

static void
test_power_fifo_retry (void)
{
  const guint delays[] = { 2, 4, 8, 16, 32, 60, 60, 60 };
  g_autofree char *fifo = g_build_filename (g_get_user_config_dir (), "login1-control", NULL);
  g_setenv ("BANANUI_LOGIN1_CONTROL", fifo, TRUE);
  g_assert_cmpint (mkfifo (fifo, 0600), ==, 0);
  BshCellularManager *cm = bsh_cellular_manager_get_default ();
  retry_clock = __real_g_get_monotonic_time ();

  bsh_cellular_manager_start_power_save (cm, TRUE);
  for (guint i = 0; i < G_N_ELEMENTS (delays); i++)
    dispatch_power_retry (delays[i]);
  g_assert_cmpuint (retry_source, ==, 0);

  bsh_cellular_manager_set_power_save (cm, FALSE);
  guint wake_source = retry_source;
  g_assert_cmpuint (wake_source, !=, 0);
  bsh_cellular_manager_set_power_save (cm, TRUE);
  g_assert_null (g_main_context_find_source_by_id (NULL, wake_source));
  int fd = open (fifo, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  g_assert_cmpint (fd, >=, 0);
  dispatch_power_retry (2);
  char buffer[16];
  g_assert_cmpint (read (fd, buffer, sizeof buffer), ==, 6);
  g_assert_cmpmem (buffer, 6, "sleep\n", 6);
  g_assert_cmpuint (retry_source, ==, 0);

  retry_clock = 0;
  close (fd);
  g_unlink (fifo);
  g_object_unref (cm);
}

int
main (int argc, char **argv)
{
  g_autofree char *dir = g_dir_make_tmp ("shell-mm-test-XXXXXX", NULL);
  g_assert_nonnull (dir);
  g_setenv ("XDG_CONFIG_HOME", dir, TRUE);
  g_setenv ("BANANUI_SYS_DIR", dir, TRUE);
  g_unsetenv ("BANANUI_AUDIO_REQUEST");
  g_autofree char *address = g_strdup_printf ("unix:path=%s/no-bus", dir);
  g_setenv ("DBUS_SYSTEM_BUS_ADDRESS", address, TRUE);
  g_setenv ("DBUS_SESSION_BUS_ADDRESS", address, TRUE);
  g_setenv ("BANANUI_MODEM_BACKEND", "mm", TRUE);
  g_setenv ("BANANUI_RFKILL_DIR", "", TRUE);
  /* Seed the user file so the production shell.ini writer stays in the fixture. */
  g_autofree char *config = g_build_filename (dir, "bananui", NULL);
  g_autofree char *ini = g_build_filename (config, "shell.ini", NULL);
  g_autofree char *lock = g_strconcat (ini, ".lock", NULL);
  g_assert_cmpint (g_mkdir (config, 0700), ==, 0);
  g_assert_true (g_file_set_contents (ini, "", 0, NULL));

  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/mm/private-bus", test_modem);
  g_test_add_func ("/mm/power-fifo", test_power_fifo);
  g_test_add_func ("/mm/power-fifo-retry", test_power_fifo_retry);
  int result = g_test_run ();
  g_unlink (lock);
  g_unlink (ini);
  g_rmdir (config);
  g_rmdir (dir);
  return result;
}
