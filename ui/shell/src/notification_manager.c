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

#define G_LOG_DOMAIN "bsh-notification-manager"
#define LIBFEEDBACK_USE_UNSTABLE_API
#include <libfeedback.h>

#include "notification_manager.h"
#include "notification.h"
#include "sys_dir.h"
#include "shell.h"
#include "app_launch.h"
#include <gio/gdesktopappinfo.h>
#include <pango/pango.h>
#include <string.h>

#define MAX_NOTIFICATIONS 100

typedef struct _BshNotificationManager
{
  BshNotifyDBusNotificationsSkeleton parent;

  int dbus_name_id;
  unsigned int last_id;
  GPtrArray *entries;
  LfbEvent *sms_led, *missed_led;
  GFileMonitor *routes;
  const char *route_warning;
  guint route_id, failure_id;
  GDBusProxy *messages;
  gboolean listing, rescan;
  GVariantIter *rows;
  GPtrArray *posted;
  guint retry;
} BshNotificationManager;

static guint changed_signal;
static void notify_iface_init (BshNotifyDBusNotificationsIface *iface);
G_DEFINE_TYPE_WITH_CODE (BshNotificationManager,
                         bsh_notification_manager,
                         BSH_NOTIFY_DBUS_TYPE_NOTIFICATIONS_SKELETON,
                         G_IMPLEMENT_INTERFACE (
                           BSH_NOTIFY_DBUS_TYPE_NOTIFICATIONS,
                           notify_iface_init));


static void indicator_started(GObject *source, GAsyncResult *result, gpointer data)
{
  LfbEvent *event = LFB_EVENT(source);
  g_autoptr(GError) error = NULL;
  if (!lfb_event_trigger_feedback_finish(event, result, &error))
    g_debug("Indicator unavailable: %s", error->message);
  else if (g_object_get_data(G_OBJECT(event), "stop-after-start"))
    lfb_event_end_feedback_async(event, NULL, NULL, NULL);
  g_object_unref(event);
}

static void indicator_stop(LfbEvent **event)
{
  if (!*event) return;
  if (lfb_event_get_state(*event) == LFB_EVENT_STATE_RUNNING)
    lfb_event_end_feedback_async(*event, NULL, NULL, NULL);
  else
    g_object_set_data(G_OBJECT(*event), "stop-after-start", GINT_TO_POINTER(1));
  g_clear_object(event);
}

static void update_indicators(BshNotificationManager *self)
{
  gboolean sms = FALSE, missed = FALSE;
  for (guint i = 0; i < self->entries->len; i++) {
    BshStoredNotification *entry = g_ptr_array_index(self->entries, i);
    sms |= entry->indicator == 1;
    missed |= entry->indicator == 2;
  }
  LfbEvent **events[] = { &self->sms_led, &self->missed_led };
  gboolean wanted[] = { sms, missed };
  const char *names[] = { "x-kyf31-unread-message", "x-kyf31-missed-call" };
  for (guint i = 0; i < G_N_ELEMENTS(events); i++) {
    if (!wanted[i]) indicator_stop(events[i]);
    else if (!*events[i] && lfb_is_initted()) {
      *events[i] = lfb_event_new(names[i]);
      lfb_event_set_timeout(*events[i], -1);
      lfb_event_trigger_feedback_async(*events[i], NULL, indicator_started, g_object_ref(*events[i]));
    }
  }
}


static void
free_entry (gpointer data)
{
  BshStoredNotification *entry = data;

  if (entry->timeout)
    g_source_remove (entry->timeout);
  g_free (entry->sender);
  g_free (entry->app_name);
  g_free (entry->summary);
  g_free (entry->body);
  g_free (entry->desktop_entry);
  g_strfreev (entry->actions);
  g_clear_object (&entry->popup);
  g_free (entry);
}


static BshStoredNotification *
find_entry (BshNotificationManager *self, guint id)
{
  for (guint i = 0; i < self->entries->len; i++) {
    BshStoredNotification *entry = g_ptr_array_index (self->entries, i);

    if (entry->id == id)
      return entry;
  }

  return NULL;
}


static void
emit_to_client (BshNotificationManager *self,
                BshStoredNotification *entry,
                const char            *signal,
                GVariant              *parameters)
{
  GDBusConnection *connection =
    g_dbus_interface_skeleton_get_connection (G_DBUS_INTERFACE_SKELETON (self));

  if (connection && entry->sender)
    g_dbus_connection_emit_signal (connection, entry->sender,
                                  "/org/freedesktop/Notifications",
                                  "org.freedesktop.Notifications",
                                  signal, parameters, NULL);
}


static void
close_entry (BshNotificationManager *self, guint id, guint reason)
{
  for (guint i = 0; i < self->entries->len; i++) {
    BshStoredNotification *entry = g_ptr_array_index (self->entries, i);

    if (entry->id != id)
      continue;
    emit_to_client (self, entry, "NotificationClosed", g_variant_new ("(uu)", id, reason));
    g_ptr_array_remove_index (self->entries, i);
    update_indicators(self);
    g_signal_emit (self, changed_signal, 0);
    return;
  }
}


/* Only a change in the underlying fault clears these warnings. */
static gboolean
persistent_warning (BshNotificationManager *self, guint id)
{
  return id && (id == self->route_id || id == self->failure_id);
}

static void
make_room (BshNotificationManager *self)
{
  if (self->entries->len < MAX_NOTIFICATIONS)
    return;
  for (guint i = self->entries->len; i; i--) {
    BshStoredNotification *entry = g_ptr_array_index (self->entries, i - 1);
    if (!persistent_warning (self, entry->id)) {
      close_entry (self, entry->id, 4);
      return;
    }
  }
}

static guint
add_notice(BshNotificationManager *self, const char *app, const char *message,
            const char *body, gboolean popup)
{
  make_room (self);
  BshStoredNotification *entry = g_new0(BshStoredNotification, 1);
  do { self->last_id++; } while (!self->last_id || find_entry(self, self->last_id));
  entry->id = self->last_id;
  entry->manager = self;
  entry->app_name = g_strdup(app);
  entry->resident = !strcmp(app, "SMS");
  entry->summary = g_strdup(message);
  entry->body = g_strdup(body);
  if (popup) {
    entry->popup = G_OBJECT(bsh_notification_new(NULL, FALSE));
    bsh_notification_set(BSH_NOTIFICATION(entry->popup), message, body, "");
  }
  entry->desktop_entry = g_strdup("");
  entry->actions = g_new0(char *, 1);
  g_ptr_array_insert(self->entries, 0, entry);
  guint id = entry->id;
  g_signal_emit(self, changed_signal, 0);
  return id;
}

static guint
add_warning(BshNotificationManager *self, const char *app, const char *message)
{
  return add_notice(self, app, message, "", FALSE);
}

void
bsh_notification_manager_add_battery_warning(BshNotificationManager *self, const char *message)
{
  add_warning(self, "電池", message);
}

void
bsh_notification_manager_add_record(BshNotificationManager *self, const char *title,
                                    const char *text, gboolean popup)
{
  add_notice(self, "録画", title, text, popup);
}

static void
routes_changed (BshNotificationManager *self)
{
  g_autofree char *path = bsh_sys_path ("BANANUI_SMS_ROUTES", "sms-routes");
  g_autofree char *state = NULL;
  const char *warning = NULL;

  if (g_file_get_contents (path, &state, NULL, NULL)) {
    g_strchomp (state);
    if (!strcmp (state, "restore-failed"))
      warning = "SMSの受信経路を戻せません。再起動時に再試行します。";
    else if (!strcmp (state, "backup-missing"))
      warning = "SMSの受信経路のバックアップが見つかりません。";
    else if (!strcmp (state, "backup-invalid"))
      warning = "SMSの受信経路のバックアップが壊れています。";
  }
  if (self->route_warning == warning)
    return;
  self->route_warning = warning;
  if (self->route_id)
    close_entry (self, self->route_id, 3);
  self->route_id = warning ? add_warning (self, "SMS", warning) : 0;
}

#define MESSAGES "de.abscue.obp.Messages"
#define MESSAGES_PATH "/de/abscue/obp/Messages"

static void list_messages (BshNotificationManager *self);
static void post_next (BshNotificationManager *self);

static gboolean
retry_messages (gpointer data)
{
  BshNotificationManager *self = data;
  self->retry = 0;
  list_messages (self);
  return G_SOURCE_REMOVE;
}

static void
batch_done (BshNotificationManager *self, gboolean success)
{
  g_clear_pointer (&self->rows, g_variant_iter_free);
  self->listing = FALSE;
  if (!success)
    self->retry = g_timeout_add_seconds (5, retry_messages, self);
  else if (self->rescan)
    list_messages (self);
}

static void
marked (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshNotificationManager) self = data;
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (self->messages, result, NULL);

  if (reply)
    g_ptr_array_set_size (self->posted, 0);
  batch_done (self, reply != NULL);
}

static void
posted (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshNotificationManager) self = data;
  g_autoptr(GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, NULL);

  if (!reply) {
    g_ptr_array_remove_index (self->posted, self->posted->len - 1);
    batch_done (self, FALSE);
    return;
  }
  post_next (self);
}

/* Keep successful IDs until MarkNotified succeeds. A full disk must not cause
 * repeated popups, even when Stored arrives during a previous batch. */
static void
post_next (BshNotificationManager *self)
{
  const char *id, *number, *text;

  while (g_variant_iter_next (self->rows, "(&s&s&s)", &id, &number, &text)) {
    if (g_ptr_array_find_with_equal_func (self->posted, id, g_str_equal, NULL))
      continue;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
    if (!bus) {
      batch_done (self, FALSE);
      return;
    }
    g_autofree char *summary = g_strdup_printf ("SMS %s", *number ? number : "不明");
    GVariantBuilder hints;
    g_variant_builder_init (&hints, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add (&hints, "{sv}", "category", g_variant_new_string ("x-bananui.sms"));
    g_variant_builder_add (&hints, "{sv}", "resident", g_variant_new_boolean (TRUE));
    g_variant_builder_add (&hints, "{sv}", "desktop-entry", g_variant_new_string ("org.bananui.Messages"));
    g_ptr_array_add (self->posted, g_strdup (id));
    g_dbus_connection_call (bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                            "org.freedesktop.Notifications", "Notify",
                            g_variant_new ("(susssasa{sv}i)", "SMS", 0, "", summary, text, NULL, &hints, 0),
                            G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                            posted, g_object_ref (self));
    return;
  }
  if (!self->posted->len) {
    batch_done (self, TRUE);
    return;
  }
  GVariant *ids = g_variant_new_strv ((const char *const *) self->posted->pdata, self->posted->len);
  g_dbus_proxy_call (self->messages, "MarkNotified", g_variant_new ("(@as)", ids),
                     G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, marked, g_object_ref (self));
}

static void
listed (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshNotificationManager) self = data;
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (self->messages, result, NULL);

  if (!reply || !g_variant_is_of_type (reply, G_VARIANT_TYPE ("(a(sss))"))) {
    batch_done (self, FALSE);
    return;
  }
  g_variant_get (reply, "(a(sss))", &self->rows);
  post_next (self);
}

static void
list_messages (BshNotificationManager *self)
{
  g_autofree char *owner = g_dbus_proxy_get_name_owner (self->messages);
  if (!owner)
    return;
  if (self->listing) {
    self->rescan = TRUE;
    return;
  }
  g_clear_handle_id (&self->retry, g_source_remove);
  self->listing = TRUE;
  self->rescan = FALSE;
  g_dbus_proxy_call (self->messages, "ListUnnotified", NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
                     -1, NULL, listed, g_object_ref (self));
}

/* reason: "" when smsd can save again. */
static void
store_failure (BshNotificationManager *self, const char *reason)
{
  if (*reason && !self->failure_id) {
    self->failure_id = add_warning (self, "SMS", !strcmp (reason, "no-space") ?
      "SMSを保存できません。空き容量を確認してください。" : "SMSを保存できません。再試行します。");
  } else if (!*reason && self->failure_id) {
    close_entry (self, self->failure_id, 3);
    self->failure_id = 0;
  }
}

static void
store_state_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(BshNotificationManager) self = data;
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, NULL);
  const char *reason;

  if (reply && g_variant_is_of_type (reply, G_VARIANT_TYPE ("(s)"))) {
    g_variant_get (reply, "(&s)", &reason);
    store_failure (self, reason);
  }
}

/* A restarted smsd starts without a failure and would never send
 * StoreRecovered for the old one; a restarted shell missed StoreFailed. */
static void
messages_owner_changed (BshNotificationManager *self)
{
  g_autofree char *owner = g_dbus_proxy_get_name_owner (self->messages);

  if (!owner)
    return;
  g_dbus_proxy_call (self->messages, "StoreState", NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
                     -1, NULL, store_state_done, g_object_ref (self));
  list_messages (self);
}

static void
message_signal (GDBusProxy *proxy, const char *sender, const char *signal,
                GVariant *args, BshNotificationManager *self)
{
  if (!strcmp (signal, "Stored"))
    list_messages (self);
  else if (!strcmp (signal, "StoreFailed") && g_variant_is_of_type (args, G_VARIANT_TYPE ("(s)"))) {
    const char *reason;
    g_variant_get (args, "(&s)", &reason);
    store_failure (self, *reason ? reason : "error");
  } else if (!strcmp (signal, "StoreRecovered"))
    store_failure (self, "");
}

void
bsh_notification_manager_watch_sms (BshNotificationManager *self, gboolean mm)
{
  g_autofree char *path = bsh_sys_path ("BANANUI_SMS_ROUTES", "sms-routes");
  g_autoptr(GFile) file = g_file_new_for_path (path);
  self->routes = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
  if (self->routes)
    g_signal_connect_swapped (self->routes, "changed", G_CALLBACK (routes_changed), self);
  routes_changed (self);
  if (!mm)
    return;

  self->messages = g_dbus_proxy_new_for_bus_sync (G_BUS_TYPE_SYSTEM,
    G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START | G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES,
    NULL, MESSAGES, MESSAGES_PATH, MESSAGES, NULL, NULL);
  if (!self->messages)
    return;
  self->posted = g_ptr_array_new_with_free_func (g_free);
  g_signal_connect (self->messages, "g-signal", G_CALLBACK (message_signal), self);
  g_signal_connect_swapped (self->messages, "notify::g-name-owner", G_CALLBACK (messages_owner_changed), self);
  messages_owner_changed (self);
}

void
bsh_notification_manager_add_missed_call(BshNotificationManager *self, const char *number)
{
  make_room (self);
  BshStoredNotification *entry = g_new0(BshStoredNotification, 1);
  do { self->last_id++; } while (!self->last_id || find_entry(self, self->last_id));
  entry->id = self->last_id;
  entry->manager = self;
  entry->app_name = g_strdup("電話");
  entry->summary = g_strdup("不在着信");
  entry->body = g_strdup(number && *number ? number : "不明");
  /* Opening it shows the call history (the contacts app, started on that page). */
  entry->desktop_entry = g_strdup("org.bananui.CallHistory");
  entry->actions = g_new0(char *, 1);
  entry->indicator = 2;
  entry->popup = G_OBJECT(bsh_notification_new(NULL, FALSE));
  bsh_notification_set(BSH_NOTIFICATION(entry->popup), entry->summary, entry->body, "");
  g_ptr_array_insert(self->entries, 0, entry);
  update_indicators(self);
  g_signal_emit(self, changed_signal, 0);
}


static gboolean
expire_entry (gpointer data)
{
  BshStoredNotification *entry = data;

  entry->timeout = 0;
  close_entry (entry->manager, entry->id, 1);
  return G_SOURCE_REMOVE;
}


static gboolean
handle_close_notification (BshNotifyDBusNotifications *skeleton,
                           GDBusMethodInvocation      *invocation,
                           unsigned int                id)
{
  BshNotificationManager *self = BSH_NOTIFICATION_MANAGER(skeleton);

  if (!persistent_warning (self, id))
    close_entry (self, id, 3);

  bsh_notify_dbus_notifications_complete_close_notification (skeleton, invocation);

  return TRUE;
}


static gboolean
handle_get_capabilities (BshNotifyDBusNotifications *skeleton,
                         GDBusMethodInvocation      *invocation)
{
  const char *capabilities[] = { "body", "actions", "persistence", "icon-static", NULL };

  bsh_notify_dbus_notifications_complete_get_capabilities (skeleton, invocation, capabilities);
  return TRUE;
}


static gboolean
handle_get_server_information (BshNotifyDBusNotifications *skeleton,
                               GDBusMethodInvocation      *invocation)
{
  bsh_notify_dbus_notifications_complete_get_server_information (
    skeleton, invocation, "Bananui Shell Notification Manager", "Bananui",
    BSH_VERSION, "1.2");
  return TRUE;
}


static const char *
find_event (const char *category)
{
  if (g_strcmp0 (category, "email.arrived") == 0)
    return "message-new-email";
  else if (g_strcmp0 (category, "x-bananui.sms") == 0)
    return "message-new-sms";
  else if (g_strcmp0 (category, "im.received") == 0)
    return "message-new-instant";
  else if (g_strcmp0 (category, "x-bananui.alarm") == 0)
    return "alarm-clock-elapsed";

  return NULL;
}


static char *
bounded_text (const char *text)
{
  if (!text)
    return g_strdup ("");
  return g_utf8_substring (text, 0, MIN (4096, g_utf8_strlen (text, -1)));
}


static gboolean
handle_notify (BshNotifyDBusNotifications *skeleton,
               GDBusMethodInvocation      *invocation,
               const char                 *app_name,
               unsigned int                replaces_id,
               const char                 *app_icon,
               const char                 *summary,
               const char                 *body,
               const char *const          *actions,
               GVariant                   *hints,
               int                         expire_timeout)
{
  BshNotificationManager *self = BSH_NOTIFICATION_MANAGER(skeleton);
  BshShell               *shell = bsh_shell_get_default ();
  BshStoredNotification  *entry = persistent_warning (self, replaces_id) ? NULL : find_entry (self, replaces_id);
  const char             *category = NULL, *desktop_entry = NULL, *event;
  g_autofree char        *plain = NULL, *popup_summary = NULL, *popup_body = NULL;
  g_autoptr(GObject)      popup = NULL;
  gboolean                transient = FALSE, resident = FALSE;
  gboolean                unread = FALSE, missed = FALSE, hint = FALSE;
  guchar                  urgency = 0;
  guint                   action_count;
  unsigned int            id;
  guint64                 revision;

  if (!entry) {
    make_room (self);

    entry = g_new0 (BshStoredNotification, 1);
    do {
      self->last_id++;
    } while (!self->last_id || find_entry (self, self->last_id));
    entry->id = self->last_id;
    entry->manager = self;
    g_ptr_array_insert (self->entries, 0, entry);
  }

  if (entry->timeout) {
    g_source_remove (entry->timeout);
    entry->timeout = 0;
  }

  /* A notification ID can be updated from another connection (notify-send -r).
   * Send action and close signals to the sender of the current notification. */
  g_free (entry->sender);
  entry->sender = g_strdup (g_dbus_method_invocation_get_sender (invocation));
  g_free (entry->app_name);
  entry->app_name = bounded_text (app_name);
  g_free (entry->summary);
  entry->summary = bounded_text (summary);
  g_free (entry->body);
  if (!pango_parse_markup (body, -1, 0, NULL, &plain, NULL, NULL))
    plain = g_strdup (body);
  entry->body = bounded_text (plain);
  g_free (entry->desktop_entry);
  g_variant_lookup (hints, "desktop-entry", "&s", &desktop_entry);
  entry->desktop_entry = bounded_text (desktop_entry);

  /* Reject dangling key/label pairs and bound retained metadata. */
  g_strfreev (entry->actions);
  action_count = actions ? g_strv_length ((char **) actions) : 0;
  action_count = MIN (action_count - action_count % 2, 32);
  entry->actions = g_new0 (char *, action_count + 1);
  for (guint i = 0; i < action_count; i++)
    entry->actions[i] = bounded_text (actions[i]);

  g_variant_lookup (hints, "urgency", "y", &urgency);
  g_variant_lookup (hints, "resident", "b", &resident);
  g_variant_lookup (hints, "transient", "b", &transient);
  g_variant_lookup (hints, "category", "&s", &category);
  event = find_event (category);
  g_variant_lookup(hints, "x-kyf31-unread-message", "b", &unread);
  if (g_variant_lookup(hints, "x-bananui-unread-message", "b", &hint)) unread |= hint;
  hint = FALSE;
  g_variant_lookup(hints, "x-kyf31-missed-call", "b", &missed);
  if (g_variant_lookup(hints, "x-bananui-missed-call", "b", &hint)) missed |= hint;
  entry->indicator = (unread || g_strcmp0(category, "x-bananui.sms") == 0) ? 1 : missed ? 2 : 0;
  update_indicators(self);
  entry->resident = resident;
  entry->revision++;
  /* Replacements need a new popup: a faded popup cannot be reused. */
  g_clear_object (&entry->popup);
  if (expire_timeout > 0 || (transient && expire_timeout < 0))
    entry->timeout = g_timeout_add (expire_timeout > 0 ? expire_timeout : 4000, expire_entry, entry);

  id = entry->id;
  revision = entry->revision;
  popup_summary = g_strdup (entry->summary);
  popup_body = g_strdup (entry->body);
  bsh_notify_dbus_notifications_complete_notify (skeleton, invocation, id);
  g_signal_emit (self, changed_signal, 0);

  /* Creating a layer window can dispatch dismissal or replacement. */
  entry = find_entry (self, id);
  if (!entry || entry->revision != revision)
    return TRUE;
  popup = G_OBJECT (bsh_notification_new (event ?: "message-missed-notification",
                                        urgency == 2));
  entry = find_entry (self, id);
  if (!entry || entry->revision != revision)
    return TRUE;
  entry->popup = g_steal_pointer (&popup);
  bsh_notification_set (BSH_NOTIFICATION (entry->popup), popup_summary, popup_body, app_icon);
  bsh_shell_wake (shell);

  return TRUE;
}


static void
notify_iface_init (BshNotifyDBusNotificationsIface *iface)
{
  iface->handle_close_notification = handle_close_notification;
  iface->handle_get_capabilities = handle_get_capabilities;
  iface->handle_get_server_information = handle_get_server_information;
  iface->handle_notify = handle_notify;
}


guint
bsh_notification_manager_count (BshNotificationManager *self)
{
  return self ? self->entries->len : 0;
}


const BshStoredNotification *
bsh_notification_manager_get (BshNotificationManager *self, guint index)
{
  return self && index < self->entries->len ? g_ptr_array_index (self->entries, index) : NULL;
}


void
bsh_notification_manager_dismiss (BshNotificationManager *self, guint id)
{
  if (!persistent_warning (self, id))
    close_entry (self, id, 2);
}


gboolean
bsh_notification_manager_activate (BshNotificationManager *self,
                                   guint                   id,
                                   gboolean               *launch_queued,
                                   GError                **error)
{
  BshStoredNotification *entry = find_entry (self, id);
  const char *action = NULL;

  if (launch_queued)
    *launch_queued = FALSE;

  if (!entry) {
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "この通知は終了しました");
    return FALSE;
  }

  for (guint i = 0; entry->actions[i] && entry->actions[i + 1]; i += 2) {
    if (!action || g_str_equal (entry->actions[i], "default"))
      action = entry->actions[i];
    if (g_str_equal (action, "default"))
      break;
  }

  if (action) {
    emit_to_client (self, entry, "ActionInvoked", g_variant_new ("(us)", id, action));
  } else if (entry->desktop_entry[0] && !strchr (entry->desktop_entry, '/')) {
    g_autofree char *desktop_id = g_str_has_suffix (entry->desktop_entry, ".desktop") ?
      g_strdup (entry->desktop_entry) : g_strconcat (entry->desktop_entry, ".desktop", NULL);
    g_autoptr(GDesktopAppInfo) info = g_desktop_app_info_new (desktop_id);

    if (!info) {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "対応するアプリが見つかりません");
      return FALSE;
    }
    /* The shell's launcher: it keeps the standby up until the window maps and
     * reports a failed start, as the soft keys and the menu do. */
    bsh_app_launch (info);
    if (launch_queued)
      *launch_queued = TRUE;
  } else {
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "この通知には開く操作がありません");
    return FALSE;
  }

  if (!entry->resident)
    close_entry (self, id, 2);
  return TRUE;
}


static void
on_bus_acquired (GDBusConnection *connection,
                 const char      *name,
                 gpointer         user_data)
{
  BshNotificationManager *self = user_data;

  g_dbus_interface_skeleton_export (G_DBUS_INTERFACE_SKELETON (self),
                                    connection,
                                    "/org/freedesktop/Notifications",
                                    NULL);
}


static void
on_name_acquired (GDBusConnection *connection,
                  const char      *name,
                  gpointer         user_data)
{
  g_debug ("Acquired name %s", name);
}


static void
on_name_lost (GDBusConnection *connection,
              const char      *name,
              gpointer         user_data)
{
  g_debug ("Lost or failed to acquire name %s", name);
}


static void
bsh_notification_manager_constructed (GObject *object)
{
  BshNotificationManager *self = BSH_NOTIFICATION_MANAGER (object);

  G_OBJECT_CLASS (bsh_notification_manager_parent_class)->constructed (object);

  self->dbus_name_id = g_bus_own_name (G_BUS_TYPE_SESSION,
                                       "org.freedesktop.Notifications",
                                       G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT |
                                       G_BUS_NAME_OWNER_FLAGS_REPLACE,
                                       on_bus_acquired,
                                       on_name_acquired,
                                       on_name_lost,
                                       self,
                                       NULL);
}


static void
bsh_notification_manager_dispose (GObject *object)
{
  BshNotificationManager *self = BSH_NOTIFICATION_MANAGER (object);

  if (self->dbus_name_id) {
    g_bus_unown_name (self->dbus_name_id);
    self->dbus_name_id = 0;
  }
  if (g_dbus_interface_skeleton_get_connection (G_DBUS_INTERFACE_SKELETON (self)))
    g_dbus_interface_skeleton_unexport (G_DBUS_INTERFACE_SKELETON (self));
  g_clear_object (&self->routes);
  g_clear_object (&self->messages);
  g_clear_handle_id (&self->retry, g_source_remove);
  g_clear_pointer (&self->posted, g_ptr_array_unref);
  indicator_stop(&self->sms_led);
  indicator_stop(&self->missed_led);
  g_clear_pointer (&self->entries, g_ptr_array_unref);

  G_OBJECT_CLASS (bsh_notification_manager_parent_class)->dispose (object);
}


static void
bsh_notification_manager_class_init (BshNotificationManagerClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->constructed = bsh_notification_manager_constructed;
  object_class->dispose = bsh_notification_manager_dispose;
  changed_signal = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                                 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}


static void
bsh_notification_manager_init (BshNotificationManager *self)
{
  self->entries = g_ptr_array_new_with_free_func (free_entry);
}


BshNotificationManager *
bsh_notification_manager_new (void)
{
  return g_object_new (BSH_TYPE_NOTIFICATION_MANAGER, NULL);
}
