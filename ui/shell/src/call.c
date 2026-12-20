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

#define G_LOG_DOMAIN "bsh-call"

#define LIBFEEDBACK_USE_UNSTABLE_API

#include "cellular_manager.h"
#include "call.h"
#include "input_dialog.h"

#include <bananui/bananui.h>
#include <libfeedback.h>
#include "call_counter.h"
#include "shell.h"
#include "slot_dialog.h"
#include "layerwindow.h"
#include "notification_manager.h"
#include "missed_call.h"

enum {
  BSH_CALL_PROP_0,
  BSH_CALL_PROP_CALL,
  BSH_CALL_PROP_LAST_PROP,
};
static GParamSpec *props[BSH_CALL_PROP_LAST_PROP];

struct _BshCall {
  GObject parent;

  WroomdDBusWroomdCall *call;
  bWindow              *wnd;
  bCard                *card;
  bContent             *type, *number, *state;
  gboolean              ringing_feedback;
  bSoftkeyPanel        *sk;
  GDBusProxy           *audio;
  guint                 audio_watch, timer;
  gint64                active_since, elapsed;
  gboolean              was_active, ever_active, saw_incoming, missed_posted;

};

G_DEFINE_TYPE (BshCall, bsh_call, G_TYPE_OBJECT)

/* feedbackd shares theme feedback objects for identical event names. */
static LfbEvent *ring_event;
static guint ringing_calls;


static void
bsh_call_get_property (GObject *object,
                       guint property_id,
                       GValue *value,
                       GParamSpec *pspec)
{
  BshCall *self = BSH_CALL (object);

  switch (property_id) {
  case BSH_CALL_PROP_CALL:
    g_value_set_object (value, self->call);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static gboolean
incoming_ringing (BshCall *self)
{
  return g_strcmp0 (wroomd_dbus_wroomd_call_get_state (self->call), "ringing") == 0 &&
         g_strcmp0 (wroomd_dbus_wroomd_call_get_direction (self->call), "incoming") == 0;
}

static gboolean
audio_controls (BshCall *self)
{
  const char *state = wroomd_dbus_wroomd_call_get_state (self->call);
  return g_strcmp0 (state, "active") == 0 ||
    (g_strcmp0 (wroomd_dbus_wroomd_call_get_direction (self->call), "outgoing") == 0 &&
     (g_strcmp0 (state, "initializing") == 0 || g_strcmp0 (state, "ringing") == 0));
}

static void
update_display (BshCall *self)
{
  const char *state, *direction, *label = "不明";
  g_autofree char *text = NULL;
  g_autoptr(GVariant) output = NULL, muted = NULL, volume = NULL;
  gboolean ready;
  gint64 seconds;

  if (!self->call) return;
  state = wroomd_dbus_wroomd_call_get_state (self->call);
  direction = wroomd_dbus_wroomd_call_get_direction (self->call);
  if (g_strcmp0 (state, "initializing") == 0)
    label = g_strcmp0 (direction, "outgoing") == 0 ? "発信中" : "着信中";
  else if (g_strcmp0 (state, "ringing") == 0)
    label = g_strcmp0 (direction, "incoming") == 0 ? "着信中" : "呼出中";
  else if (g_strcmp0 (state, "waiting") == 0) label = "着信中";
  else if (g_strcmp0 (state, "active") == 0) label = "通話中";
  else if (g_strcmp0 (state, "hold") == 0) label = "保留中";
  else if (g_strcmp0 (state, "ending") == 0) label = "終了";
  if (self->audio) {
    output = g_dbus_proxy_get_cached_property (self->audio, "Output");
    muted = g_dbus_proxy_get_cached_property (self->audio, "Muted");
    volume = g_dbus_proxy_get_cached_property (self->audio, "Volume");
  }
  ready = output && muted && volume &&
    g_variant_is_of_type (output, G_VARIANT_TYPE_STRING) &&
    g_variant_is_of_type (muted, G_VARIANT_TYPE_BOOLEAN) &&
    g_variant_is_of_type (volume, G_VARIANT_TYPE_UINT32);
  seconds = (self->elapsed + (self->was_active ? g_get_monotonic_time () - self->active_since : 0)) / G_USEC_PER_SEC;
  if (self->was_active)
    text = g_strdup_printf ("%s  %02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT, label, seconds / 60, seconds % 60);
  else
    text = g_strdup (label);
  if (ready && audio_controls (self)) {
    char *old = g_steal_pointer (&text);
    text = g_strdup_printf ("%s\n音量 %u/10%s%s", old,
                            g_variant_get_uint32 (volume),
                            g_variant_get_boolean (muted) ? "  消音中" : "",
                            g_str_equal (g_variant_get_string (output, NULL), "speaker") ? "\nスピーカー" : "\n受話口");
    g_free (old);
  }
  if (self->state) {
    bSetText (self->state, text);
    bInvalidateWithChildren (self->card->box);
  }
  if (self->sk) {
    if (incoming_ringing (self)) bSetSoftkeyText (self->sk, "応答", "", "拒否");
    else if (ready && audio_controls (self))
      bSetSoftkeyText (self->sk, g_variant_get_boolean (muted) ? "消音解除" : "消音", "",
                       g_str_equal (g_variant_get_string (output, NULL), "speaker") ? "受話口" : "スピーカー");
    else bSetSoftkeyText (self->sk, "", "", "");
  }
  if (self->wnd) bRequestFrame (self->wnd);
}

static gboolean
timer_cb (gpointer data)
{
  update_display (data);
  return G_SOURCE_CONTINUE;
}

static void
audio_changed (GDBusProxy *proxy, GVariant *changed, GStrv invalidated, BshCall *self)
{
  update_display (self);
}

static void
audio_appeared (GDBusConnection *connection, const char *name, const char *owner, gpointer data)
{
  BshCall *self = data;
  g_autoptr(GError) error = NULL;
  g_clear_object (&self->audio);
  self->audio = g_dbus_proxy_new_sync (connection, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
                                      NULL, owner, "/de/abscue/obp/CallAudio",
                                      "de.abscue.obp.CallAudio", NULL, &error);
  if (!self->audio) g_warning ("Cannot connect to CallAudio: %s", error->message);
  else g_signal_connect (self->audio, "g-properties-changed", G_CALLBACK (audio_changed), self);
  update_display (self);
}

static void
audio_vanished (GDBusConnection *connection, const char *name, gpointer data)
{
  BshCall *self = data;
  g_clear_object (&self->audio);
  update_display (self);
}

static void
audio_call_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) reply = g_dbus_proxy_call_finish (G_DBUS_PROXY (source), result, &error);
  if (!reply) g_warning ("CallAudio request failed: %s", error->message);
}

static void
audio_call (BshCall *self, const char *method, GVariant *args)
{
  g_dbus_proxy_call (self->audio, method, args, G_DBUS_CALL_FLAGS_NONE, -1,
                     NULL, audio_call_done, NULL);
}

static void
ring_started(GObject *source, GAsyncResult *result, gpointer data)
{
  LfbEvent *event = LFB_EVENT(source);
  g_autoptr(GError) error = NULL;
  if (!lfb_event_trigger_feedback_finish(event, result, &error))
    g_debug("Call feedback unavailable: %s", error->message);
  else if (g_object_get_data(G_OBJECT(event), "stop-after-start"))
    lfb_event_end_feedback_async(event, NULL, NULL, NULL);
  g_object_unref(event);
}

static void
stop_ring(BshCall *self)
{
  if (!self->ringing_feedback) return;
  self->ringing_feedback = FALSE;
  if (--ringing_calls || !ring_event) return;
  if (lfb_event_get_state(ring_event) == LFB_EVENT_STATE_RUNNING)
    lfb_event_end_feedback_async(ring_event, NULL, NULL, NULL);
  else
    g_object_set_data(G_OBJECT(ring_event), "stop-after-start", GINT_TO_POINTER(1));
  g_clear_object(&ring_event);
}

static void
post_missed_call(BshCall *self)
{
  if (bsh_call_is_missed(self->saw_incoming, self->ever_active, self->missed_posted)) {
    BshShell *shell = bsh_shell_get_default();
    self->missed_posted = TRUE;
    if (shell && shell->notification_manager)
      bsh_notification_manager_add_missed_call(shell->notification_manager,
        wroomd_dbus_wroomd_call_get_number(self->call));
  }
}

static void
properties_changed_cb (WroomdDBusWroomdCall *call,
                       GVariant             *changed,
                       GStrv                 invalidated,
                       BshCall              *self)
{
  const char *state = wroomd_dbus_wroomd_call_get_state (self->call);
  const char *direction = wroomd_dbus_wroomd_call_get_direction (self->call);

  if (self->number)
    bSetText (self->number, wroomd_dbus_wroomd_call_get_number (self->call));
  gboolean active = g_strcmp0 (state, "active") == 0;
  if (g_strcmp0(direction, "incoming") == 0 &&
      (g_strcmp0(state, "ringing") == 0 || g_strcmp0(state, "waiting") == 0))
    self->saw_incoming = TRUE;
  if (active) self->ever_active = TRUE;
  if (active != self->was_active) {
    if (active) self->active_since = g_get_monotonic_time ();
    else self->elapsed += g_get_monotonic_time () - self->active_since;
    self->was_active = active;
  }
  update_display (self);

  if (incoming_ringing(self) && !self->ringing_feedback) {
    self->ringing_feedback = TRUE;
    if (ringing_calls++ == 0) {
      ring_event = lfb_event_new("phone-incoming-call");
      lfb_event_set_timeout(ring_event, 0);
      lfb_event_trigger_feedback_async(ring_event, NULL, ring_started, g_object_ref(ring_event));
    }
  } else if (!incoming_ringing(self)) {
    stop_ring(self);
  }

  bRequestFrame (self->wnd);
  if (g_strcmp0(state, "ending") == 0) post_missed_call(self);
}


static void
mm_call_notify (WroomdDBusWroomdCall *call, GParamSpec *pspec, BshCall *self)
{
  properties_changed_cb (call, NULL, NULL, self);
}


static void
bsh_call_set_property (GObject *object,
                       guint property_id,
                       const GValue *value,
                       GParamSpec *pspec)
{
  BshCall *self = BSH_CALL (object);

  switch (property_id) {
  case BSH_CALL_PROP_CALL:
    g_set_object (&self->call, g_value_get_object (value));
    if (G_IS_DBUS_PROXY (self->call))
      g_signal_connect_object (self->call,
                               "g-properties-changed",
                               G_CALLBACK(properties_changed_cb),
                               self,
                               G_CONNECT_DEFAULT);
    else
      g_signal_connect_object (self->call, "notify",
                               G_CALLBACK (mm_call_notify), self, 0);
    properties_changed_cb (self->call, NULL, NULL, self);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
bsh_call_dispose (GObject *object)
{
  BshCall *self = BSH_CALL (object);

  if (self->audio_watch) g_bus_unwatch_name (self->audio_watch);
  self->audio_watch = 0;
  if (self->timer) g_source_remove (self->timer);
  self->timer = 0;
  g_clear_object (&self->audio);
  stop_ring(self);
  if (self->call) post_missed_call(self);
  g_clear_pointer (&self->sk, bDestroySoftkeyPanel);
  g_clear_object (&self->call);
  callcounter_decrease ();
  g_clear_pointer (&self->wnd, bDestroyWindow);
  g_clear_pointer (&self->card, bDestroyCard);

  G_OBJECT_CLASS (bsh_call_parent_class)->dispose (object);
}


static void
bsh_call_class_init (BshCallClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->dispose = bsh_call_dispose;

  object_class->get_property = bsh_call_get_property;
  object_class->set_property = bsh_call_set_property;

  props[BSH_CALL_PROP_CALL] =
    g_param_spec_object ("call",
                         "Call",
                         "The D-Bus call object",
			 WROOMD_DBUS_TYPE_WROOMD_CALL,
                         G_PARAM_CONSTRUCT_ONLY | G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, BSH_CALL_PROP_LAST_PROP, props);
}


static void
call_accept_cb (WroomdDBusWroomdCall *call,
                GAsyncResult         *res,
                BshCall              *self)
{
  g_autoptr(GError) error = NULL;
  if (!bsh_cellular_manager_action_finish (G_OBJECT (call), res, &error)) {
    g_warning ("Error accepting call: %s", error->message);
  } else {
    g_debug ("Successfully accepted call");
  }
}


static void
call_hangup_cb (WroomdDBusWroomdCall *call,
                GAsyncResult         *res,
                BshCall              *self)
{
  g_autoptr(GError) error = NULL;
  if (!bsh_cellular_manager_action_finish (G_OBJECT (call), res, &error)) {
    g_warning ("Error ending call: %s", error->message);
  } else {
    g_debug ("Successfully ended call");
  }
}


static int
call_handle_key (void *param, void *data)
{
  BshCall *self = data;
  bKeyEvent *ev = param;

  if (incoming_ringing (self)) {
    if (ev->sym == BANANUI_KEY_Call || ev->sym == BANANUI_KEY_SoftLeft)
      bsh_call_accept (self);
    else if (ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_SoftRight ||
             ev->sym == BANANUI_KEY_EndCall)
      bsh_call_hangup (self);
  } else if (ev->sym == BANANUI_KEY_EndCall) {
    bsh_call_hangup (self);
  } else if (self->audio && audio_controls (self)) {
    g_autoptr(GVariant) value = NULL;
    if (ev->sym == BANANUI_KEY_SoftLeft) {
      value = g_dbus_proxy_get_cached_property (self->audio, "Muted");
      if (value && g_variant_is_of_type (value, G_VARIANT_TYPE_BOOLEAN))
        audio_call (self, "SetMuted", g_variant_new ("(b)", !g_variant_get_boolean (value)));
    } else if (ev->sym == BANANUI_KEY_SoftRight) {
      value = g_dbus_proxy_get_cached_property (self->audio, "Output");
      if (value && g_variant_is_of_type (value, G_VARIANT_TYPE_STRING))
        audio_call (self, "SetOutput", g_variant_new ("(s)",
          g_str_equal (g_variant_get_string (value, NULL), "speaker") ? "earpiece" : "speaker"));
    } else if (ev->sym == XKB_KEY_Up || ev->sym == XKB_KEY_Down) {
      value = g_dbus_proxy_get_cached_property (self->audio, "Volume");
      if (value && g_variant_is_of_type (value, G_VARIANT_TYPE_UINT32)) {
        guint volume = g_variant_get_uint32 (value);
        if (ev->sym == XKB_KEY_Up && volume < 10) volume++;
        else if (ev->sym == XKB_KEY_Down && volume > 0) volume--;
        else return 0;
        audio_call (self, "SetVolume", g_variant_new ("(u)", volume));
      }
    }
  }

  return 0;
}


static int
call_render (void *param, void *data)
{
  BshCall *self = data;

  bRenderCard (self->wnd, self->card);
  if (self->sk) bRenderCard (self->wnd, self->sk->card);

  return 1;
}


static void
bsh_call_init (BshCall *self)
{
  bBox *boxes[3];
  input_dialog_cancel ();
  self->card = bBuildCard (bDefaultTheme (NULL),
                           "shell call",
                           3, boxes);
  if (boxes[0])
    bAddContent (boxes[0], self->type = bCreateText("音声通話"));
  if (boxes[1])
    bAddContent (boxes[1], self->number = bCreateText(""));
  if (boxes[2])
    bAddContent (boxes[2], self->state = bCreateText(""));

  self->wnd = bCreateLayerWindow ("bananui-shell call",
                                  NULL, 0, 0, /* FIXME: get output from shell */
                                  ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                  30, 0, 0, 0,
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
                                  -1, 1);
  if (!self->wnd) {
    g_critical ("Failed to show call");
  } else {
    bRegisterEventHandler (&self->wnd->keydown, call_handle_key, self);
    bRegisterEventHandler (&self->wnd->redraw, call_render, self);
    bRequestFrame (self->wnd);
  }

  self->sk = bCreateSoftkeyPanel ();
  self->timer = g_timeout_add_seconds (1, timer_cb, self);
  self->audio_watch = g_bus_watch_name (g_getenv ("BANANUI_CALLAUDIO_SESSION_BUS") ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
                                       "de.abscue.obp.CallAudio", G_BUS_NAME_WATCHER_FLAGS_NONE,
                                       audio_appeared, audio_vanished, self, NULL);
  callcounter_increase ();
  bsh_shell_wake (bsh_shell_get_default ());
}


void
bsh_call_accept (BshCall *self)
{
  bsh_cellular_manager_call_action (
    self->call,
    TRUE,
    (GAsyncReadyCallback) call_accept_cb,
    self);
}


void
bsh_call_hangup (BshCall *self)
{
  bsh_cellular_manager_call_action (
    self->call,
    FALSE,
    (GAsyncReadyCallback) call_hangup_cb,
    self);
}


BshCall *
bsh_call_new (WroomdDBusWroomdCall *call)
{
  return g_object_new (BSH_TYPE_CALL,
                       "call", call,
                       NULL);
}

