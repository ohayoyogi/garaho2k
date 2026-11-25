/* SPDX-License-Identifier: MIT */
#include <gio/gio.h>
#include <glib/gstdio.h>
#include "mock-wroomd.h"
#define ROOT "/de/abscue/obp/Wroomd"
#define SLOT ROOT "/qrtr/1"
#define NET SLOT "/net/1"
#define CALL SLOT "/call/1"
#define CTRL ROOT "/Control"
static GDBusObjectManagerServer *manager;
static MockWroomdSlot *slot;
static MockWroomdNetwork *net;
static MockWroomdCall *call;
static gboolean present = TRUE, radio_on = TRUE;
static void network(gboolean on) { mock_wroomd_network_set_ipv4_state(net, on ? "active" : "idle"); mock_wroomd_network_set_ipv6_state(net, "idle"); }
static void registration(void) {
    gboolean available = present && radio_on;
    mock_wroomd_slot_set_card_present(slot, present);
    mock_wroomd_slot_set_priority(slot, present ? 1 : 0);
    mock_wroomd_slot_set_network_state(slot, available ? "registered" : "unavailable");
    mock_wroomd_slot_set_network_technology(slot, available ? "lte" : "none");
    mock_wroomd_slot_set_network_operator(slot, available ? "エミュ通信" : "");
    if (!available) network(FALSE);
}
static void end_call(void) {
    if (!call) return;
    mock_wroomd_call_set_state(call, "ending");
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(call));
    g_dbus_object_manager_server_unexport(manager, CALL);
    g_clear_object(&call);
}
static gboolean accept_call(MockWroomdCall *c, GDBusMethodInvocation *i, gpointer data) {
    (void)data; mock_wroomd_call_set_state(c, "active"); mock_wroomd_call_complete_accept(c, i); return TRUE;
}
static gboolean hangup_call(MockWroomdCall *c, GDBusMethodInvocation *i, gpointer data) {
    (void)data; mock_wroomd_call_complete_hangup(c, i); end_call(); return TRUE;
}
static gboolean start_call(const char *number, const char *direction) {
    if (call || !present || !radio_on) return FALSE;
    MockObjectSkeleton *obj = mock_object_skeleton_new(CALL);
    call = mock_wroomd_call_skeleton_new();
    mock_wroomd_call_set_number(call, number); mock_wroomd_call_set_direction(call, direction);
    mock_wroomd_call_set_state(call, g_str_equal(direction, "incoming") ? "ringing" : "active");
    g_signal_connect(call, "handle-accept", G_CALLBACK(accept_call), NULL);
    g_signal_connect(call, "handle-hangup", G_CALLBACK(hangup_call), NULL);
    mock_object_skeleton_set_wroomd_call(obj, call);
    g_dbus_object_manager_server_export(manager, G_DBUS_OBJECT_SKELETON(obj)); g_object_unref(obj); return TRUE;
}
static gboolean dial(MockWroomdSlot *s, GDBusMethodInvocation *i, const char *number, gpointer data) {
    (void)data; if (!start_call(number, "outgoing")) { g_dbus_method_invocation_return_dbus_error(i, "de.abscue.obp.Wroomd.Internal", "通話を開始できません"); return TRUE; }
    mock_wroomd_slot_complete_dial(s, i); return TRUE;
}
/* A private append-only log; the SMS daemon also stores its own copy from signals. */
static gboolean store_message(const char *kind, const char *number, const char *text) {
    g_autofree char *dir = g_build_filename(g_get_user_state_dir(), "bananui-emu-modem", NULL);
    if (g_mkdir_with_parents(dir, 0700) < 0) return FALSE;
    g_autofree char *path = g_build_filename(dir, "messages.log", NULL);
    g_autoptr(GFile) file = g_file_new_for_path(path); g_autoptr(GError) error = NULL;
    g_autoptr(GFileOutputStream) out = g_file_append_to(file, G_FILE_CREATE_PRIVATE, NULL, &error);
    if (!out) { g_printerr("保存できません: %s\n", error->message); return FALSE; }
    g_autofree char *n = g_strescape(number, NULL), *t = g_strescape(text, NULL);
    g_autofree char *line = g_strdup_printf("%s\t%s\t%s\n", kind, n, t);
    return g_output_stream_write_all(G_OUTPUT_STREAM(out), line, strlen(line), NULL, NULL, &error) && g_output_stream_close(G_OUTPUT_STREAM(out), NULL, &error);
}
static gboolean send_sms(MockWroomdSlot *s, GDBusMethodInvocation *i, const char *number, const char *text, gpointer data) {
    (void)data; if (!present || !radio_on || !store_message("送信", number, text)) { g_dbus_method_invocation_return_dbus_error(i, "de.abscue.obp.Wroomd.Internal", "送信を保存できません"); return TRUE; }
    g_autofree char *ref = g_uuid_string_random();
    mock_wroomd_slot_emit_message_sending(s, ref, number, text);
    mock_wroomd_slot_complete_send_message(s, i, ref);
    mock_wroomd_slot_emit_message_sent(s, ref, number, text, TRUE, "模擬送信済み"); return TRUE;
}
static gboolean activate(MockWroomdSlot *s, GDBusMethodInvocation *i, gpointer d) { (void)d; mock_wroomd_slot_set_priority(s, present ? 1 : 0); mock_wroomd_slot_complete_activate(s, i); return TRUE; }
static gboolean deactivate(MockWroomdSlot *s, GDBusMethodInvocation *i, gpointer d) { (void)d; mock_wroomd_slot_set_priority(s, 0); network(FALSE); mock_wroomd_slot_complete_deactivate(s, i); return TRUE; }
static gboolean power_save(MockWroomdSlot *s, GDBusMethodInvocation *i, gboolean on, gpointer d) { (void)on; (void)d; mock_wroomd_slot_complete_set_power_save(s, i); return TRUE; }
static gboolean radio(MockWroomdSlot *s, GDBusMethodInvocation *i, gboolean on, gpointer d) { (void)d; radio_on = on; registration(); if (!on) end_call(); mock_wroomd_slot_complete_set_radio_power(s, i); return TRUE; }
static gboolean net_start(MockWroomdNetwork *n, GDBusMethodInvocation *i, gpointer d) { (void)d; network(present && radio_on); mock_wroomd_network_complete_start(n, i); return TRUE; }
static gboolean net_apn(MockWroomdNetwork *n, GDBusMethodInvocation *i, const char *apn, gpointer d) { (void)d; if (*apn) mock_wroomd_network_set_apn(n, apn); network(present && radio_on); mock_wroomd_network_complete_start_with_apn(n, i); return TRUE; }
static gboolean net_stop(MockWroomdNetwork *n, GDBusMethodInvocation *i, gpointer d) { (void)d; network(FALSE); mock_wroomd_network_complete_stop(n, i); return TRUE; }
static const char control_xml[] = "<node><interface name='de.abscue.obp.Wroomd.Emulator'><method name='Execute'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='in'/></method></interface></node>";
static void control(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method, GVariant *args, GDBusMethodInvocation *i, gpointer data) {
    (void)c;(void)sender;(void)path;(void)iface;(void)method;(void)data;
    const char *cmd, *a, *b; g_variant_get(args, "(&s&s&s)", &cmd, &a, &b); gboolean ok = TRUE;
    if (g_str_equal(cmd, "sms") && *a && *b && present && radio_on) {
        ok = store_message("受信", a, b);
        if (ok) { g_autoptr(GDateTime) now = g_date_time_new_now_local(); g_autofree char *time = g_date_time_format(now, "%Y-%m-%d %H:%M:%S%:::z"); mock_wroomd_slot_emit_message_received(slot, a, b, time, g_variant_new("(qyy)", 0, 0, 0)); }
    } else if (g_str_equal(cmd, "call") && *a) ok = start_call(a, "incoming");
    else if (g_str_equal(cmd, "hangup")) { if (call) end_call(); else ok = FALSE; }
    else if (g_str_equal(cmd, "signal") && strlen(a) == 1 && *a >= '0' && *a <= '5') mock_wroomd_slot_set_signal(slot, *a - '0');
    else if (g_str_equal(cmd, "roam") && (g_str_equal(a,"on") || g_str_equal(a,"off"))) mock_wroomd_slot_set_roaming(slot, g_str_equal(a,"on"));
    else if (g_str_equal(cmd, "sim") && (g_str_equal(a,"present") || g_str_equal(a,"absent"))) { present = g_str_equal(a,"present"); registration(); if (!present) end_call(); }
    else if (g_str_equal(cmd, "data") && (g_str_equal(a,"on") || g_str_equal(a,"off"))) { if (g_str_equal(a,"on") && (!present || !radio_on)) ok = FALSE; else network(g_str_equal(a,"on")); }
    else ok = FALSE;
    if (ok) g_dbus_method_invocation_return_value(i, NULL); else g_dbus_method_invocation_return_dbus_error(i, "de.abscue.obp.Wroomd.Emulator.Error", "引数または現在の状態が不正です");
}
static const GDBusInterfaceVTable vtable = { .method_call = control };
int main(void) {
    g_autoptr(GError) error = NULL; g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!bus) { g_printerr("バスに接続できません: %s\n", error->message); return 1; }
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName", g_variant_new("(su)", "de.abscue.obp.Wroomd", 4), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    guint result = 0; if (reply) g_variant_get(reply, "(u)", &result); if (result != 1) { g_printerr("名前を取得できません\n"); return 1; }
    manager = g_dbus_object_manager_server_new(ROOT);
    MockObjectSkeleton *obj = mock_object_skeleton_new(SLOT); slot = mock_wroomd_slot_skeleton_new();
    mock_wroomd_slot_set_lock(slot, "none"); mock_wroomd_slot_set_codes(slot, g_variant_new_array(G_VARIANT_TYPE("(s(buu))"), NULL, 0)); mock_wroomd_slot_set_signal(slot, 4); registration();
    g_signal_connect(slot,"handle-dial",G_CALLBACK(dial),NULL); g_signal_connect(slot,"handle-send-message",G_CALLBACK(send_sms),NULL); g_signal_connect(slot,"handle-activate",G_CALLBACK(activate),NULL); g_signal_connect(slot,"handle-deactivate",G_CALLBACK(deactivate),NULL); g_signal_connect(slot,"handle-set-power-save",G_CALLBACK(power_save),NULL); g_signal_connect(slot,"handle-set-radio-power",G_CALLBACK(radio),NULL);
    mock_object_skeleton_set_wroomd_slot(obj, slot); g_dbus_object_manager_server_export(manager,G_DBUS_OBJECT_SKELETON(obj)); g_object_unref(obj);
    obj = mock_object_skeleton_new(NET); net = mock_wroomd_network_skeleton_new(); mock_wroomd_network_set_apn(net, ""); mock_wroomd_network_set_ipv4(net, g_variant_new_array(G_VARIANT_TYPE("{ss}"),NULL,0)); mock_wroomd_network_set_ipv6(net, g_variant_new_array(G_VARIANT_TYPE("{ss}"),NULL,0)); network(FALSE);
    g_signal_connect(net,"handle-start",G_CALLBACK(net_start),NULL); g_signal_connect(net,"handle-start-with-apn",G_CALLBACK(net_apn),NULL); g_signal_connect(net,"handle-stop",G_CALLBACK(net_stop),NULL); mock_object_skeleton_set_wroomd_network(obj,net); g_dbus_object_manager_server_export(manager,G_DBUS_OBJECT_SKELETON(obj)); g_object_unref(obj);
    g_autoptr(MockWroomd) root = mock_wroomd_skeleton_new(); mock_wroomd_set_version(root,"0.1.0-emulator"); if (!g_dbus_interface_skeleton_export(G_DBUS_INTERFACE_SKELETON(root),bus,ROOT,&error)) { g_printerr("%s\n",error->message); return 1; }
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(control_xml, NULL); if (!g_dbus_connection_register_object(bus,CTRL,info->interfaces[0],&vtable,NULL,NULL,&error)) { g_printerr("%s\n",error->message); return 1; }
    g_dbus_object_manager_server_set_connection(manager,bus); g_autoptr(GMainLoop) loop = g_main_loop_new(NULL,FALSE); g_main_loop_run(loop); return 0;
}
