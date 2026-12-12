/* SPDX-License-Identifier: GPL-3.0-or-later
 * Exercise the real D-Bus manager; only compositor/pop-up effects are stubbed.
 */
#include "notification_manager.h"
#include "notification.h"
#include "shell.h"
#include "app_launch.h"
#include <glib/gstdio.h>

static BshNotificationManager *manager;
static gboolean dismiss_during_popup;
static guint launches;
static char *last_event;

GType bsh_notification_get_type(void) { return G_TYPE_OBJECT; }
BshNotification *bsh_notification_new(const char *event, gboolean urgent)
{
  g_free(last_event);
  last_event = g_strdup(event);
  if (dismiss_during_popup)
    bsh_notification_manager_dismiss(manager, bsh_notification_manager_get(manager, 0)->id);
  return (BshNotification *)g_object_new(G_TYPE_OBJECT, NULL);
}
void bsh_notification_set(BshNotification *self, const char *summary,
                           const char *body, const char *icon) {}
BshShell *bsh_shell_get_default(void) { return NULL; }
void bsh_shell_wake(BshShell *shell) {}
void bsh_app_launch(GDesktopAppInfo *app) { launches++; }

static GTestDBus *bus;
static GDBusConnection *client_a, *client_b;
typedef struct { gboolean done; GVariant *reply; GError *error; } Reply;

static void received(GObject *source, GAsyncResult *result, gpointer data)
{
  Reply *reply = data;
  reply->reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &reply->error);
  reply->done = TRUE;
}

static GVariant *call(GDBusConnection *client, const char *method,
                       GVariant *parameters, GError **error)
{
  Reply reply = { 0 };
  g_dbus_connection_call(client, "org.freedesktop.Notifications",
    "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
    method, parameters, NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, received, &reply);
  while (!reply.done) g_main_context_iteration(NULL, TRUE);
  if (reply.error) g_propagate_error(error, reply.error);
  return reply.reply;
}

static guint send_notification_full(GDBusConnection *client, guint replace,
                                    const char *summary, const char *body,
                                    const char *desktop_entry, int timeout,
                                    gboolean resident, const char *const *actions)
{
  GVariantBuilder hints;
  g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&hints, "{sv}", "resident", g_variant_new_boolean(resident));
  if (desktop_entry)
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string(desktop_entry));
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) reply = call(client, "Notify",
    g_variant_new("(susss@as@a{sv}i)", "テスト", replace, "", summary,
      body, g_variant_new_strv(actions, actions ? -1 : 0),
      g_variant_builder_end(&hints), timeout), &error);
  g_assert_no_error(error);
  guint id = 0;
  g_variant_get(reply, "(u)", &id);
  return id;
}

static guint send_notification(GDBusConnection *client, guint replace,
                               const char *summary, int timeout, gboolean resident,
                               const char *const *actions)
{
  return send_notification_full(client, replace, summary, "<b>本文</b>", NULL,
                                timeout, resident, actions);
}

static void clear_all(void)
{
  while (bsh_notification_manager_count(manager)) {
    guint id = bsh_notification_manager_get(manager, 0)->id;
    bsh_notification_manager_dismiss(manager, id);
  }
}

static void spin(guint milliseconds)
{
  gint64 deadline = g_get_monotonic_time() + milliseconds * 1000;
  do {
    while (g_main_context_iteration(NULL, FALSE)) {}
    g_usleep(1000);
  } while (g_get_monotonic_time() < deadline);
}

static void test_replace_and_close_across_connections(void)
{
  clear_all();
  guint first = send_notification(client_a, 0, "最初", 0, FALSE, NULL);
  guint replaced = send_notification(client_a, first, "更新", 0, FALSE, NULL);
  g_assert_cmpuint(first, ==, replaced);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->summary, ==, "更新");
  g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->body, ==, "本文");
  guint another = send_notification(client_b, first, "別の送信元", 0, FALSE, NULL);
  g_assert_cmpuint(another, ==, first);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->summary, ==, "別の送信元");
  g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->sender, ==,
                  g_dbus_connection_get_unique_name(client_b));
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) closed = call(client_a, "CloseNotification", g_variant_new("(u)", first), &error);
  g_assert_no_error(error);
  g_assert_nonnull(closed);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 0);
}

static void test_malformed_body_and_desktop_entry(void)
{
  const char *bodies[] = { "<b", "A & B" };
  const char *desktop_entries[] = { "/tmp/example.desktop", "invalid/app.desktop" };

  for (guint i = 0; i < G_N_ELEMENTS(bodies); i++) {
    clear_all();
    guint id = send_notification_full(client_a, 0, "入力の確認", bodies[i],
                                      desktop_entries[i], 0, FALSE, NULL);
    g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->body, ==, bodies[i]);
    g_autoptr(GError) error = NULL;
    g_assert_false(bsh_notification_manager_activate(manager, id, NULL, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
    g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  }
}

static void test_desktop_entry_queues_launch(void)
{
  clear_all();
  guint id = send_notification_full(client_a, 0, "起動", "",
                                    "org.bananui.NotificationTest", 0, FALSE, NULL);
  guint previous_launches = launches;
  gboolean launch_queued = FALSE;
  g_autoptr(GError) error = NULL;
  g_assert_true(bsh_notification_manager_activate(manager, id, &launch_queued, &error));
  g_assert_no_error(error);
  g_assert_true(launch_queued);
  g_assert_cmpuint(launches, ==, previous_launches + 1);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 0);
}

typedef struct { guint invoked, closed, reason; char *action; } Signals;
static void signal_received(GDBusConnection *connection, const char *sender,
  const char *path, const char *interface, const char *signal, GVariant *parameters, gpointer data)
{
  Signals *signals = data;
  if (g_str_equal(signal, "ActionInvoked")) {
    const char *key;
    g_variant_get(parameters, "(u&s)", &signals->invoked, &key);
    g_free(signals->action); signals->action = g_strdup(key);
  } else if (g_str_equal(signal, "NotificationClosed")) {
    g_variant_get(parameters, "(uu)", &signals->closed, &signals->reason);
  }
}

static void test_actions_and_expiration(void)
{
  clear_all();
  Signals signals = { 0 };
  guint subscription = g_dbus_connection_signal_subscribe(client_a,
    "org.freedesktop.Notifications", "org.freedesktop.Notifications", NULL,
    "/org/freedesktop/Notifications", NULL, G_DBUS_SIGNAL_FLAGS_NONE, signal_received, &signals, NULL);
  const char *actions[] = { "reply", "返信", "default", "開く", NULL };
  guint id = send_notification(client_a, 0, "操作あり", 0, FALSE, actions);
  g_autoptr(GError) error = NULL;
  gboolean launch_queued = TRUE;
  g_assert_true(bsh_notification_manager_activate(manager, id, &launch_queued, &error));
  g_assert_false(launch_queued);
  g_assert_no_error(error);
  spin(30);
  g_assert_cmpuint(signals.invoked, ==, id);
  g_assert_cmpstr(signals.action, ==, "default");
  g_assert_cmpuint(signals.closed, ==, id);
  g_assert_cmpuint(signals.reason, ==, 2);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 0);
  id = send_notification(client_a, 0, "常駐", 0, TRUE, actions);
  g_assert_true(bsh_notification_manager_activate(manager, id, NULL, &error));
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  bsh_notification_manager_dismiss(manager, id);
  id = send_notification(client_a, 0, "期限あり", 10, FALSE, NULL);
  spin(40);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 0);
  g_assert_cmpuint(signals.closed, ==, id);
  g_assert_cmpuint(signals.reason, ==, 1);
  id = send_notification(client_a, 0, "期限なし", 0, FALSE, NULL);
  spin(20);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_assert_false(bsh_notification_manager_activate(manager, id, NULL, &error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_dbus_connection_signal_unsubscribe(client_a, subscription);
  g_free(signals.action);
}

static void test_bound_and_capabilities(void)
{
  clear_all();
  guint oldest = send_notification(client_a, 0, "古い通知", 0, FALSE, NULL);
  for (guint i = 0; i < 105; i++) send_notification(client_a, 0, "通知", 0, FALSE, NULL);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 100);
  for (guint i = 0; i < 100; i++)
    g_assert_cmpuint(bsh_notification_manager_get(manager, i)->id, !=, oldest);
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) reply = call(client_a, "GetCapabilities", NULL, &error);
  g_assert_no_error(error);
  g_auto(GStrv) capabilities = NULL;
  g_variant_get(reply, "(^as)", &capabilities);
  g_assert_true(g_strv_contains((const char *const *)capabilities, "actions"));
  g_assert_true(g_strv_contains((const char *const *)capabilities, "persistence"));
}

static void test_close_during_popup(void)
{
  clear_all();
  dismiss_during_popup = TRUE;
  send_notification(client_a, 0, "生成中に閉じる", 0, FALSE, NULL);
  dismiss_during_popup = FALSE;
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 0);
}

static void test_category_events(void)
{
  const char *categories[] = { "x-bananui.sms", "im.received", "email.arrived", "unknown" };
  const char *events[] = { "message-new-sms", "message-new-instant", "message-new-email", "message-missed-notification" };
  for (guint i = 0; i < G_N_ELEMENTS(categories); i++) {
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "category", g_variant_new_string(categories[i]));
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = call(client_a, "Notify",
      g_variant_new("(susss@as@a{sv}i)", "テスト", 0, "", "通知", "本文",
                    g_variant_new_strv(NULL, 0), g_variant_builder_end(&hints), 0), &error);
    g_assert_no_error(error);
    g_assert_nonnull(reply);
    g_assert_cmpstr(last_event, ==, events[i]);
    g_assert_cmpuint(bsh_notification_manager_get(manager, 0)->indicator, ==, i == 0 ? 1 : 0);
    clear_all();
  }
}

static void wait_count(guint expected)
{
  gint64 until = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
  while (bsh_notification_manager_count(manager) != expected && g_get_monotonic_time() < until)
    spin(5);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, expected);
}

static void test_routes(void)
{
  clear_all();
  const char *path = g_getenv("BANANUI_SMS_ROUTES");
  g_assert_true(g_file_set_contents(path, "restore-failed\n", -1, NULL));
  bsh_notification_manager_watch_sms(manager, FALSE);
  wait_count(1);
  const BshStoredNotification *warning = bsh_notification_manager_get(manager, 0);
  g_assert_true(warning->resident);
  guint id = warning->id;
  bsh_notification_manager_dismiss(manager, id);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_assert_true(g_file_set_contents(path, "restore-failed\n", -1, NULL));
  spin(100);
  g_assert_cmpuint(bsh_notification_manager_get(manager, 0)->id, ==, id);
  g_assert_cmpint(g_remove(path), ==, 0);
  wait_count(0);
  g_assert_true(g_file_set_contents(path, "backup-invalid\n", -1, NULL));
  wait_count(1);
  g_assert_nonnull(strstr(bsh_notification_manager_get(manager, 0)->summary, "壊れ"));
  g_assert_true(g_file_set_contents(path, "backup-missing\n", -1, NULL));
  gint64 until = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
  while (!strstr(bsh_notification_manager_get(manager, 0)->summary, "見つかりません") &&
         g_get_monotonic_time() < until) spin(5);
  g_assert_cmpuint(bsh_notification_manager_count(manager), ==, 1);
  g_assert_nonnull(strstr(bsh_notification_manager_get(manager, 0)->summary, "見つかりません"));
  g_assert_cmpint(g_remove(path), ==, 0);
  wait_count(0);
}

#define MESSAGES "de.abscue.obp.Messages"
#define PATH "/de/abscue/obp/Messages"
static guint pending, acknowledged, lists;
static const char *store_state = "";

static void sms_request(GDBusConnection *conn, const char *sender, const char *path,
                        const char *iface, const char *method, GVariant *params,
                        GDBusMethodInvocation *inv, gpointer data)
{
  if (!strcmp(method, "StoreState")) {
    g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", store_state));
  } else if (!strcmp(method, "ListUnnotified")) {
    GVariantBuilder rows;
    g_variant_builder_init(&rows, G_VARIANT_TYPE("a(sss)"));
    for (guint i = acknowledged; i < pending; i++) {
      const char *id = i == 0 ? "first" : i == 1 ? "second" : "third";
      g_variant_builder_add(&rows, "(sss)", id, "090-0000-0001", id);
    }
    /* The shell is still waiting for its snapshot when a second SMS arrives. */
    if (++lists == 1) {
      pending++;
      g_dbus_connection_emit_signal(conn, NULL, PATH, MESSAGES, "Stored",
                                    g_variant_new("(s)", "second"), NULL);
    }
    g_dbus_method_invocation_return_value(inv, g_variant_new("(a(sss))", &rows));
  } else {
    g_auto(GStrv) ids = NULL;
    g_variant_get(params, "(^as)", &ids);
    for (guint i = 0; ids[i]; i++) {
      g_assert_cmpstr(ids[i], ==, acknowledged == 0 ? "first" : acknowledged == 1 ? "second" : "third");
      acknowledged++;
    }
    g_dbus_method_invocation_return_value(inv, NULL);
  }
}

static void restart_notifications(void)
{
  g_clear_object(&manager);
  spin(30);
  manager = bsh_notification_manager_new();
  while (!g_dbus_interface_skeleton_get_connection(G_DBUS_INTERFACE_SKELETON(manager)))
    g_main_context_iteration(NULL, TRUE);
  spin(30);
  bsh_notification_manager_watch_sms(manager, TRUE);
}

static void test_sms_restart(void)
{
  static const GDBusInterfaceVTable methods = { .method_call = sms_request };
  g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(
    "<node><interface name='" MESSAGES "'>"
    "<method name='ListUnnotified'><arg type='a(sss)' direction='out'/></method>"
    "<method name='MarkNotified'><arg type='as' direction='in'/></method>"
    "<method name='StoreState'><arg type='s' direction='out'/></method>"
    "</interface></node>", NULL);
  guint registration = g_dbus_connection_register_object(client_a, PATH, info->interfaces[0],
    &methods, NULL, NULL, NULL);
  g_assert_cmpuint(registration, >, 0);
  guint owner = g_bus_own_name_on_connection(client_a, MESSAGES, 0, NULL, NULL, NULL, NULL);
  g_clear_object(&manager);
  pending = 1;
  restart_notifications();
  wait_count(2);
  spin(100);
  g_assert_cmpuint(acknowledged, ==, 2);
  g_assert_cmpstr(bsh_notification_manager_get(manager, 0)->body, ==, "second");
  g_assert_cmpstr(bsh_notification_manager_get(manager, 1)->body, ==, "first");
  restart_notifications();
  spin(100);
  wait_count(0);
  g_bus_unown_name(owner);
  spin(50);
  pending++;
  owner = g_bus_own_name_on_connection(client_a, MESSAGES, 0, NULL, NULL, NULL, NULL);
  wait_count(1);
  spin(100);
  g_assert_cmpuint(acknowledged, ==, 3);
  g_dbus_connection_emit_signal(client_a, NULL, PATH, MESSAGES, "StoreFailed",
                                g_variant_new("(s)", "no-space"), NULL);
  wait_count(2);
  g_assert_nonnull(strstr(bsh_notification_manager_get(manager, 0)->summary, "空き容量"));
  /* A restarted smsd that saves again never sends StoreRecovered. */
  g_bus_unown_name(owner);
  spin(50);
  owner = g_bus_own_name_on_connection(client_a, MESSAGES, 0, NULL, NULL, NULL, NULL);
  wait_count(1);
  /* A restarted shell asks for a failure that began before it. */
  store_state = "no-space";
  restart_notifications();
  wait_count(1);
  g_assert_nonnull(strstr(bsh_notification_manager_get(manager, 0)->summary, "空き容量"));
  g_dbus_connection_emit_signal(client_a, NULL, PATH, MESSAGES, "StoreRecovered", NULL, NULL);
  wait_count(0);
  store_state = "";
  g_bus_unown_name(owner);
  g_dbus_connection_unregister_object(client_a, registration);
}

int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_autofree char *data_dir = g_dir_make_tmp("bananui-notifications-XXXXXX", NULL);
  g_assert_nonnull(data_dir);
  g_setenv("XDG_DATA_HOME", data_dir, TRUE);
  g_autofree char *applications = g_build_filename(data_dir, "applications", NULL);
  g_assert_cmpint(g_mkdir(applications, 0700), ==, 0);
  g_autofree char *desktop = g_build_filename(applications, "org.bananui.NotificationTest.desktop", NULL);
  g_assert_true(g_file_set_contents(desktop, "[Desktop Entry]\nType=Application\nName=Test\nExec=/bin/true\n", -1, NULL));
  bus = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(bus);
  const char *address = g_test_dbus_get_bus_address(bus);
  g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, TRUE);
  g_autofree char *routes = g_build_filename(data_dir, "sms-routes", NULL);
  g_setenv("BANANUI_SMS_ROUTES", routes, TRUE);
  GDBusConnectionFlags flags = G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION;
  client_a = g_dbus_connection_new_for_address_sync(address, flags, NULL, NULL, NULL);
  client_b = g_dbus_connection_new_for_address_sync(address, flags, NULL, NULL, NULL);
  g_assert_nonnull(client_a); g_assert_nonnull(client_b);
  manager = bsh_notification_manager_new();
  while (!g_dbus_interface_skeleton_get_connection(G_DBUS_INTERFACE_SKELETON(manager)))
    g_main_context_iteration(NULL, TRUE);
  spin(30);
  g_test_add_func("/notifications/replacement-across-connections", test_replace_and_close_across_connections);
  g_test_add_func("/notifications/malformed-input", test_malformed_body_and_desktop_entry);
  g_test_add_func("/notifications/desktop-entry-launch", test_desktop_entry_queues_launch);
  g_test_add_func("/notifications/action-expiration", test_actions_and_expiration);
  g_test_add_func("/notifications/bound-capabilities", test_bound_and_capabilities);
  g_test_add_func("/notifications/close-during-popup", test_close_during_popup);
  g_test_add_func("/notifications/category-events", test_category_events);
  g_test_add_func("/notifications/routes", test_routes);
  g_test_add_func("/notifications/sms-restart", test_sms_restart);
  int result = g_test_run();
  clear_all(); g_clear_pointer(&last_event, g_free); g_object_unref(manager);
  g_dbus_connection_close_sync(client_a, NULL, NULL);
  g_dbus_connection_close_sync(client_b, NULL, NULL);
  g_object_unref(client_a); g_object_unref(client_b);
  g_test_dbus_down(bus); g_object_unref(bus);
  g_remove(desktop);
  g_rmdir(applications);
  g_rmdir(data_dir);
  return result;
}
