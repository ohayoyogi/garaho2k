/* SPDX-License-Identifier: MIT */
#include "store.h"
#include "mm.h"
#include <glib-unix.h>
#include <time.h>
#include <unistd.h>
#define SERVICE "de.abscue.obp.Wroomd"
#define ROOT "/de/abscue/obp/Wroomd"
#define CALL SERVICE ".Call"
typedef struct { CallRecord record; gint64 active; gboolean answered, committed; GDBusProxy *proxy, *voice; } Tracked;
static GHashTable *calls;
static GQueue pending = G_QUEUE_INIT;
static GMainLoop *loop;
static char *mm_bus_id;
static gint64 boot_seconds(void)
{
    struct timespec ts; clock_gettime(CLOCK_BOOTTIME, &ts); return ts.tv_sec;
}
static void tracked_free(Tracked *t)
{
    if (t->proxy) g_signal_handlers_disconnect_by_data(t->proxy, t);
    g_clear_object(&t->proxy);
    g_clear_object(&t->voice);
    g_free(t->record.mm_key); g_free(t->record.id); g_free(t->record.number); g_free(t->record.direction); g_free(t);
}
static void flush(void)
{
    while (!g_queue_is_empty(&pending)) {
        CallRecord *r = g_queue_peek_head(&pending);
        GError *e = NULL;
        if (!history_append(r, &e)) {
            g_printerr("通話履歴を保存できません。保存領域とファイル形式を確認してください\n");
            g_clear_error(&e); return;
        }
        record_free(g_queue_pop_head(&pending));
    }
}
static char *property(GDBusProxy *proxy, const char *name)
{
    g_autoptr(GVariant) v = g_dbus_proxy_get_cached_property(proxy, name);
    return v && g_variant_is_of_type(v, G_VARIANT_TYPE_STRING) ? g_variant_dup_string(v, NULL) : g_strdup("");
}
static Tracked *track(const char *path)
{
    Tracked *t = g_hash_table_lookup(calls, path);
    if (!t) {
        t = g_new0(Tracked, 1); t->record.id = g_uuid_string_random();
        t->record.started = g_get_real_time() / G_USEC_PER_SEC;
        g_hash_table_insert(calls, g_strdup(path), t);
    }
    return t;
}
static void observe(GDBusProxy *proxy)
{
    Tracked *t = track(g_dbus_proxy_get_object_path(proxy));
    g_free(t->record.number); t->record.number = property(proxy, "Number");
    g_free(t->record.direction); t->record.direction = property(proxy, "Direction");
    g_autofree char *state = property(proxy, "State");
    if (!t->answered && (g_str_equal(state, "active") || g_str_equal(state, "hold"))) {
        t->answered = TRUE; t->active = boot_seconds();
    }
}
static void added(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    g_autoptr(GDBusInterface) iface = g_dbus_object_get_interface(object, CALL);
    if (iface) observe(G_DBUS_PROXY(iface));
}
static void changed(GDBusObjectManagerClient *manager, GDBusObjectProxy *object, GDBusProxy *proxy,
                    GVariant *properties, const char *const *invalidated, gpointer data)
{
    if (g_str_equal(g_dbus_proxy_get_interface_name(proxy), CALL)) { flush(); observe(proxy); }
}
static gboolean commit(Tracked *t)
{
    if (t->committed) return TRUE;
    if (g_strcmp0(t->record.direction, "incoming") != 0 &&
        g_strcmp0(t->record.direction, "outgoing") != 0) return FALSE;
    CallRecord *r = g_new0(CallRecord, 1);
    r->id = g_strdup(t->record.id); r->number = g_strdup(t->record.number);
    r->direction = g_strdup(g_str_equal(t->record.direction, "incoming") && !t->answered ? "missed" : t->record.direction);
    r->mm_key = g_strdup(t->record.mm_key);
    r->started = t->record.started; r->duration = t->answered ? MAX(0, boot_seconds() - t->active) : 0;
    t->committed = TRUE;
    g_queue_push_tail(&pending, r); flush();
    return TRUE;
}
static void removed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    const char *path = g_dbus_object_get_object_path(object);
    Tracked *t = g_hash_table_lookup(calls, path);
    if (!t) return;
    g_autofree char *owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
    if (!owner || !commit(t)) g_printerr("通話サービスが切断されたため、終了を確認できない通話があります\n");
    g_hash_table_remove(calls, path);
}
static void observe_mm(Tracked *t, gint state)
{
    if (t->committed) return;
    g_clear_pointer(&t->record.number, g_free);
    t->record.number = property(t->proxy, "Number");
    g_autoptr(GVariant) direction = g_dbus_proxy_get_cached_property(t->proxy, "Direction");
    gint dir = direction ? g_variant_get_int32(direction) : 0;
    g_clear_pointer(&t->record.direction, g_free);
    t->record.direction = g_strdup(dir == MM_DIRECTION_INCOMING ? "incoming" : dir == MM_DIRECTION_OUTGOING ? "outgoing" : "");
    if (!t->answered && (state == MM_CALL_ACTIVE || state == MM_CALL_HELD)) {
        t->answered = TRUE; t->active = boot_seconds();
    }
}
static void call_state(GDBusProxy *proxy, const char *owner, const char *signal, GVariant *params, gpointer data)
{
    if (!g_str_equal(signal, "StateChanged")) return;
    Tracked *t = data;
    gint old, state;
    guint reason;
    g_variant_get(params, "(iiu)", &old, &state, &reason);
    observe_mm(t, old);
    observe_mm(t, state);
    flush();
    if (state == MM_CALL_TERMINATED) commit(t);
}
static void track_mm(GDBusProxy *voice, const char *path)
{
    if (g_hash_table_contains(calls, path)) return;
    g_autofree char *owner = g_dbus_proxy_get_name_owner(voice);
    if (!owner) return;
    /* Call objects are exported outside the modem's ObjectManager. */
    g_autoptr(GDBusProxy) call = g_dbus_proxy_new_sync(g_dbus_proxy_get_connection(voice),
        G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL, owner, path, MM_CALL, NULL, NULL);
    g_autoptr(GVariant) state = call ? g_dbus_proxy_get_cached_property(call, "State") : NULL;
    if (!state) return;
    Tracked *t = track(path);
    /* The bus ID scopes unique owners across bus restarts, which can reuse them. */
    g_autofree char *identity = g_strdup_printf("%s %s %s", mm_bus_id, owner, path);
    t->record.mm_key = g_compute_checksum_for_string(G_CHECKSUM_SHA256, identity, -1);
    t->proxy = g_object_ref(call);
    t->voice = g_object_ref(voice);
    g_signal_connect(call, "g-signal", G_CALLBACK(call_state), t);
    gint value = g_variant_get_int32(state);
    observe_mm(t, value);
    if (value == MM_CALL_TERMINATED) commit(t);
}
static void finish_mm(Tracked *t)
{
    g_autoptr(GVariant) state = g_dbus_proxy_get_cached_property(t->proxy, "State");
    observe_mm(t, state ? g_variant_get_int32(state) : 0);
    commit(t);
}
static void mm_voice_signal(GDBusObjectManagerClient *manager, GDBusObjectProxy *object, GDBusProxy *proxy,
                            const char *owner, const char *signal, GVariant *params, gpointer data)
{
    if (!g_str_equal(g_dbus_proxy_get_interface_name(proxy), MM_VOICE)) return;
    const char *path;
    if (g_str_equal(signal, "CallAdded")) {
        g_variant_get(params, "(&o)", &path);
        track_mm(proxy, path);
    } else if (g_str_equal(signal, "CallDeleted")) {
        g_variant_get(params, "(&o)", &path);
        Tracked *t = g_hash_table_lookup(calls, path);
        if (t && t->voice == proxy) {
            finish_mm(t);
            g_hash_table_remove(calls, path);
        }
    }
}
static void mm_interface_added(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{
    GDBusProxy *voice = G_DBUS_PROXY(iface);
    if (!g_str_equal(g_dbus_proxy_get_interface_name(voice), MM_VOICE)) return;
    g_autoptr(GVariant) paths = g_dbus_proxy_get_cached_property(voice, "Calls");
    if (!paths) return;
    GVariantIter iter;
    const char *path;
    g_variant_iter_init(&iter, paths);
    while (g_variant_iter_next(&iter, "&o", &path)) track_mm(voice, path);
}
static void mm_object_added(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    g_autoptr(GDBusInterface) voice = g_dbus_object_get_interface(object, MM_VOICE);
    if (voice) mm_interface_added(manager, object, voice, NULL);
}
static void mm_object_removed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    const char *path = g_dbus_object_get_object_path(object);
    g_autofree char *owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, calls);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        Tracked *t = value;
        if (!g_str_equal(g_dbus_proxy_get_object_path(t->voice), path)) continue;
        /* A modem removed by a live MM ends its calls even without CallDeleted. */
        if (owner) finish_mm(t);
        g_hash_table_iter_remove(&iter);
    }
}
static void mm_interface_removed(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{
    if (g_str_equal(g_dbus_proxy_get_interface_name(G_DBUS_PROXY(iface)), MM_VOICE))
        mm_object_removed(manager, object, data);
}
static void mm_owner_changed(GDBusObjectManagerClient *manager, GParamSpec *spec, gpointer data)
{
    g_autofree char *owner = g_dbus_object_manager_client_get_name_owner(manager);
    if (!owner) g_hash_table_remove_all(calls);
}
static gboolean stop(gpointer data) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && !g_str_equal(argv[1], "--session-bus"))) {
        g_printerr("使い方：bananui-calllogd [--session-bus（試験専用）]\n"); return 2;
    }
    GError *error = NULL;
    int lock = store_lock("calllogd.lock", TRUE, &error);
    if (lock < 0) { g_printerr("履歴記録を開始できません。二重起動と保存領域を確認してください\n"); g_clear_error(&error); return 1; }
    calls = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)tracked_free);
    loop = g_main_loop_new(NULL, FALSE);
    gboolean mm = mm_enabled();
    GDBusObjectManager *manager = g_dbus_object_manager_client_new_for_bus_sync(
        argc == 2 ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
        G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START, mm ? MM : SERVICE, mm ? MM_ROOT : ROOT, NULL, NULL, NULL, NULL, &error);
    if (!manager) { g_printerr("通話サービスの監視を開始できません\n"); g_clear_error(&error); close(lock); return 1; }
    g_autofree char *bus_id = NULL;
    if (mm) {
        GDBusConnection *conn = g_dbus_object_manager_client_get_connection(G_DBUS_OBJECT_MANAGER_CLIENT(manager));
        g_autoptr(GVariant) reply = g_dbus_connection_call_sync(conn, "org.freedesktop.DBus",
            "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetId", NULL, G_VARIANT_TYPE("(s)"),
            G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
        if (!reply) {
            g_printerr("通話サービスのバスを識別できません\n");
            g_object_unref(manager); g_hash_table_unref(calls); g_main_loop_unref(loop); close(lock); return 1;
        }
        g_variant_get(reply, "(s)", &bus_id);
        mm_bus_id = bus_id;
        g_signal_connect(manager, "object-added", G_CALLBACK(mm_object_added), NULL);
        g_signal_connect(manager, "interface-added", G_CALLBACK(mm_interface_added), NULL);
        g_signal_connect(manager, "object-removed", G_CALLBACK(mm_object_removed), NULL);
        g_signal_connect(manager, "interface-removed", G_CALLBACK(mm_interface_removed), NULL);
        g_signal_connect(manager, "interface-proxy-signal", G_CALLBACK(mm_voice_signal), NULL);
        g_signal_connect(manager, "notify::name-owner", G_CALLBACK(mm_owner_changed), NULL);
    } else {
        g_signal_connect(manager, "object-added", G_CALLBACK(added), NULL);
        g_signal_connect(manager, "object-removed", G_CALLBACK(removed), NULL);
        g_signal_connect(manager, "interface-proxy-properties-changed", G_CALLBACK(changed), NULL);
    }
    GList *objects = g_dbus_object_manager_get_objects(manager);
    for (GList *l = objects; l; l = l->next) (mm ? mm_object_added : added)(manager, l->data, NULL);
    g_list_free_full(objects, g_object_unref);
    g_unix_signal_add(SIGTERM, stop, NULL); g_unix_signal_add(SIGINT, stop, NULL);
    g_main_loop_run(loop); flush();
    gboolean failed = !g_queue_is_empty(&pending);
    g_queue_clear_full(&pending, (GDestroyNotify)record_free);
    g_object_unref(manager); g_hash_table_unref(calls); g_main_loop_unref(loop); close(lock);
    return failed ? 1 : 0;
}
