/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "manner.h"
#include "settings/audio.h"

/* One watch for the lifetime of the shell, including panel recreation. */
static BshCellularManager *cellular;
static GDBusProxy *feedback;
static GCancellable *pending;
static char *owner;
static const char *profile = "full";
static void (*profile_changed)(void);
static guint retry, startup, delay;
static int requested = -1;

const char *bsh_manner_profile(void)
{
  return profile;
}

static gboolean send_latest(gpointer data)
{
  retry = 0;
  if (!audio_send_manner(requested)) {
    retry = g_timeout_add(delay, send_latest, NULL);
    delay = MIN(delay * 2, 5000);
  }
  return G_SOURCE_REMOVE;
}

static void sync_media(gboolean force)
{
  gboolean suppress = bsh_cellular_manager_has_calls(cellular) || strcmp(profile, "full");
  /* Calls can mute immediately, even while the initial GetAll is pending. */
  if (startup && !suppress)
    return;
  if (!force && requested == suppress)
    return;
  requested = suppress;
  g_clear_handle_id(&retry, g_source_remove);
  delay = 100;
  send_latest(NULL);
}

static void calls_changed(BshCellularManager *manager, gpointer data)
{
  sync_media(FALSE);
}

static gboolean startup_timeout(gpointer data)
{
  startup = 0;
  sync_media(FALSE);
  return G_SOURCE_REMOVE;
}

static void read_profile(gboolean force)
{
  g_autoptr(GVariant) value = feedback && owner ?
      g_dbus_proxy_get_cached_property(feedback, "Profile") : NULL;
  const char *previous = profile;
  /* Keep the last known mode across service restarts. A shell that has
   * never seen feedbackd must still release a stale call mute. */
  if (value && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
    const char *name = g_variant_get_string(value, NULL);
    if (g_str_equal(name, "quiet")) profile = "quiet";
    else if (g_str_equal(name, "silent")) profile = "silent";
    else if (g_str_equal(name, "full")) profile = "full";
  }
  g_clear_handle_id(&startup, g_source_remove);
  sync_media(force);
  if (profile_changed && strcmp(previous, profile))
    profile_changed();
}

static void owner_changed(GDBusProxy *proxy, GParamSpec *pspec, gpointer data)
{
  g_free(owner);
  owner = g_dbus_proxy_get_name_owner(proxy);
  read_profile(owner != NULL);
}

static void properties_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated, gpointer data)
{
  /* GDBusProxy also reports cache replacement before notifying name-owner. */
  g_autofree char *current = g_dbus_proxy_get_name_owner(proxy);
  if (owner && !g_strcmp0(current, owner))
    read_profile(FALSE);
}

static void feedback_ready(GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GCancellable) token = data;
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_for_bus_finish(result, NULL);
  if (g_cancellable_is_cancelled(token))
    return;
  g_clear_object(&pending);
  feedback = g_steal_pointer(&proxy);
  if (feedback) {
    g_signal_connect(feedback, "notify::g-name-owner", G_CALLBACK(owner_changed), NULL);
    g_signal_connect(feedback, "g-properties-changed", G_CALLBACK(properties_changed), NULL);
    owner = g_dbus_proxy_get_name_owner(feedback);
  }
  read_profile(FALSE);
}

void bsh_manner_start(BshCellularManager *manager, void (*changed)(void))
{
  cellular = manager;
  profile_changed = changed;
  g_signal_connect(cellular, "calls-changed", G_CALLBACK(calls_changed), NULL);
  startup = g_timeout_add(2000, startup_timeout, NULL);
  sync_media(FALSE);
  pending = g_cancellable_new();
  g_dbus_proxy_new_for_bus(G_BUS_TYPE_SESSION,
      G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START | G_DBUS_PROXY_FLAGS_GET_INVALIDATED_PROPERTIES,
      NULL, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback", "org.sigxcpu.Feedback",
      pending, feedback_ready, g_object_ref(pending));
}

void bsh_manner_stop(void)
{
  g_signal_handlers_disconnect_by_func(cellular, calls_changed, NULL);
  cellular = NULL;
  g_clear_handle_id(&startup, g_source_remove);
  g_clear_handle_id(&retry, g_source_remove);
  g_cancellable_cancel(pending);
  g_clear_object(&pending);
  if (feedback) {
    g_signal_handlers_disconnect_by_func(feedback, owner_changed, NULL);
    g_signal_handlers_disconnect_by_func(feedback, properties_changed, NULL);
    g_clear_object(&feedback);
  }
  g_clear_pointer(&owner, g_free);
  profile = "full";
  requested = -1;
}
