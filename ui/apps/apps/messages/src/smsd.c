/* SPDX-License-Identifier: MIT */
#include "store.h"
#include "mm.h"
#include "../../../../../system/sysd/client.h"
#include <fcntl.h>
#include <glib-unix.h>
#include <signal.h>
#include <locale.h>
#include <unistd.h>
#define WROOMD "de.abscue.obp.Wroomd"
#define SLOT WROOMD ".Slot"
static GMainLoop *loop;
static gboolean failed;
#define MESSAGES "de.abscue.obp.Messages"
#define MESSAGES_PATH "/de/abscue/obp/Messages"
static const char xml[] =
    "<node><interface name='" MESSAGES "'>"
    "<signal name='Stored'><arg type='s'/></signal>"
    "<signal name='StoreFailed'><arg type='s'/></signal>"
    "<signal name='StoreRecovered'/>"
    "<method name='ListUnnotified'><arg direction='out' type='a(sss)'/></method>"
    "<method name='MarkNotified'><arg direction='in' type='as'/></method>"
    "<method name='StoreState'><arg direction='out' type='s'/></method>"
    "</interface></node>";
static GDBusConnection *bus;
static gboolean store_failed;
/* "" while saving works, else the reason of the last StoreFailed. A shell
 * started during a failure reads it here instead of waiting for a change. */
static const char *store_reason = "";

static void emit(const char *signal, GVariant *args)
{
    g_dbus_connection_emit_signal(bus, NULL, MESSAGES_PATH, MESSAGES, signal, args, NULL);
}
static void save_result(gboolean ok, GError *error, const char *id)
{
    if (!ok && !store_failed) {
        const char *reason = g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOSPC) ? "no-space" : "error";
        g_printerr("メッセージを保存できません：%s\n", reason);
        store_reason = reason;
        emit("StoreFailed", g_variant_new("(s)", reason));
    } else if (ok && store_failed) {
        store_reason = "";
        emit("StoreRecovered", NULL);
    }
    store_failed = !ok;
    if (ok && id) emit("Stored", g_variant_new("(s)", id));
}
static void method_call(GDBusConnection *conn, const char *sender, const char *path,
                        const char *iface, const char *method, GVariant *params,
                        GDBusMethodInvocation *inv, gpointer data)
{
    g_autoptr(GError) error = NULL;
    GVariant *reply = NULL;
    if (g_str_equal(method, "ListUnnotified")) {
        reply = sms_unnotified(&error);
    } else if (g_str_equal(method, "StoreState")) {
        reply = g_variant_new("(s)", store_reason);
    } else {
        g_autofree const char **ids = NULL;
        g_variant_get(params, "(^a&s)", &ids);
        if (sms_mark_notified(ids, &error)) reply = g_variant_new("()");
        save_result(reply != NULL, error, NULL);
    }
    if (reply) g_dbus_method_invocation_return_value(inv, reply);
    else g_dbus_method_invocation_return_gerror(inv, error);
}
static const GDBusInterfaceVTable methods = { .method_call = method_call };

/* wroomd cannot replay signals. Keep failed writes in order, including the
 * transition from pending to unknown when the owner disappears. */
typedef struct { char *path, *signal; GVariant *parameters; } Write;
static GQueue writes = G_QUEUE_INIT;
static guint write_retry, write_delay = 30;
static void write_free(Write *item)
{
    g_free(item->path);
    g_free(item->signal);
    g_clear_pointer(&item->parameters, g_variant_unref);
    g_free(item);
}
static gboolean store_write(Write *item)
{
    const char *path = item->path, *signal = item->signal;
    GVariant *parameters = item->parameters;
    g_autofree char *stored = NULL;
    g_autoptr(GError) error = NULL;
    gboolean ok = TRUE;
    if (!signal) ok = sms_pending_unknown(&error);
    else if(g_str_equal(signal,"MessageReceived") && g_variant_is_of_type(parameters,G_VARIANT_TYPE("(sss(qyy))"))) {
        const char *number,*text,*time; guint16 ref; guint8 total,part;
        g_variant_get(parameters,"(&s&s&s(qyy))",&number,&text,&time,&ref,&total,&part);
        ok=sms_receive(path,number,text,time,ref,total,part,&stored,&error);
    } else if(g_str_equal(signal,"MessageSending") && g_variant_is_of_type(parameters,G_VARIANT_TYPE("(sss)"))) {
        const char *id,*number,*text; g_variant_get(parameters,"(&s&s&s)",&id,&number,&text);
        ok=sms_outgoing(path,id,number,text,"pending","送信処理中です。自動再送はしません",&error);
    } else if(g_str_equal(signal,"MessageSent") && g_variant_is_of_type(parameters,G_VARIANT_TYPE("(sssbs)"))) {
        const char *id,*number,*text,*detail; gboolean success;
        g_variant_get(parameters,"(&s&s&sb&s)",&id,&number,&text,&success,&detail);
        ok=sms_outgoing(path,id,number,text,success?"sent":"failed",detail,&error);
        g_print("送信結果 %s：%s\n",id,detail);
    }
    save_result(ok, error, stored);
    return ok;
}
static gboolean flush_writes(gpointer data)
{
    write_retry = 0;
    while (!g_queue_is_empty(&writes)) {
        if (!store_write(g_queue_peek_head(&writes))) {
            write_retry = g_timeout_add_seconds(write_delay, flush_writes, NULL);
            write_delay = MIN(write_delay * 2, 600);
            break;
        }
        write_free(g_queue_pop_head(&writes));
        write_delay = 30;
    }
    return G_SOURCE_REMOVE;
}
static void message(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                    const char *signal, GVariant *parameters, gpointer data)
{
    if (signal && !g_str_has_prefix(signal, "Message")) return;
    Write *item = g_new0(Write, 1);
    item->path = g_strdup(path);
    item->signal = g_strdup(signal);
    item->parameters = parameters ? g_variant_ref(parameters) : NULL;
    g_queue_push_tail(&writes, item);
    if (!write_retry) flush_writes(NULL);
}
typedef struct {
    GDBusProxy *sms, *messaging;
    gboolean ready_to_delete;
    gsize binary_size;
    guint retry, delay;
} Incoming;

static GHashTable *incoming;
static int wake_socket = -1;
static gboolean test_bus, root_wake;
static guint delete_retry;

static void sms_wake(gboolean on)
{
    if (test_bus) return;
    if (geteuid() == 0) {
        if (!on && !root_wake) return;
        const char *value = on ? "bananui-sms 30000000000" : "bananui-sms";
        int fd = open(on ? "/sys/power/wake_lock" : "/sys/power/wake_unlock", O_WRONLY | O_CLOEXEC);
        if (fd >= 0) {
            if (write(fd, value, strlen(value)) == (ssize_t)strlen(value)) root_wake = on;
            close(fd);
        }
    } else if (!on) {
        /* sysd releases the lock when its client disconnects. */
        if (wake_socket >= 0) close(wake_socket);
        wake_socket = -1;
    } else {
        if (wake_socket < 0) wake_socket = sysd_connect();
        char reply[SYSD_REPLY_MAX + 1];
        if (wake_socket >= 0 &&
            (sysd_exchange(wake_socket, "wakelock sms on", reply, SYSD_SHORT_TIMEOUT) < 0 || strcmp(reply, "ok")))
            sms_wake(FALSE);
    }
}
static gboolean retry_delete(gpointer data);
static void incoming_free(Incoming *item)
{
    if (item->retry) g_source_remove(item->retry);
    g_signal_handlers_disconnect_by_data(item->sms, item);
    g_object_unref(item->sms);
    g_object_unref(item->messaging);
    g_free(item);
}
static void release_sms_wake_if_idle(void)
{
    if (g_hash_table_size(incoming)) return;
    g_clear_handle_id(&delete_retry, g_source_remove);
    sms_wake(FALSE);
}
static void forget_sms(const char *path)
{
    if (g_hash_table_remove(incoming, path)) release_sms_wake_if_idle();
}
static gboolean delete_sms(Incoming *item)
{
    const char *path = g_dbus_proxy_get_object_path(item->sms);
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(g_dbus_proxy_get_connection(item->sms),
        g_dbus_proxy_get_name(item->sms), g_dbus_proxy_get_object_path(item->messaging), MM_MESSAGING,
        "Delete", g_variant_new("(o)", path), G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, NULL, NULL);
    if (reply) {
        if (item->binary_size)
            g_printerr("Deleted non-text SMS %s (%" G_GSIZE_FORMAT " bytes)\n",
                strrchr(path, '/') + 1, item->binary_size);
        return TRUE;
    }
    if (!delete_retry) {
        g_printerr("モデムからメッセージを削除できません。再試行します\n");
        delete_retry = g_timeout_add_seconds(5, retry_delete, NULL);
    }
    return FALSE;
}
static gboolean retry_delete(gpointer data)
{
    delete_retry = 0;
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, incoming);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        Incoming *item = value;
        if (item->ready_to_delete && delete_sms(item)) g_hash_table_iter_remove(&iter);
    }
    release_sms_wake_if_idle();
    return G_SOURCE_REMOVE;
}
static gboolean retry_store(gpointer data);
static void receive_mm(GDBusProxy *sms, GVariant *changes, const char *const *invalidated, Incoming *item)
{
    if (item->retry || item->ready_to_delete) return;
    g_autoptr(GVariant) state = g_dbus_proxy_get_cached_property(sms, "State");
    if (!state || g_variant_get_uint32(state) != MM_SMS_RECEIVED) return;
    g_autoptr(GVariant) data = g_dbus_proxy_get_cached_property(sms, "Data");
    item->binary_size = data ? g_variant_n_children(data) : 0;
    if (item->binary_size) {
        /* The text store cannot preserve binary payloads. */
        sms_wake(TRUE);
        item->ready_to_delete = TRUE;
        if (delete_sms(item)) forget_sms(g_dbus_proxy_get_object_path(sms));
        return;
    }
    g_autoptr(GVariant) number = g_dbus_proxy_get_cached_property(sms, "Number");
    g_autoptr(GVariant) body = g_dbus_proxy_get_cached_property(sms, "Text");
    g_autoptr(GVariant) time = g_dbus_proxy_get_cached_property(sms, "Timestamp");
    if (!number || !body || !time) {
        forget_sms(g_dbus_proxy_get_object_path(sms));
        return;
    }
    const char *stamp = g_variant_get_string(time, NULL);
    g_autoptr(GDateTime) datetime = g_date_time_new_from_iso8601(stamp, NULL);
    g_autofree char *display_time = datetime ? g_date_time_format(datetime, "%Y-%m-%d %H:%M:%S%:z") : NULL;
    /* A late multipart fragment can arrive after the initial wake lock expired. */
    sms_wake(TRUE);
    g_autoptr(GError) error = NULL;
    g_autofree char *stored = NULL;
    item->ready_to_delete = sms_receive_mm(g_dbus_proxy_get_object_path(item->messaging),
        g_variant_get_string(number, NULL), g_variant_get_string(body, NULL),
        display_time ? display_time : stamp, &stored, &error);
    save_result(item->ready_to_delete, error, stored);
    if (!item->ready_to_delete) {
        item->delay = item->delay ? MIN(item->delay * 2, 600) : 30;
        item->retry = g_timeout_add_seconds(item->delay, retry_store, item);
    } else if (delete_sms(item)) {
        forget_sms(g_dbus_proxy_get_object_path(sms));
    }
}
static gboolean retry_store(gpointer data)
{
    Incoming *item = data;
    item->retry = 0;
    receive_mm(item->sms, NULL, NULL, item);
    return G_SOURCE_REMOVE;
}
static void track_sms(GDBusProxy *messaging, const char *path, gboolean received)
{
    if (g_hash_table_contains(incoming, path)) return;
    g_autofree char *owner = g_dbus_proxy_get_name_owner(messaging);
    if (!owner) return;
    if (received) sms_wake(TRUE);
    /* MM exports SMS separately, so List/Added supply the path for GetAll and changes. */
    g_autoptr(GDBusProxy) sms = g_dbus_proxy_new_sync(g_dbus_proxy_get_connection(messaging),
        G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL, owner, path, MM_SMS, NULL, NULL);
    g_autoptr(GVariant) state = sms ? g_dbus_proxy_get_cached_property(sms, "State") : NULL;
    if (!state || (g_variant_get_uint32(state) != MM_SMS_RECEIVED &&
                   g_variant_get_uint32(state) != MM_SMS_RECEIVING)) {
        if (!g_hash_table_size(incoming)) sms_wake(FALSE);
        return;
    }
    if (!received) sms_wake(TRUE);
    Incoming *item = g_new0(Incoming, 1);
    item->sms = g_object_ref(sms);
    item->messaging = g_object_ref(messaging);
    g_hash_table_insert(incoming, g_strdup(path), item);
    g_signal_connect(sms, "g-properties-changed", G_CALLBACK(receive_mm), item);
    receive_mm(sms, NULL, NULL, item);
}
static void list_sms(GDBusProxy *messaging)
{
    g_autoptr(GVariant) result = g_dbus_proxy_call_sync(messaging, "List", NULL,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, NULL, NULL);
    g_autoptr(GVariant) cached = result ? NULL : g_dbus_proxy_get_cached_property(messaging, "Messages");
    if (!result && !cached) return;
    g_auto(GStrv) paths = NULL;
    if (result) g_variant_get(result, "(^ao)", &paths);
    else paths = g_variant_dup_objv(cached, NULL);
    for (guint i = 0; paths[i]; i++) track_sms(messaging, paths[i], FALSE);
}
static void mm_modem_changed(GDBusObjectManagerClient *manager, GDBusObjectProxy *object, GDBusProxy *proxy,
                             GVariant *changes, const char *const *invalidated, gpointer data)
{
    gint state;
    /* List can fail before the modem finishes loading its initial SMS list. */
    if (g_str_equal(g_dbus_proxy_get_interface_name(proxy), MM_MODEM) &&
        g_variant_lookup(changes, "State", "i", &state) && state >= MM_MODEM_ENABLED) {
        g_autoptr(GDBusInterface) iface = g_dbus_object_get_interface(G_DBUS_OBJECT(object), MM_MESSAGING);
        if (iface) list_sms(G_DBUS_PROXY(iface));
    }
}
static void mm_interface_added(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{
    GDBusProxy *proxy = G_DBUS_PROXY(iface);
    if (g_str_equal(g_dbus_proxy_get_interface_name(proxy), MM_MESSAGING)) list_sms(proxy);
}
static void mm_object_added(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    g_autoptr(GDBusInterface) iface = g_dbus_object_get_interface(object, MM_MESSAGING);
    if (iface) list_sms(G_DBUS_PROXY(iface));
}
static void mm_object_removed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    const char *path = g_dbus_object_get_object_path(object);
    GHashTableIter iter;
    gpointer value;
    /* A disappearing modem may never emit Messaging.Deleted. */
    g_hash_table_iter_init(&iter, incoming);
    while (g_hash_table_iter_next(&iter, NULL, &value))
        if (g_str_equal(g_dbus_proxy_get_object_path(((Incoming *)value)->messaging), path))
            g_hash_table_iter_remove(&iter);
    release_sms_wake_if_idle();
}
static void mm_interface_removed(GDBusObjectManager *manager, GDBusObject *object, GDBusInterface *iface, gpointer data)
{
    if (g_str_equal(g_dbus_proxy_get_interface_name(G_DBUS_PROXY(iface)), MM_MESSAGING))
        mm_object_removed(manager, object, data);
}
static void mm_owner_changed(GDBusObjectManagerClient *manager, GParamSpec *spec, gpointer data)
{
    g_autofree char *owner = g_dbus_object_manager_client_get_name_owner(manager);
    if (!owner) {
        g_hash_table_remove_all(incoming);
        release_sms_wake_if_idle();
    }
}
static void mm_signal(GDBusObjectManagerClient *manager, GDBusObjectProxy *object, GDBusProxy *proxy,
                      const char *owner, const char *signal, GVariant *params, gpointer data)
{
    if (!g_str_equal(g_dbus_proxy_get_interface_name(proxy), MM_MESSAGING)) return;
    const char *path;
    if (g_str_equal(signal, "Added")) {
        gboolean received;
        g_variant_get(params, "(&ob)", &path, &received);
        if (received) track_sms(proxy, path, TRUE);
    } else if (g_str_equal(signal, "Deleted")) {
        g_variant_get(params, "(&o)", &path);
        Incoming *item = g_hash_table_lookup(incoming, path);
        if (item && item->messaging == proxy) forget_sms(path);
    }
}
static void owner_changed(GDBusConnection *conn,const char *sender,const char *path,const char *iface,const char *signal,GVariant *params,gpointer data)
{
    const char *name,*old,*next; g_variant_get(params,"(&s&s&s)",&name,&old,&next);
    if (*old) message(conn, NULL, NULL, NULL, NULL, NULL, NULL);
}
static void name_acquired(GDBusConnection *conn, const char *name, gpointer data)
{
    GDBusObjectManager *manager = data;
    message(conn, NULL, NULL, NULL, NULL, NULL, NULL);
    if (manager) {
        GList *objects = g_dbus_object_manager_get_objects(manager);
        for (GList *it = objects; it; it = it->next) mm_object_added(manager, it->data, NULL);
        g_list_free_full(objects, g_object_unref);
    }
}
static void name_lost(GDBusConnection *conn,const char *name,gpointer data)
{ g_printerr("メッセージ保存サービスを開始できません\n"); failed=TRUE; g_main_loop_quit(loop); }
static gboolean stop(gpointer data) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
static void closed(GDBusConnection *c,gboolean remote,GError *e,gpointer data) { failed=TRUE; g_printerr("D-Busとの接続が終了しました\n"); g_main_loop_quit(loop); }
int main(int argc,char **argv)
{
    setlocale(LC_ALL, "");
    gboolean session=argc==2 && g_str_equal(argv[1],"--session-bus");
    if(argc>1 && !session) { g_printerr("使い方：bananui-smsd [--session-bus]\n"); return 1; }
    GError *error=NULL; int lock=sms_lock("smsd.lock",TRUE,&error);
    if(lock<0) { g_printerr("保存サービスを起動できません：%s\n",error->message);g_clear_error(&error);return 1; }
    GDBusConnection *conn=g_bus_get_sync(session?G_BUS_TYPE_SESSION:G_BUS_TYPE_SYSTEM,NULL,&error);
    if(!conn) { g_printerr("D-Busに接続できません：%s\n",error->message);g_clear_error(&error);close(lock);return 1; }
    bus = conn;
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(xml, NULL);
    guint registration = g_dbus_connection_register_object(conn, MESSAGES_PATH, node->interfaces[0],
        &methods, NULL, NULL, &error);
    if (!registration) { g_printerr("%s\n", error->message); return 1; }
    loop=g_main_loop_new(NULL,FALSE); g_dbus_connection_set_exit_on_close(conn,FALSE); g_signal_connect(conn,"closed",G_CALLBACK(closed),NULL);
    g_autoptr(GDBusObjectManager) manager = NULL;
    guint sub = 0, owner_sub = 0;
    if (mm_enabled()) {
        test_bus = session;
        manager = g_dbus_object_manager_client_new_sync(conn, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,
            MM, MM_ROOT, NULL, NULL, NULL, NULL, &error);
        if (!manager) {
            g_printerr("モデムを監視できません\n");
            g_clear_error(&error); g_object_unref(conn); g_main_loop_unref(loop); close(lock); return 1;
        }
        incoming = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)incoming_free);
        g_signal_connect(manager, "interface-proxy-properties-changed", G_CALLBACK(mm_modem_changed), NULL);
        g_signal_connect(manager, "interface-proxy-signal", G_CALLBACK(mm_signal), NULL);
        g_signal_connect(manager, "interface-added", G_CALLBACK(mm_interface_added), NULL);
        g_signal_connect(manager, "interface-removed", G_CALLBACK(mm_interface_removed), NULL);
        g_signal_connect(manager, "object-added", G_CALLBACK(mm_object_added), NULL);
        g_signal_connect(manager, "object-removed", G_CALLBACK(mm_object_removed), NULL);
        g_signal_connect(manager, "notify::name-owner", G_CALLBACK(mm_owner_changed), NULL);
    } else {
        sub=g_dbus_connection_signal_subscribe(conn,WROOMD,SLOT,NULL,NULL,NULL,G_DBUS_SIGNAL_FLAGS_NONE,message,NULL,NULL);
        owner_sub=g_dbus_connection_signal_subscribe(conn,"org.freedesktop.DBus","org.freedesktop.DBus","NameOwnerChanged","/org/freedesktop/DBus",WROOMD,G_DBUS_SIGNAL_FLAGS_NONE,owner_changed,NULL,NULL);
    }
    guint owner=g_bus_own_name_on_connection(conn,MESSAGES,G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,name_acquired,name_lost,manager,NULL);
    g_unix_signal_add(SIGTERM,stop,NULL);g_unix_signal_add(SIGINT,stop,NULL);
    if (!failed) g_main_loop_run(loop);
    g_bus_unown_name(owner);
    g_dbus_connection_unregister_object(conn, registration);
    if (write_retry) g_source_remove(write_retry);
    g_queue_clear_full(&writes, (GDestroyNotify)write_free);
    if (sub) g_dbus_connection_signal_unsubscribe(conn,sub);
    if (owner_sub) g_dbus_connection_signal_unsubscribe(conn,owner_sub);
    if (incoming) {
        if (delete_retry) g_source_remove(delete_retry);
        g_hash_table_unref(incoming);
        sms_wake(FALSE);
    }
    g_object_unref(conn);g_main_loop_unref(loop);close(lock);return failed?1:0;
}
