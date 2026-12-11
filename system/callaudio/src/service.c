/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "service.h"

#define MM "org.freedesktop.ModemManager1"
#define MM_ROOT "/org/freedesktop/ModemManager1"
#define MM_VOICE MM ".Modem.Voice"
#define MM_CALL MM ".Call"

enum { MM_DIALING = 1, MM_RINGING_OUT = 2, MM_ACTIVE = 4, MM_TERMINATED = 7, MM_OUTGOING = 2 };

static const char xml[] =
"<node><interface name='de.abscue.obp.CallAudio'>"
"<method name='SetOutput'><arg name='output' type='s' direction='in'/></method>"
"<method name='SetMuted'><arg name='muted' type='b' direction='in'/></method>"
"<method name='SetVolume'><arg name='volume' type='u' direction='in'/></method>"
"<property name='Output' type='s' access='read'/>"
"<property name='Muted' type='b' access='read'/>"
"<property name='Volume' type='u' access='read'/>"
"<property name='Active' type='b' access='read'/>"
"</interface></node>";
struct Service {
    guint refs;
    GDBusConnection *bus;
    GDBusObjectManager *manager;
    GCancellable *cancel;
    Audio *audio;
    GHashTable *mm_calls;
    char *mm_owner;
    guint registration, owner, idle, retry, manager_retry;
    guint delay, manager_delay;
    gboolean desired, active, unavailable, stopping, manager_failed, have_calls;
    char *output;
    gboolean muted;
    guint volume;
    GSourceFunc failed;
    gpointer failed_data;
};
static void reconcile(Service *s);
static void queue_reconcile(Service *s);
static void create_manager(Service *s);
static void unref(Service *s)
{
    if (--s->refs) return;
    g_clear_object(&s->manager);
    g_clear_object(&s->cancel);
    g_clear_object(&s->bus);
    g_clear_pointer(&s->mm_calls, g_hash_table_unref);
    g_free(s->mm_owner);
    g_free(s->output);
    g_free(s);
}
static GVariant *property(GDBusConnection *bus, const char *sender, const char *path,
                          const char *iface, const char *name, GError **error, gpointer data)
{
    Service *s = data;
    if (g_str_equal(name, "Active")) return g_variant_new_boolean(s->active);
    if (g_str_equal(name, "Muted")) return g_variant_new_boolean(s->muted);
    if (g_str_equal(name, "Volume")) return g_variant_new_uint32(s->volume);
    return g_variant_new_string(s->output);
}
static void changed(Service *s)
{
    GVariantBuilder values, invalidated;
    g_variant_builder_init(&values, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_init(&invalidated, G_VARIANT_TYPE("as"));
    const char *names[] = { "Active", "Output", "Muted", "Volume" };
    for (guint i = 0; i < G_N_ELEMENTS(names); i++)
        g_variant_builder_add(&values, "{sv}", names[i], property(NULL, NULL, NULL, NULL, names[i], NULL, s));
    g_dbus_connection_emit_signal(s->bus, NULL, CALLAUDIO_PATH, "org.freedesktop.DBus.Properties",
                                 "PropertiesChanged", g_variant_new("(sa{sv}as)", CALLAUDIO_NAME, &values, &invalidated), NULL);
}
static void set_active(Service *s, gboolean active)
{
    if (s->active == active) return;
    s->active = active;
    g_message("通話音声経路：%s", active ? "接続" : "切断");
    changed(s);
}
static void close_audio(Service *s)
{
    g_autoptr(GError) error = NULL;
    if (!audio_close(s->audio, &error)) g_message("通話前の音声設定を完全には復元できません：%s", error->message);
    set_active(s, FALSE);
}
static gboolean retry_audio(gpointer data)
{
    Service *s = data;
    s->retry = 0;
    reconcile(s);
    return G_SOURCE_REMOVE;
}
static void schedule_retry(Service *s)
{
    if (!s->retry && s->desired && !s->stopping) {
        s->retry = g_timeout_add_seconds(s->delay, retry_audio, s);
        s->delay = MIN(s->delay * 2, 30);
    }
}
static void audio_failed(Service *s, const char *detail)
{
    if (!s->unavailable) g_message("通話音声を使用できません。再試行します：%s", detail);
    s->unavailable = TRUE;
    close_audio(s);
    schedule_retry(s);
}
gboolean service_audio_lost(gpointer data)
{
    Service *s = data;
    if (!s->stopping) audio_failed(s, "音声カードとの接続が切れました");
    return G_SOURCE_REMOVE;
}
static void mm_call_changed(GDBusProxy *call, GVariant *changed, const char *const *invalidated, gpointer data)
{ queue_reconcile(data); }
typedef struct {
    Service *service;
    char *path;
} MmCallRequest;
static void mm_call_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    MmCallRequest *request = data;
    Service *s = request->service;
    g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_finish(result, NULL);
    gpointer key;
    /* A pending GetAll may complete after this path has been reused. */
    if (!s->stopping && g_hash_table_lookup_extended(s->mm_calls, request->path, &key, NULL) &&
        key == request->path) {
        if (proxy) {
            g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(mm_call_changed), s);
            g_hash_table_insert(s->mm_calls, g_ref_string_acquire(request->path), g_steal_pointer(&proxy));
            queue_reconcile(s);
        } else g_hash_table_remove(s->mm_calls, request->path);
    }
    g_ref_string_release(request->path); g_free(request); unref(s);
}
static void mm_call_free(gpointer proxy)
{ if (proxy) g_object_unref(proxy); }
static GDBusProxy *mm_call(Service *s, const char *path)
{
    gpointer proxy;
    if (g_hash_table_lookup_extended(s->mm_calls, path, NULL, &proxy)) return proxy;
    MmCallRequest *request = g_new0(MmCallRequest, 1);
    s->refs++;
    request->service = s;
    request->path = g_ref_string_new(path);
    g_hash_table_insert(s->mm_calls, g_ref_string_acquire(request->path), NULL);
    g_dbus_proxy_new(s->bus, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
        s->mm_owner, path, MM_CALL, s->cancel, mm_call_ready, request);
    return NULL;
}
static gboolean mm_carries_audio(Service *s, GList *objects)
{
    gboolean result = FALSE;
    g_autoptr(GHashTable) present = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (GList *l = objects; l; l = l->next) {
        g_autoptr(GDBusInterface) voice = g_dbus_object_get_interface(l->data, MM_VOICE);
        if (!voice) continue;
        g_autoptr(GVariant) paths = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(voice), "Calls");
        if (!paths) continue;
        GVariantIter iter;
        const char *path;
        g_variant_iter_init(&iter, paths);
        while (g_variant_iter_next(&iter, "&o", &path)) {
            g_hash_table_add(present, g_strdup(path));
            GDBusProxy *call = mm_call(s, path);
            if (!call) { s->have_calls = TRUE; continue; }
            g_autoptr(GVariant) state = g_dbus_proxy_get_cached_property(call, "State");
            g_autoptr(GVariant) direction = g_dbus_proxy_get_cached_property(call, "Direction");
            if (!state) continue;
            gint value = g_variant_get_int32(state);
            if (value != MM_TERMINATED) s->have_calls = TRUE;
            if (value == MM_ACTIVE || (direction && g_variant_get_int32(direction) == MM_OUTGOING &&
                (value == MM_DIALING || value == MM_RINGING_OUT))) result = TRUE;
        }
    }
    /* MM retains terminated calls. A modem restart can also reuse a call path. */
    GHashTableIter iter;
    gpointer key;
    g_hash_table_iter_init(&iter, s->mm_calls);
    while (g_hash_table_iter_next(&iter, &key, NULL))
        if (!g_hash_table_contains(present, key)) g_hash_table_iter_remove(&iter);
    return result;
}
static gboolean carries_audio(Service *s)
{
    s->have_calls = FALSE;
    if (!s->manager) return FALSE;
    g_autofree char *owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(s->manager));
    if (s->mm_calls && g_strcmp0(owner, s->mm_owner) != 0) {
        g_hash_table_remove_all(s->mm_calls);
        g_free(s->mm_owner); s->mm_owner = g_strdup(owner);
    }
    if (!owner) return FALSE;
    gboolean result = FALSE;
    GList *objects = g_dbus_object_manager_get_objects(s->manager);
    if (s->mm_calls) {
        result = mm_carries_audio(s, objects);
        g_list_free_full(objects, g_object_unref);
        return result;
    }
    for (GList *l = objects; l; l = l->next) {
        g_autoptr(GDBusInterface) iface = g_dbus_object_get_interface(l->data, CALL_IFACE);
        if (!iface) continue;
        s->have_calls = TRUE;
        g_autoptr(GVariant) state = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(iface), "State");
        g_autoptr(GVariant) direction = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(iface), "Direction");
        if (!state || !g_variant_is_of_type(state, G_VARIANT_TYPE_STRING)) continue;
        const char *v = g_variant_get_string(state, NULL);
        gboolean outgoing = direction && g_variant_is_of_type(direction, G_VARIANT_TYPE_STRING) &&
                            g_str_equal(g_variant_get_string(direction, NULL), "outgoing");
        /* wroomd maps Origination/CCInProgress to initializing and Alerting to
         * outgoing ringing. A held call alone needs no local speech path. */
        if (g_str_equal(v, "active") || (outgoing &&
            (g_str_equal(v, "initializing") || g_str_equal(v, "ringing")))) result = TRUE;
    }
    g_list_free_full(objects, g_object_unref);
    return result;
}
static void reconcile(Service *s)
{
    gboolean desired = carries_audio(s);
    if (desired != s->desired) {
        s->desired = desired;
        g_message("通話音声の要求：%s", desired ? "あり" : "なし");
    }
    if (!desired) {
        if (s->retry) { g_source_remove(s->retry); s->retry = 0; }
        close_audio(s);
        if (!s->have_calls && (s->muted || !g_str_equal(s->output, "earpiece"))) {
            g_free(s->output);
            s->output = g_strdup("earpiece");
            s->muted = FALSE;
            changed(s);
        }
        s->unavailable = FALSE;
        s->delay = 1;
        return;
    }
    if (s->active || s->retry) return;
    g_autoptr(GError) error = NULL;
    if (!audio_open(s->audio, s->output, s->muted, s->volume, &error)) {
        audio_failed(s, error->message);
        return;
    }
    if (s->unavailable) g_message("通話音声を再び使用できます");
    s->unavailable = FALSE;
    s->delay = 1;
    set_active(s, TRUE);
}
static gboolean idle_reconcile(gpointer data)
{
    Service *s = data;
    s->idle = 0;
    reconcile(s);
    return G_SOURCE_REMOVE;
}
static void queue_reconcile(Service *s)
{
    if (!s->idle && !s->stopping) s->idle = g_idle_add(idle_reconcile, s);
}
static void object_changed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{ queue_reconcile(data); }
static void interface_changed(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{ queue_reconcile(data); }
static void object_removed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    Service *s = data;
    /* Drop old call proxies before a replacement modem can reuse their paths. */
    if (s->mm_calls && !s->stopping) reconcile(s);
    else queue_reconcile(s);
}
static void interface_removed(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{
    Service *s = data;
    if (s->mm_calls && g_str_equal(g_dbus_proxy_get_interface_name(G_DBUS_PROXY(iface)), MM_VOICE))
        object_removed(manager, object, data);
    else queue_reconcile(s);
}
static void properties_changed(GDBusObjectManagerClient *manager, GDBusObjectProxy *object,
                                GDBusProxy *iface, GVariant *values, const char *const *invalidated, gpointer data)
{
    Service *s = data;
    if (g_str_equal(g_dbus_proxy_get_interface_name(iface), s->mm_calls ? MM_VOICE : CALL_IFACE))
        queue_reconcile(s);
}
static void owner_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    /* This also covers daemon replacement, for which only object-removed may
     * be emitted. Rescan after the object manager has updated its cache. */
    queue_reconcile(data);
}
static gboolean retry_manager(gpointer data)
{
    Service *s = data;
    s->manager_retry = 0;
    create_manager(s);
    return G_SOURCE_REMOVE;
}
static void manager_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    Service *s = data;
    g_autoptr(GError) error = NULL;
    GDBusObjectManager *manager = g_dbus_object_manager_client_new_finish(result, &error);
    if (s->stopping) { g_clear_object(&manager); unref(s); return; }
    if (!manager) {
        if (!s->manager_failed) g_message("通話情報を取得できません。再試行します：%s", error->message);
        s->manager_failed = TRUE;
        s->manager_retry = g_timeout_add_seconds(s->manager_delay, retry_manager, s);
        s->manager_delay = MIN(s->manager_delay * 2, 30);
        unref(s);
        return;
    }
    s->manager = manager;
    if (s->manager_failed) g_message("通話情報を再び取得できます");
    s->manager_failed = FALSE;
    s->manager_delay = 1;
    g_signal_connect(manager, "object-added", G_CALLBACK(object_changed), s);
    g_signal_connect(manager, "object-removed", G_CALLBACK(object_removed), s);
    g_signal_connect(manager, "interface-added", G_CALLBACK(interface_changed), s);
    g_signal_connect(manager, "interface-removed", G_CALLBACK(interface_removed), s);
    g_signal_connect(manager, "interface-proxy-properties-changed", G_CALLBACK(properties_changed), s);
    g_signal_connect(manager, "notify::name-owner", G_CALLBACK(owner_changed), s);
    queue_reconcile(s);
    unref(s);
}
static void create_manager(Service *s)
{
    s->refs++;
    g_dbus_object_manager_client_new(s->bus, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,
        s->mm_calls ? MM : WROOMD_NAME, s->mm_calls ? MM_ROOT : WROOMD_PATH, NULL, NULL, NULL, s->cancel, manager_ready, s);
}
static void name_acquired(GDBusConnection *bus, const char *name, gpointer data)
{ create_manager(data); }
static void name_lost(GDBusConnection *bus, const char *name, gpointer data)
{
    Service *s = data;
    g_message("通話音声サービス名を取得または維持できません");
    close_audio(s);
    s->failed(s->failed_data);
}
static void method(GDBusConnection *bus, const char *sender, const char *path, const char *iface,
                    const char *name, GVariant *parameters, GDBusMethodInvocation *inv, gpointer data)
{
    Service *s = data;
    if (g_str_equal(name, "SetOutput")) {
        const char *output;
        g_variant_get(parameters, "(&s)", &output);
        if (!g_str_equal(output, "earpiece") && !g_str_equal(output, "speaker")) {
            g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                                                  "出力は earpiece または speaker を指定してください");
            return;
        }
        if (g_str_equal(output, s->output)) goto done;
        g_free(s->output);
        s->output = g_strdup(output);
    } else if (g_str_equal(name, "SetMuted")) {
        gboolean muted;
        g_variant_get(parameters, "(b)", &muted);
        if (muted == s->muted) goto done;
        s->muted = muted;
    } else if (g_str_equal(name, "SetVolume")) {
        guint volume;
        g_variant_get(parameters, "(u)", &volume);
        if (volume > 10) {
            g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                                                  "音量は0から10で指定してください");
            return;
        }
        if (volume == s->volume) goto done;
        s->volume = volume;
    } else {
        g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD, "不明な操作です");
        return;
    }
    if (s->active) {
        g_autoptr(GError) error = NULL;
        if (!audio_apply(s->audio, s->output, s->muted, s->volume, &error)) {
            audio_failed(s, error->message);
            changed(s);
            g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                "音声設定を保存しましたが、適用できません。再試行します：%s", error->message);
            return;
        }
    }
    changed(s);
    g_message("通話音声設定：出力=%s、消音=%s、音量=%u", g_str_equal(s->output, "speaker") ? "スピーカー" : "受話口",
              s->muted ? "あり" : "なし", s->volume);
done:
    g_dbus_method_invocation_return_value(inv, NULL);
}
static const GDBusInterfaceVTable vtable = { .method_call = method, .get_property = property };
Service *service_new(GDBusConnection *bus, AudioBackend *backend, GSourceFunc failed, gpointer data, GError **error)
{
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, error);
    if (!info) return NULL;
    Service *s = g_new0(Service, 1);
    s->refs = 1;
    s->bus = g_object_ref(bus);
    s->cancel = g_cancellable_new();
    s->audio = audio_new(backend);
    if (g_strcmp0(g_getenv("BANANUI_MODEM_BACKEND"), "mm") == 0)
        s->mm_calls = g_hash_table_new_full(g_str_hash, g_str_equal, (GDestroyNotify)g_ref_string_release, mm_call_free);
    s->output = g_strdup("earpiece");
    s->volume = 10;
    s->delay = s->manager_delay = 1;
    s->failed = failed;
    s->failed_data = data;
    s->registration = g_dbus_connection_register_object(bus, CALLAUDIO_PATH, info->interfaces[0], &vtable, s, NULL, error);
    if (!s->registration) { service_free(s); return NULL; }
    s->owner = g_bus_own_name_on_connection(bus, CALLAUDIO_NAME, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                                           name_acquired, name_lost, s, NULL);
    return s;
}
void service_free(Service *s)
{
    s->stopping = TRUE;
    g_cancellable_cancel(s->cancel);
    if (s->idle) g_source_remove(s->idle);
    if (s->retry) g_source_remove(s->retry);
    if (s->manager_retry) g_source_remove(s->manager_retry);
    if (s->manager) g_signal_handlers_disconnect_by_data(s->manager, s);
    close_audio(s);
    audio_free(s->audio);
    s->audio = NULL;
    if (s->owner) g_bus_unown_name(s->owner);
    if (s->registration) g_dbus_connection_unregister_object(s->bus, s->registration);
    unref(s);
}
