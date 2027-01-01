/* SPDX-License-Identifier: MIT */
/* Apply MM's static IPv4 configuration through the existing network hook. */
#include <gio/gio.h>
#include <string.h>

#define MM_NAME "org.freedesktop.ModemManager1"
#define MODEM MM_NAME ".Modem"
#define BEARER MM_NAME ".Bearer"

enum { IP_METHOD_STATIC = 2, IP_METHOD_DHCP = 3 };

static GHashTable *bearers;
static GHashTable *attempts;
static GHashTable *dhcp;
static const char *hook = "/usr/local/libexec/bananui-mm-net-hook";

static gboolean run_hook(const char *path, char **settings)
{
    const char *argv[] = { hook, path, NULL };
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    g_autoptr(GError) error = NULL;
    g_subprocess_launcher_setenv(launcher, "IPV4_STATE", settings ? "active" : "idle", TRUE);
    g_subprocess_launcher_setenv(launcher, "IPV4_INTERFACE", settings ? settings[0] : "", TRUE);
    g_subprocess_launcher_setenv(launcher, "IPV4_ADDRESS", settings ? settings[1] : "", TRUE);
    g_subprocess_launcher_setenv(launcher, "IPV4_GATEWAY", settings ? settings[2] : "", TRUE);
    g_subprocess_launcher_setenv(launcher, "IPV4_DNS", settings ? settings[3] : "", TRUE);

    /* Keep hook calls ordered so a disconnect cannot overtake its setup. */
    g_autoptr(GSubprocess) child = g_subprocess_launcher_spawnv(launcher, argv, &error);
    if (child && g_subprocess_wait_check(child, NULL, &error))
        return TRUE;
    g_warning("network hook failed: %s", error->message);
    return FALSE;
}

typedef struct {
    char **settings;
    guint retry_id;
    guint retry_delay;
    gboolean idle_pending;
} HookAttempt;

static void attempt_free(gpointer data)
{
    HookAttempt *attempt = data;
    if (attempt->retry_id)
        g_source_remove(attempt->retry_id);
    g_strfreev(attempt->settings);
    g_free(attempt);
}

static void idle(const char *path)
{
    HookAttempt *attempt = g_hash_table_lookup(attempts, path);
    if (!attempt)
        return;
    if (attempt->retry_id) {
        g_source_remove(attempt->retry_id);
        attempt->retry_id = 0;
    }
    attempt->idle_pending = TRUE;
    if (run_hook(path, NULL))
        g_hash_table_remove(attempts, path);
}

static void update(GDBusProxy *bearer);

static gboolean retry_hook(gpointer data)
{
    GDBusProxy *bearer = data;
    HookAttempt *attempt = g_hash_table_lookup(attempts, g_dbus_proxy_get_object_path(bearer));
    attempt->retry_id = 0;
    update(bearer);
    return G_SOURCE_REMOVE;
}

static gboolean is_ipv4(const char *value)
{
    g_autoptr(GInetAddress) addr = g_inet_address_new_from_string(value);
    return addr && g_inet_address_get_family(addr) == G_SOCKET_FAMILY_IPV4;
}

static void update(GDBusProxy *bearer)
{
    const char *path = g_dbus_proxy_get_object_path(bearer);
    g_autoptr(GVariant) connected = g_dbus_proxy_get_cached_property(bearer, "Connected");
    g_autoptr(GVariant) config = g_dbus_proxy_get_cached_property(bearer, "Ip4Config");
    g_autoptr(GVariant) interface = g_dbus_proxy_get_cached_property(bearer, "Interface");
    guint32 method = 0, prefix;
    const char *address, *gateway = "", *dns = "";

    if (connected && g_variant_get_boolean(connected) && config)
        g_variant_lookup(config, "method", "u", &method);
    if (method == IP_METHOD_DHCP) {
        if (g_hash_table_add(dhcp, g_strdup(path)))
            g_message("DHCP bearers are unsupported");
    } else {
        g_hash_table_remove(dhcp, path);
    }
    if (method != IP_METHOD_STATIC || !interface ||
        !g_variant_lookup(config, "address", "&s", &address) || !is_ipv4(address) ||
        !g_variant_lookup(config, "prefix", "u", &prefix) || prefix > 32) {
        idle(path);
        return;
    }

    const char *ifname = g_variant_get_string(interface, NULL);
    if (!*ifname || strspn(ifname, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != strlen(ifname) ||
        !strcmp(ifname, ".") || !strcmp(ifname, "..")) {
        idle(path);
        return;
    }

    g_variant_lookup(config, "gateway", "&s", &gateway);
    /* The hook takes one DNS server. Use the second if the first is absent. */
    if (!g_variant_lookup(config, "dns1", "&s", &dns) || !is_ipv4(dns))
        g_variant_lookup(config, "dns2", "&s", &dns);

    g_autofree char *cidr = g_strdup_printf("%s/%u", address, prefix);
    char *settings[] = { (char *)ifname, cidr, (char *)gateway,
                         (char *)(is_ipv4(dns) ? dns : ""), NULL };
    HookAttempt *attempt = g_hash_table_lookup(attempts, path);
    if (attempt && (attempt->idle_pending ||
        !g_strv_equal((const char * const *)attempt->settings, (const char * const *)settings))) {
        if (strcmp(attempt->settings[0], ifname))
            idle(path);
        attempt = NULL;
    }
    if (attempt) {
        /* Unrelated property changes must not bypass the retry timer. */
        if (attempt->retry_id || !attempt->retry_delay)
            return;
    } else {
        attempt = g_new0(HookAttempt, 1);
        attempt->settings = g_strdupv(settings);
        g_hash_table_replace(attempts, g_strdup(path), attempt);
    }

    if (run_hook(path, settings)) {
        attempt->retry_delay = 0;
    } else {
        attempt->retry_delay = attempt->retry_delay ? MIN(attempt->retry_delay * 2, 60) : 2;
        attempt->retry_id = g_timeout_add(attempt->retry_delay * 1000, retry_hook, bearer);
    }
}

static void bearer_changed(GDBusProxy *bearer, GVariant *changed,
                           const char * const *invalidated, gpointer data)
{
    (void)changed; (void)invalidated; (void)data;
    update(bearer);
}

static void sync_bearers(GDBusObjectManager *manager)
{
    g_autoptr(GHashTable) paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    GList *objects = g_dbus_object_manager_get_objects(manager);

    /* MM exports bearers separately, so their lifetime follows Modem.Bearers. */
    for (GList *item = objects; item; item = item->next) {
        g_autoptr(GDBusInterface) modem = g_dbus_object_get_interface(item->data, MODEM);
        if (!modem)
            continue;
        g_autofree char *owner = g_dbus_proxy_get_name_owner(G_DBUS_PROXY(modem));
        g_autoptr(GVariant) list = g_dbus_proxy_get_cached_property(G_DBUS_PROXY(modem), "Bearers");
        if (!owner || !list)
            continue;
        GVariantIter iter;
        const char *path;
        g_variant_iter_init(&iter, list);
        while (g_variant_iter_next(&iter, "&o", &path))
            g_hash_table_replace(paths, g_strdup(path), g_strdup(owner));
    }
    g_list_free_full(objects, g_object_unref);

    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, bearers);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        const char *owner = g_hash_table_lookup(paths, key);
        if (g_strcmp0(owner, g_dbus_proxy_get_name(value)) != 0) {
            idle(key);
            g_hash_table_remove(dhcp, key);
            g_hash_table_iter_remove(&iter);
        }
    }

    GDBusConnection *connection = g_dbus_object_manager_client_get_connection(
        G_DBUS_OBJECT_MANAGER_CLIENT(manager));
    g_hash_table_iter_init(&iter, paths);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        if (g_hash_table_contains(bearers, key))
            continue;
        g_autoptr(GError) error = NULL;
        /* A restart can reuse a bearer path before the old proxy is dropped. */
        GDBusProxy *bearer = g_dbus_proxy_new_sync(connection, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
                                                  NULL, value, key, BEARER, NULL, &error);
        if (!bearer) {
            g_warning("cannot watch bearer: %s", error->message);
            continue;
        }
        g_hash_table_insert(bearers, g_strdup(key), bearer);
        g_signal_connect(bearer, "g-properties-changed", G_CALLBACK(bearer_changed), NULL);
        update(bearer);
    }
}

static void object_changed(GDBusObjectManager *manager, GDBusObject *object, gpointer data)
{
    (void)object; (void)data;
    sync_bearers(manager);
}

static void interface_changed(GDBusObjectManager *manager, GDBusObject *object,
                              GDBusInterface *interface, gpointer data)
{
    (void)object; (void)data;
    if (g_str_equal(g_dbus_proxy_get_interface_name(G_DBUS_PROXY(interface)), MODEM))
        sync_bearers(manager);
}

static void properties_changed(GDBusObjectManagerClient *manager, GDBusObjectProxy *object,
                               GDBusProxy *interface, GVariant *changed,
                               const char * const *invalidated, gpointer data)
{
    (void)object; (void)data;
    if (!g_str_equal(g_dbus_proxy_get_interface_name(interface), MODEM))
        return;
    g_autoptr(GVariant) paths = g_variant_lookup_value(changed, "Bearers", G_VARIANT_TYPE("ao"));
    if (paths || g_strv_contains(invalidated, "Bearers"))
        sync_bearers(G_DBUS_OBJECT_MANAGER(manager));
}

int main(int argc, char **argv)
{
    if (argc == 2)
        hook = argv[1];
    else if (argc != 1)
        return 2;

    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusObjectManager) manager = g_dbus_object_manager_client_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,
        MM_NAME, "/org/freedesktop/ModemManager1", NULL, NULL, NULL, NULL, &error);
    if (!manager) {
        g_printerr("ModemManager bus: %s\n", error->message);
        return 1;
    }

    bearers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    attempts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, attempt_free);
    dhcp = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_signal_connect(manager, "object-added", G_CALLBACK(object_changed), NULL);
    g_signal_connect(manager, "object-removed", G_CALLBACK(object_changed), NULL);
    g_signal_connect(manager, "interface-added", G_CALLBACK(interface_changed), NULL);
    g_signal_connect(manager, "interface-removed", G_CALLBACK(interface_changed), NULL);
    g_signal_connect(manager, "interface-proxy-properties-changed", G_CALLBACK(properties_changed), NULL);
    sync_bearers(manager);

    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(loop);
    return 0;
}
