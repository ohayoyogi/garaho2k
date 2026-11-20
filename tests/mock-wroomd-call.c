/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A session-bus-only call fixture: no modem, radio or network is accessed. */
#include <gio/gio.h>
#include "wroomd-dbus.h"

static void closed(GDBusConnection *connection, gboolean remote, GError *error, gpointer data)
{
    g_main_loop_quit(data);
}
int main(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!bus) { g_printerr("%s\n", error->message); return 1; }
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    guint owner = g_bus_own_name_on_connection(bus, "de.abscue.obp.Wroomd", G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL, NULL, NULL);
    g_autoptr(GDBusObjectManagerServer) manager = g_dbus_object_manager_server_new("/de/abscue/obp/Wroomd");
    g_autoptr(WroomdDBusObjectSkeleton) object = wroomd_dbus_object_skeleton_new("/de/abscue/obp/Wroomd/Call/1");
    g_autoptr(WroomdDBusWroomdCall) call = wroomd_dbus_wroomd_call_skeleton_new();
    wroomd_dbus_wroomd_call_set_direction(call, "incoming");
    wroomd_dbus_wroomd_call_set_state(call, "ringing");
    wroomd_dbus_wroomd_call_set_number(call, g_getenv("BANANUI_FAKE_CALL_NUMBER") ?: "");
    wroomd_dbus_object_skeleton_set_wroomd_call(object, call);
    g_dbus_object_manager_server_export(manager, G_DBUS_OBJECT_SKELETON(object));
    g_dbus_object_manager_server_set_connection(manager, bus);
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    g_signal_connect(bus, "closed", G_CALLBACK(closed), loop);
    g_main_loop_run(loop);
    g_bus_unown_name(owner);
    return 0;
}
