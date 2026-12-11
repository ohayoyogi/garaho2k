/* SPDX-License-Identifier: MIT */
#include "../src/store.h"
#include "fake-wroomd.h"
#include "fake-mm.h"
#include "../src/mm.h"
#include <glib/gstdio.h>
#include <signal.h>
#define ROOT "/de/abscue/obp/Wroomd"
static GDBusObjectManagerServer *server;
static gboolean acquired;
static void pump(guint ms)
{
    gint64 end = g_get_monotonic_time() + ms * 1000;
    do { while (g_main_context_iteration(NULL, FALSE)); g_usleep(1000); } while (g_get_monotonic_time() < end);
}
static void name_acquired(GDBusConnection *bus, const char *name, gpointer data) { acquired = TRUE; }
static FakeCall *add(const char *path, const char *direction, const char *state)
{
    FakeObjectSkeleton *o = fake_object_skeleton_new(path);
    FakeCall *c = fake_call_skeleton_new(); fake_call_set_number(c, "090-0000-0001"); fake_call_set_direction(c, direction); fake_call_set_state(c, state);
    fake_object_skeleton_set_call(o, c); g_dbus_object_manager_server_export(server, G_DBUS_OBJECT_SKELETON(o)); g_object_unref(o); return c;
}
static void expect(guint count, guint outgoing, guint incoming, guint missed)
{
    GPtrArray *list = NULL;
    for (int i = 0; i < 200; i++) {
        if (list) g_ptr_array_unref(list);
        pump(20); list = history_load(NULL);
        if (list && list->len == count) break;
    }
    g_assert_nonnull(list); g_assert_cmpuint(list->len, ==, count);
    guint out = 0, in = 0, miss = 0;
    for (guint i = 0; i < list->len; i++) {
        CallRecord *r = g_ptr_array_index(list, i);
        if (g_str_equal(r->direction, "outgoing")) { out++; g_assert_cmpint(r->duration, >=, 1); }
        if (g_str_equal(r->direction, "incoming")) in++;
        if (g_str_equal(r->direction, "missed")) { miss++; g_assert_cmpint(r->duration, ==, 0); }
        g_assert_cmpstr(r->number, ==, "090-0000-0001");
    }
    g_assert_cmpuint(out, ==, outgoing); g_assert_cmpuint(in, ==, incoming); g_assert_cmpuint(miss, ==, missed); g_ptr_array_unref(list);
}
static FakeMmCall *mm_add(GDBusConnection *bus, FakeMmModemVoice *voice, const char *path, gint direction, gint state)
{
    FakeMmCall *call = fake_mm_call_skeleton_new();
    fake_mm_call_set_number(call, "090-0000-0001");
    fake_mm_call_set_direction(call, direction);
    fake_mm_call_set_state(call, state);
    /* Voice.Calls lists standalone Call objects outside ObjectManager. */
    g_assert_true(g_dbus_interface_skeleton_export(G_DBUS_INTERFACE_SKELETON(call), bus, path, NULL));
    const char *paths[] = { path, NULL };
    fake_mm_modem_voice_set_calls(voice, paths);
    if (g_dbus_interface_skeleton_get_connection(G_DBUS_INTERFACE_SKELETON(voice))) {
        g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(voice));
        fake_mm_modem_voice_emit_call_added(voice, path);
    }
    return call;
}
static void mm_state(FakeMmCall *call, gint state, guint reason)
{
    gint old = fake_mm_call_get_state(call);
    fake_mm_call_set_state(call, state);
    fake_mm_call_set_state_reason(call, reason);
    fake_mm_call_emit_state_changed(call, old, state, reason);
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(call));
}
static void mm_remove(FakeMmModemVoice *voice, FakeMmCall *call)
{
    g_autofree char *path = g_strdup(g_dbus_interface_skeleton_get_object_path(G_DBUS_INTERFACE_SKELETON(call)));
    g_dbus_interface_skeleton_unexport(G_DBUS_INTERFACE_SKELETON(call));
    const char *empty[] = { NULL };
    fake_mm_modem_voice_set_calls(voice, empty);
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(voice));
    fake_mm_modem_voice_emit_call_deleted(voice, path);
    g_object_unref(call);
}
static gint call_snapshots;
static GDBusMessage *count_call_snapshot(GDBusConnection *bus, GDBusMessage *message,
                                        gboolean incoming, gpointer data)
{
    if (!incoming && g_dbus_message_get_message_type(message) == G_DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        GVariant *body = g_dbus_message_get_body(message);
        /* Only Call GetAll replies carry Direction in a property dictionary. */
        if (body && g_variant_is_of_type(body, G_VARIANT_TYPE("(a{sv})"))) {
            g_autoptr(GVariant) properties = g_variant_get_child_value(body, 0);
            gint direction;
            if (g_variant_lookup(properties, "Direction", "i", &direction))
                g_atomic_int_inc(&call_snapshots);
        }
    }
    return message;
}
static void wait_call_snapshot(gint count)
{
    /* Wait for the daemon to read the standalone Call before advancing it. */
    gint64 until = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_atomic_int_get(&call_snapshots) < count && g_get_monotonic_time() < until) pump(20);
    g_assert_cmpint(g_atomic_int_get(&call_snapshots), ==, count);
}
static void test_mm(GDBusConnection *bus, const char *program)
{
    g_autoptr(FakeMmObjectSkeleton) modem = fake_mm_object_skeleton_new(MM_ROOT "/Modem/0");
    FakeMmModemVoice *voice = fake_mm_modem_voice_skeleton_new();
    fake_mm_object_skeleton_set_modem_voice(modem, voice);
    g_dbus_object_manager_server_export(server, G_DBUS_OBJECT_SKELETON(modem));

    guint filter = g_dbus_connection_add_filter(bus, count_call_snapshot, NULL, NULL);
    FakeMmCall *incoming = mm_add(bus, voice, MM_ROOT "/Call/1", MM_DIRECTION_INCOMING, 3);
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) daemon = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, program, "--session-bus", NULL);
    g_assert_no_error(error);
    wait_call_snapshot(1);
    mm_state(incoming, MM_CALL_ACTIVE, 3);
    mm_state(incoming, MM_CALL_TERMINATED, 4);
    expect(1, 0, 1, 0);
    /* Leave the recorded call in Voice.Calls across a daemon restart. */
    g_subprocess_send_signal(daemon, SIGTERM);
    g_assert_true(g_subprocess_wait_check(daemon, NULL, &error));
    g_assert_no_error(error);
    g_clear_object(&daemon);
    daemon = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, program, "--session-bus", NULL);
    g_assert_no_error(error);
    wait_call_snapshot(2);
    mm_remove(voice, incoming);

    FakeMmCall *missed = mm_add(bus, voice, MM_ROOT "/Call/2", MM_DIRECTION_INCOMING, 3);
    wait_call_snapshot(3);
    mm_state(missed, MM_CALL_TERMINATED, 4);
    expect(2, 0, 1, 1);
    mm_remove(voice, missed);

    FakeMmCall *outgoing = mm_add(bus, voice, MM_ROOT "/Call/3", MM_DIRECTION_OUTGOING, 1);
    wait_call_snapshot(4);
    mm_state(outgoing, MM_CALL_ACTIVE, 3);
    pump(1400);
    /* Deletion still commits the call if there was no TERMINATED signal. */
    mm_remove(voice, outgoing);
    expect(3, 1, 1, 1);
    g_subprocess_send_signal(daemon, SIGTERM);
    g_assert_true(g_subprocess_wait_check(daemon, NULL, &error));
    g_assert_no_error(error);
    /* A call that ends while the daemon is down is recorded on recovery. */
    FakeMmCall *offline = mm_add(bus, voice, MM_ROOT "/Call/4", MM_DIRECTION_INCOMING, 3);
    mm_state(offline, MM_CALL_TERMINATED, 4);
    g_clear_object(&daemon);
    daemon = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, program, "--session-bus", NULL);
    g_assert_no_error(error);
    wait_call_snapshot(5);
    expect(4, 1, 1, 2);
    mm_remove(voice, offline);
    FakeMmCall *dropped = mm_add(bus, voice, MM_ROOT "/Call/5", MM_DIRECTION_INCOMING, MM_CALL_ACTIVE);
    wait_call_snapshot(6);
    g_dbus_object_manager_server_unexport(server, MM_ROOT "/Modem/0");
    g_dbus_interface_skeleton_unexport(G_DBUS_INTERFACE_SKELETON(dropped));
    g_object_unref(dropped);
    expect(5, 1, 2, 2);

    g_autoptr(FakeMmObjectSkeleton) replacement = fake_mm_object_skeleton_new(MM_ROOT "/Modem/1");
    g_object_unref(voice);
    voice = fake_mm_modem_voice_skeleton_new();
    fake_mm_object_skeleton_set_modem_voice(replacement, voice);
    /* The first call is already listed when Voice appears. */
    FakeMmCall *listed = mm_add(bus, voice, MM_ROOT "/Call/6", MM_DIRECTION_INCOMING, MM_CALL_ACTIVE);
    g_dbus_object_manager_server_export(server, G_DBUS_OBJECT_SKELETON(replacement));
    wait_call_snapshot(7);
    mm_state(listed, MM_CALL_TERMINATED, 4);
    expect(6, 1, 3, 2);
    mm_remove(voice, listed);

    FakeMmCall *arrived = mm_add(bus, voice, MM_ROOT "/Call/7", MM_DIRECTION_INCOMING, 3);
    wait_call_snapshot(8);
    mm_state(arrived, MM_CALL_TERMINATED, 4);
    expect(7, 1, 3, 3);
    mm_remove(voice, arrived);
    g_subprocess_send_signal(daemon, SIGTERM);
    g_assert_true(g_subprocess_wait_check(daemon, NULL, &error));
    g_assert_no_error(error);
    expect(7, 1, 3, 3);
    g_dbus_connection_remove_filter(bus, filter);
    g_object_unref(voice);
}
static void test_wroomd(GDBusConnection *bus, const char *program, const char *dir, guint *owner)
{
    /* An existing active call must also be observed in the initial snapshot. */
    FakeCall *existing = add(ROOT "/Call0", "incoming", "active");
    GError *e = NULL; GSubprocess *daemon = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &e, program, "--session-bus", NULL); g_assert_no_error(e);
    pump(2500);
    GSubprocess *duplicate = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &e, program, "--session-bus", NULL);
    g_assert_no_error(e); g_assert_true(g_subprocess_wait(duplicate, NULL, &e));
    g_assert_true(g_subprocess_get_if_exited(duplicate)); g_assert_cmpint(g_subprocess_get_exit_status(duplicate), ==, 1); g_object_unref(duplicate);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call0"); g_object_unref(existing); expect(1, 0, 1, 0);
    FakeCall *out = add(ROOT "/Call1", "outgoing", "initializing"); pump(300);
    fake_call_set_state(out, "ringing"); g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(out)); pump(200);
    fake_call_set_state(out, "active"); g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(out)); pump(1400);
    fake_call_set_state(out, "hold"); g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(out)); pump(100);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call1"); g_object_unref(out); expect(2, 1, 1, 0);
    FakeCall *miss = add(ROOT "/Call2", "incoming", "ringing"); pump(200);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call2"); g_object_unref(miss); expect(3, 1, 1, 1);
    g_assert_false(g_dbus_object_manager_server_unexport(server, ROOT "/Call2")); pump(100); expect(3, 1, 1, 1);
    FakeCall *in = add(ROOT "/Call3", "incoming", "ringing"); pump(200); fake_call_set_state(in, "active");
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(in)); pump(250); g_dbus_object_manager_server_unexport(server, ROOT "/Call3"); g_object_unref(in); expect(4, 1, 2, 1);
    /* Service loss is not an observed call ending. Its next owner is watched. */
    FakeCall *lost = add(ROOT "/Call4", "incoming", "ringing"); pump(200);
    g_bus_unown_name(*owner); pump(400); expect(4, 1, 2, 1);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call4"); g_object_unref(lost);
    acquired = FALSE; *owner = g_bus_own_name_on_connection(bus, "de.abscue.obp.Wroomd", G_BUS_NAME_OWNER_FLAGS_NONE, name_acquired, NULL, NULL, NULL);
    pump(800); g_assert_true(acquired);
    miss = add(ROOT "/Call2", "incoming", "ringing"); pump(200); g_dbus_object_manager_server_unexport(server, ROOT "/Call2"); g_object_unref(miss); expect(5, 1, 2, 2);
    /* Failed writes stay queued and retry on the next call notification. */
    g_autofree char *history_path = g_build_filename(dir, "call-history.ini", NULL);
    g_autofree char *backup = NULL; gsize size = 0;
    g_assert_true(g_file_get_contents(history_path, &backup, &size, &e)); g_assert_no_error(e);
    g_assert_true(g_file_set_contents(history_path, "broken", -1, &e)); g_assert_no_error(e);
    miss = add(ROOT "/Call5", "incoming", "ringing"); pump(200);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call5"); g_object_unref(miss); pump(300);
    g_autofree char *broken = NULL; g_file_get_contents(history_path, &broken, NULL, NULL); g_assert_cmpstr(broken, ==, "broken");
    g_assert_true(store_atomic_write(history_path, backup, size, &e)); g_assert_no_error(e);
    miss = add(ROOT "/Call6", "incoming", "ringing"); pump(200);
    fake_call_set_state(miss, "waiting"); g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(miss)); expect(6, 1, 2, 3);
    g_dbus_object_manager_server_unexport(server, ROOT "/Call6"); g_object_unref(miss); expect(7, 1, 2, 4);
    g_subprocess_send_signal(daemon, SIGTERM); g_assert_true(g_subprocess_wait_check(daemon, NULL, &e)); g_assert_no_error(e); g_object_unref(daemon);
}

int main(int argc, char **argv)
{
    gboolean mm = argc == 3 && g_str_equal(argv[2], "--mm");
    g_assert_true(mm || argc == 2);
    if (mm) g_setenv("BANANUI_MODEM_BACKEND", "mm", TRUE);
    else g_unsetenv("BANANUI_MODEM_BACKEND");
    char *dir = g_dir_make_tmp("calllog-tests-XXXXXX", NULL); g_setenv("BANANUI_CONTACTS_DIR", dir, TRUE);
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL); g_assert_nonnull(bus);
    server = g_dbus_object_manager_server_new(mm ? MM_ROOT : ROOT); g_dbus_object_manager_server_set_connection(server, bus);
    guint owner = g_bus_own_name_on_connection(bus, mm ? MM : "de.abscue.obp.Wroomd", G_BUS_NAME_OWNER_FLAGS_NONE, name_acquired, NULL, NULL, NULL);
    for (int i = 0; i < 100 && !acquired; i++) pump(20);
    g_assert_true(acquired);
    if (mm) test_mm(bus, argv[1]);
    else test_wroomd(bus, argv[1], dir, &owner);
    g_bus_unown_name(owner); g_object_unref(server); g_object_unref(bus);
    GDir *d = g_dir_open(dir, 0, NULL); const char *name;
    while ((name = g_dir_read_name(d))) { g_autofree char *p = g_build_filename(dir, name, NULL); g_remove(p); }
    g_dir_close(d); g_rmdir(dir); g_free(dir); return 0;
}
