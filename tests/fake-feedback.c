/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <gio/gio.h>
#include <stdio.h>

static const char xml[] =
    "<node><interface name='org.sigxcpu.Feedback'>"
    "<method name='TriggerFeedback'><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='a{sv}' direction='in'/>"
    "<arg type='i' direction='in'/><arg type='u' direction='out'/></method>"
    "<method name='EndFeedback'><arg type='u' direction='in'/></method>"
    "</interface></node>";
static void method(GDBusConnection *bus, const char *sender, const char *path,
                   const char *interface, const char *name, GVariant *args,
                   GDBusMethodInvocation *invocation, gpointer data)
{
    FILE *log = fopen(data, "a");
    if (g_str_equal(name, "TriggerFeedback")) {
        const char *app, *event;
        gint timeout;
        g_autoptr(GVariant) hints = NULL;
        g_variant_get(args, "(&s&s@a{sv}i)", &app, &event, &hints, &timeout);
        fprintf(log, "trigger %s %s %d\n", app, event, timeout);
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", 42));
    } else {
        guint id;
        g_variant_get(args, "(u)", &id);
        fprintf(log, "end %u\n", id);
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
    }
    fclose(log);
}
static const GDBusInterfaceVTable vtable = { .method_call = method };
int main(int argc, char **argv)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!bus) return 1;
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(xml, NULL);
    if (!g_dbus_connection_register_object(bus, "/org/sigxcpu/Feedback", node->interfaces[0], &vtable, argv[1], NULL, &error)) return 2;
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName", g_variant_new("(su)", "org.sigxcpu.Feedback", 0), G_VARIANT_TYPE("(u)"), 0, 1000, NULL, &error);
    if (!reply) return 3;
    g_print("ready\n");
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(loop);
    return 0;
}
