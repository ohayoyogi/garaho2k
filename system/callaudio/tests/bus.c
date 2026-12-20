/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fake.h"
#include "../src/service.h"
#include <glib-unix.h>
#include <signal.h>
#include <locale.h>

#define MM "org.freedesktop.ModemManager1"
#define MM_ROOT "/org/freedesktop/ModemManager1"
#define MM_VOICE MM ".Modem.Voice"
#define MM_CALL MM ".Call"
static const char *mm_modem = MM_ROOT "/Modem/0";

static gboolean mm;
typedef struct {
    const char *path, *direction, *state;
    gboolean present;
    guint registration;
} Call;
static GDBusConnection *bus, *client;
static Call calls[] = {
    { WROOMD_PATH "/test/1", "outgoing", "initializing", FALSE, 0 },
    { WROOMD_PATH "/test/2", "incoming", "ringing", FALSE, 0 }
};
static const char xml[] =
"<node><interface name='org.freedesktop.DBus.ObjectManager'>"
"<method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method>"
"<signal name='InterfacesAdded'><arg type='o'/><arg type='a{sa{sv}}'/></signal>"
"<signal name='InterfacesRemoved'><arg type='o'/><arg type='as'/></signal>"
"</interface><interface name='de.abscue.obp.Wroomd.Call'>"
"<property name='State' type='s' access='read'/><property name='Direction' type='s' access='read'/>"
"<property name='Number' type='s' access='read'/></interface>"
"<interface name='" MM_CALL "'>"
"<property name='State' type='i' access='read'/><property name='Direction' type='i' access='read'/>"
"</interface><interface name='" MM_VOICE "'>"
"<property name='Calls' type='ao' access='read'/>"
"</interface></node>";
static GVariant *mm_paths(void)
{
    GVariantBuilder paths;
    g_variant_builder_init(&paths, G_VARIANT_TYPE("ao"));
    for (guint i = 0; i < G_N_ELEMENTS(calls); i++)
        if (calls[i].present) g_variant_builder_add(&paths, "o", calls[i].path);
    return g_variant_builder_end(&paths);
}
static GVariant *call_state(Call *call)
{
    if (!mm) return g_variant_new_string(call->state);
    const char *states[] = { "", "initializing", "alerting", "ringing", "active", "hold", "waiting", "ending" };
    for (guint i = 0; i < G_N_ELEMENTS(states); i++)
        if (g_str_equal(call->state, states[i])) return g_variant_new_int32(i);
    g_assert_not_reached();
}
static GVariant *props(Call *call)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "State", g_variant_new_string(call->state));
    g_variant_builder_add(&b, "{sv}", "Direction", g_variant_new_string(call->direction));
    g_variant_builder_add(&b, "{sv}", "Number", g_variant_new_string("090-0000-0001"));
    return g_variant_builder_end(&b);
}
static GVariant *ifaces(Call *call)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sa{sv}}"));
    g_variant_builder_add(&b, "{s@a{sv}}", CALL_IFACE, props(call));
    return g_variant_builder_end(&b);
}
static GVariant *mm_voice_interfaces(void)
{
    GVariantBuilder interfaces, properties;
    g_variant_builder_init(&interfaces, G_VARIANT_TYPE("a{sa{sv}}"));
    g_variant_builder_init(&properties, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&properties, "{sv}", "Calls", mm_paths());
    g_variant_builder_add(&interfaces, "{sa{sv}}", MM_VOICE, &properties);
    return g_variant_builder_end(&interfaces);
}
static void managed(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                     const char *name, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    GVariantBuilder objects;
    g_variant_builder_init(&objects, G_VARIANT_TYPE("a{oa{sa{sv}}}"));
    if (mm) {
        g_variant_builder_add(&objects, "{o@a{sa{sv}}}", mm_modem, mm_voice_interfaces());
    } else {
        for (guint i = 0; i < G_N_ELEMENTS(calls); i++)
            if (calls[i].present) g_variant_builder_add(&objects, "{o@a{sa{sv}}}", calls[i].path, ifaces(&calls[i]));
    }
    g_dbus_method_invocation_return_value(inv, g_variant_new("(a{oa{sa{sv}}})", &objects));
}
static GVariant *get_call(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                          const char *name, GError **error, gpointer data)
{
    Call *call = data;
    if (g_str_equal(name, "Calls")) return mm_paths();
    if (g_str_equal(name, "State")) return call_state(call);
    if (g_str_equal(name, "Direction"))
        return mm ? g_variant_new_int32(g_str_equal(call->direction, "incoming") ? 1 : 2) : g_variant_new_string(call->direction);
    return g_variant_new_string("090-0000-0001");
}
static void emit(const char *path, const char *iface, const char *name, GVariant *parameters)
{
    g_autoptr(GError) error = NULL;
    g_assert_true(g_dbus_connection_emit_signal(bus, NULL, path, iface, name, parameters, &error));
    g_assert_no_error(error);
}
static void mm_calls_changed(void)
{
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&changed, "{sv}", "Calls", mm_paths());
    emit(mm_modem, "org.freedesktop.DBus.Properties", "PropertiesChanged",
         g_variant_new("(sa{sv}@as)", MM_VOICE, &changed, g_variant_new_strv(NULL, 0)));
}
static void add(guint i, const char *direction, const char *state)
{
    Call *call = &calls[i];
    g_assert_false(call->present);
    call->present = TRUE;
    call->direction = direction;
    call->state = state;
    if (mm) { mm_calls_changed(); return; }
    emit(WROOMD_PATH, "org.freedesktop.DBus.ObjectManager", "InterfacesAdded",
         g_variant_new("(o@a{sa{sv}})", call->path, ifaces(call)));
}
static void state(guint i, const char *value)
{
    calls[i].state = value;
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "State", call_state(&calls[i]));
    emit(calls[i].path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
         g_variant_new("(sa{sv}@as)", mm ? MM_CALL : CALL_IFACE, &b, g_variant_new_strv(NULL, 0)));
}
static void remove_call(guint i)
{
    g_assert_true(calls[i].present);
    calls[i].present = FALSE;
    if (mm) { mm_calls_changed(); return; }
    const char *interfaces[] = { CALL_IFACE, NULL };
    emit(WROOMD_PATH, "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved",
         g_variant_new("(o^as)", calls[i].path, interfaces));
}
static void own(gboolean acquire)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", acquire ? "RequestName" : "ReleaseName",
        acquire ? g_variant_new("(su)", mm ? MM : WROOMD_NAME, 4) : g_variant_new("(s)", mm ? MM : WROOMD_NAME),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 10000, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(result);
    guint code;
    g_variant_get(result, "(u)", &code);
    g_assert_cmpuint(code, ==, 1);
}
static void spin(void)
{
    while (g_main_context_iteration(NULL, FALSE));
    g_usleep(1000);
}
static void settle(void)
{
    gint64 end = g_get_monotonic_time() + 150 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end) spin();
}
static void wait_running(Fake *f, gboolean running)
{
    gint64 end = g_get_monotonic_time() + 15 * G_TIME_SPAN_SECOND;
    while (f->running != running && g_get_monotonic_time() < end) spin();
    g_assert_cmpint(f->running, ==, running);
    settle();
}
static gboolean unexpected_failure(gpointer data)
{
    g_error("通話音声サービスが予期せず終了しました");
    return G_SOURCE_REMOVE;
}
typedef struct { gboolean done; GVariant *result; GError *error; } Reply;
static void replied(GObject *object, GAsyncResult *result, gpointer data)
{
    Reply *r = data;
    r->result = g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), result, &r->error);
    r->done = TRUE;
}
static GVariant *request(const char *iface, const char *name, GVariant *params, gboolean valid)
{
    Reply r = {0};
    g_dbus_connection_call(bus, CALLAUDIO_NAME, CALLAUDIO_PATH, iface, name, params, NULL,
                           G_DBUS_CALL_FLAGS_NONE, 10000, NULL, replied, &r);
    gint64 end = g_get_monotonic_time() + 15 * G_TIME_SPAN_SECOND;
    while (!r.done && g_get_monotonic_time() < end) spin();
    g_assert_true(r.done);
    if (valid) { g_assert_no_error(r.error); g_assert_nonnull(r.result); }
    else { g_assert_error(r.error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS); g_clear_error(&r.error); }
    return r.result;
}
static void setting(const char *method, GVariant *params)
{
    g_autoptr(GVariant) result = request(CALLAUDIO_NAME, method, params, TRUE);
}
static void assert_properties(gboolean active, const char *output, gboolean muted, guint volume)
{
    g_autoptr(GVariant) result = request("org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", CALLAUDIO_NAME), TRUE);
    g_autoptr(GVariant) values = g_variant_get_child_value(result, 0);
    gboolean actual_active, actual_muted;
    guint actual_volume;
    const char *actual_output;
    g_assert_true(g_variant_lookup(values, "Active", "b", &actual_active));
    g_assert_true(g_variant_lookup(values, "Muted", "b", &actual_muted));
    g_assert_true(g_variant_lookup(values, "Volume", "u", &actual_volume));
    g_assert_true(g_variant_lookup(values, "Output", "&s", &actual_output));
    g_assert_cmpint(actual_active, ==, active);
    g_assert_cmpint(actual_muted, ==, muted);
    g_assert_cmpuint(actual_volume, ==, volume);
    g_assert_cmpstr(actual_output, ==, output);
}
static void test_rollback(void)
{
    Fake f;
    fake_init(&f);
    Audio *audio = audio_new(&f.backend);
    g_assert_true(audio_open(audio, "earpiece", FALSE, 10, NULL));
    guint operations = f.operations;
    g_assert_true(audio_close(audio, NULL));
    /* PCM closure must precede voice mixer shutdown and codec restoration. */
    g_assert_cmpstr(g_ptr_array_index(f.events, operations), ==, "stop");
    g_assert_cmpstr(g_ptr_array_index(f.events, operations + 1), ==, "PRI_MI2S_RX Voice Mixer VoLTE");
    g_assert_cmpstr(g_ptr_array_index(f.events, operations + 2), ==, "VoLTE Capture Mixer TERT_MI2S_TX");
    audio_free(audio);
    fake_clear(&f);
    for (guint i = 1; i <= operations; i++) {
        fake_init(&f);
        f.fail_at = i;
        audio = audio_new(&f.backend);
        g_autoptr(GError) error = NULL;
        g_assert_false(audio_open(audio, "earpiece", FALSE, 10, &error));
        g_assert_nonnull(error);
        audio_free(audio);
        fake_clear(&f);
    }
    g_print("保存・経路設定・PCM開始の全段階で障害時の復元を確認しました\n");
}
static void test_calls(void)
{
    Fake f;
    fake_init(&f);
    Service *service = service_new(client, &f.backend, unexpected_failure, NULL, NULL);
    g_assert_nonnull(service);
    settle();
    assert_properties(FALSE, "earpiece", FALSE, 10);
    g_assert_cmpuint(f.attempts, ==, 0);
    /* The modem's dialing -> alerting sequence uses these public strings. */
    add(0, "outgoing", "initializing");
    wait_running(&f, TRUE);
    g_assert_cmpuint(f.opens, ==, 1);
    g_assert_cmpint(fake_value(&f, "EAR_S"), ==, 3);
    g_assert_cmpint(fake_value(&f, "RX1 Digital Volume"), ==, 84);
    g_assert_cmpint(fake_value(&f, "DEC1 MUX"), ==, 4);
    g_assert_cmpint(fake_value(&f, "CIC1 MUX"), ==, 5);
    g_assert_cmpint(fake_value(&f, "ADC1 Volume"), ==, 6);
    state(0, "ringing"); settle();
    state(0, "active"); settle();
    g_assert_cmpuint(f.opens, ==, 1);
    g_assert_cmpuint(f.closes, ==, 0);
    assert_properties(TRUE, "earpiece", FALSE, 10);
    setting("SetOutput", g_variant_new("(s)", "speaker"));
    g_assert_cmpint(fake_value(&f, "EAR_S"), ==, 0);
    g_assert_cmpint(fake_value(&f, "SPK DAC Switch"), ==, 1);
    g_assert_cmpint(fake_value(&f, "RX3 MIX1 INP1"), ==, 1);
    g_assert_cmpint(fake_value(&f, "RX3 MIX1 INP2"), ==, 2);
    for (guint volume = 0; volume <= 10; volume++) {
        setting("SetVolume", g_variant_new("(u)", volume));
        g_assert_cmpint(fake_value(&f, "RX3 Digital Volume"), ==, volume ? 84 - (10-volume)*4 : 0);
    }
    g_assert_cmpint(fake_value(&f, "TX1 Digital Volume"), ==, 84);
    setting("SetMuted", g_variant_new("(b)", TRUE));
    /* The uplink stays routed so that the modem keeps sending (silent) voice. */
    g_assert_cmpint(fake_value(&f, "TX1 Digital Volume"), ==, 0);
    g_assert_cmpint(fake_value(&f, "VoLTE Capture Mixer TERT_MI2S_TX"), ==, 1);
    g_assert_cmpint(fake_value(&f, "PRI_MI2S_RX Voice Mixer VoLTE"), ==, 1);
    assert_properties(TRUE, "speaker", TRUE, 10);
    setting("SetOutput", g_variant_new("(s)", "earpiece"));
    g_assert_cmpint(fake_value(&f, "SPK DAC Switch"), ==, 0);
    g_assert_cmpint(fake_value(&f, "EAR_S"), ==, 3);
    setting("SetMuted", g_variant_new("(b)", FALSE));
    g_assert_cmpint(fake_value(&f, "TX1 Digital Volume"), ==, 84);
    g_assert_cmpint(fake_value(&f, "VoLTE Capture Mixer TERT_MI2S_TX"), ==, 1);
    g_autoptr(GVariant) invalid = request(CALLAUDIO_NAME, "SetOutput", g_variant_new("(s)", "invalid"), FALSE);
    g_clear_pointer(&invalid, g_variant_unref);
    invalid = request(CALLAUDIO_NAME, "SetVolume", g_variant_new("(u)", 11), FALSE);
    setting("SetOutput", g_variant_new("(s)", "speaker"));
    setting("SetMuted", g_variant_new("(b)", TRUE));
    remove_call(0); wait_running(&f, FALSE); fake_assert_restored(&f);
    assert_properties(FALSE, "earpiece", FALSE, 10);

    guint opens = f.opens;
    add(0, "incoming", "ringing"); settle();
    g_assert_cmpuint(f.opens, ==, opens);
    state(0, "active"); wait_running(&f, TRUE);
    remove_call(0); wait_running(&f, FALSE); fake_assert_restored(&f);
    opens = f.opens;
    add(0, "incoming", "ringing"); settle();
    remove_call(0); settle();
    g_assert_cmpuint(f.opens, ==, opens); fake_assert_restored(&f);

    add(0, "incoming", "active"); wait_running(&f, TRUE);
    opens = f.opens;
    add(1, "incoming", "active"); settle();
    state(0, "hold"); settle();
    setting("SetOutput", g_variant_new("(s)", "speaker"));
    g_assert_true(f.running);
    g_assert_cmpuint(f.opens, ==, opens);
    remove_call(1); wait_running(&f, FALSE); fake_assert_restored(&f);
    assert_properties(FALSE, "speaker", FALSE, 10);
    state(0, "active"); wait_running(&f, TRUE);
    g_assert_cmpint(fake_value(&f, "SPK DAC Switch"), ==, 1);
    state(0, "ending"); wait_running(&f, FALSE);
    remove_call(0); settle(); fake_assert_restored(&f);

    add(0, "outgoing", "active"); wait_running(&f, TRUE);
    own(FALSE); wait_running(&f, FALSE); fake_assert_restored(&f);
    /* Reappearance with a live object is loaded from GetManagedObjects. */
    own(TRUE); wait_running(&f, TRUE);
    remove_call(0); wait_running(&f, FALSE); fake_assert_restored(&f);

    /* Retry starts from unavailable hardware, recovers without another call
     * signal, and also reopens after a running card disappears. */
    f.available = FALSE;
    guint attempts = f.attempts;
    add(0, "outgoing", "initializing"); settle();
    g_assert_cmpuint(f.attempts, >, attempts);
    assert_properties(FALSE, "earpiece", FALSE, 10);
    f.available = TRUE;
    wait_running(&f, TRUE);
    service_audio_lost(service);
    wait_running(&f, FALSE);
    fake_assert_restored(&f);
    wait_running(&f, TRUE);
    /* A physically missing card cannot be restored. New hardware must get a
     * fresh snapshot, never the previous card's saved values. */
    f.available = FALSE;
    service_audio_lost(service);
    wait_running(&f, FALSE);
    fake_recreate_card(&f);
    wait_running(&f, TRUE);
    remove_call(0); wait_running(&f, FALSE); fake_assert_restored(&f);

    /* A repeatedly failing PCM must restore controls on every attempt. */
    f.fail_start = TRUE;
    add(0, "incoming", "active"); settle();
    fake_assert_restored(&f);
    attempts = f.attempts;
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (f.attempts == attempts && g_get_monotonic_time() < end) spin();
    g_assert_cmpuint(f.attempts, >, attempts);
    fake_assert_restored(&f);
    remove_call(0); settle();
    f.fail_start = FALSE;
    attempts = f.attempts;
    /* Ending the call cancels the pending backoff. */
    gint64 until = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < until) spin();
    g_assert_cmpuint(f.attempts, ==, attempts);
    service_free(service); settle(); fake_clear(&f);

    /* A service starting during a call must use the initial object snapshot,
     * and orderly shutdown during that call must restore the codec. */
    fake_init(&f);
    add(0, "incoming", "active");
    service = service_new(client, &f.backend, unexpected_failure, NULL, NULL);
    g_assert_nonnull(service);
    wait_running(&f, TRUE);
    service_free(service); settle();
    fake_clear(&f);
    remove_call(0); settle();
    g_print("私有D-Bus：発着信・拒否・複数通話と保留・消失復帰・音声障害・出力/消音/全音量を確認しました\n");
}
static void test_mm_calls(GDBusNodeInfo *info, const GDBusInterfaceVTable *vtable, guint *voice)
{
    Fake f;
    fake_init(&f);
    Service *service = service_new(client, &f.backend, unexpected_failure, NULL, NULL);
    g_assert_nonnull(service);
    add(0, "incoming", "ringing"); settle();
    g_assert_cmpuint(f.opens, ==, 0);
    state(0, "waiting"); settle();
    g_assert_cmpuint(f.opens, ==, 0);
    state(0, "active"); wait_running(&f, TRUE);
    state(0, "hold"); wait_running(&f, FALSE);
    state(0, "active"); wait_running(&f, TRUE);
    setting("SetOutput", g_variant_new("(s)", "speaker"));
    state(0, "ending"); wait_running(&f, FALSE);
    assert_properties(FALSE, "earpiece", FALSE, 10);
    fake_assert_restored(&f);
    remove_call(0); settle();

    add(1, "outgoing", "initializing"); wait_running(&f, TRUE);
    guint opens = f.opens;
    state(1, "alerting"); settle();
    g_assert_true(f.running);
    g_assert_cmpuint(f.opens, ==, opens);
    state(1, "ending"); wait_running(&f, FALSE);
    remove_call(1); settle();

    add(0, "incoming", "active"); wait_running(&f, TRUE);
    setting("SetOutput", g_variant_new("(s)", "speaker"));
    const char *interfaces[] = { MM_VOICE, NULL };
    g_dbus_connection_unregister_object(bus, *voice);
    g_dbus_connection_unregister_object(bus, calls[0].registration);
    calls[0].present = FALSE;
    emit(MM_ROOT, "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved",
         g_variant_new("(o^as)", mm_modem, interfaces));
    wait_running(&f, FALSE);
    assert_properties(FALSE, "earpiece", FALSE, 10);
    fake_assert_restored(&f);

    /* Reuse the call path with a different state on the replacement modem. */
    mm_modem = MM_ROOT "/Modem/1";
    calls[0].present = TRUE;
    calls[0].state = "ringing";
    calls[0].registration = g_dbus_connection_register_object(bus, calls[0].path, info->interfaces[2],
                                                               vtable, &calls[0], NULL, NULL);
    g_assert_cmpuint(calls[0].registration, >, 0);
    *voice = g_dbus_connection_register_object(bus, mm_modem, info->interfaces[3], vtable, NULL, NULL, NULL);
    g_assert_cmpuint(*voice, >, 0);
    opens = f.opens;
    emit(MM_ROOT, "org.freedesktop.DBus.ObjectManager", "InterfacesAdded",
         g_variant_new("(o@a{sa{sv}})", mm_modem, mm_voice_interfaces()));
    settle();
    g_assert_cmpuint(f.opens, ==, opens);
    state(0, "active"); wait_running(&f, TRUE);
    settle();
    g_assert_cmpuint(f.opens, ==, opens + 1);
    state(0, "ending"); wait_running(&f, FALSE);
    service_free(service); settle(); fake_clear(&f);
}
static gboolean has_daemon(void)
{
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "NameHasOwner", g_variant_new("(s)", CALLAUDIO_NAME),
        G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 10000, NULL, NULL);
    g_assert_nonnull(result);
    gboolean owned;
    g_variant_get(result, "(b)", &owned);
    return owned;
}
static void test_executable(const char *program)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) process = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, program, "--session-bus", NULL);
    g_assert_no_error(error);
    gint64 end = g_get_monotonic_time() + 30 * G_TIME_SPAN_SECOND;
    while (!has_daemon() && g_get_monotonic_time() < end) spin();
    g_assert_true(has_daemon());
    assert_properties(FALSE, "earpiece", FALSE, 10);
    g_autoptr(GSubprocess) duplicate = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, program, "--session-bus", NULL);
    g_assert_no_error(error);
    g_assert_true(g_subprocess_wait(duplicate, NULL, &error));
    g_assert_no_error(error);
    g_assert_cmpint(g_subprocess_get_exit_status(duplicate), ==, 1);
    g_subprocess_send_signal(process, SIGTERM);
    g_assert_true(g_subprocess_wait_check(process, NULL, &error));
    g_assert_no_error(error);
    g_assert_false(has_daemon());
    g_print("実行ファイル：カードを開かない待機・二重起動の拒否・正常終了を確認しました\n");
}
int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    if (argc == 2 && g_str_equal(argv[1], "--rollback-only")) { test_rollback(); return 0; }
    mm = argc == 3 && g_str_equal(argv[2], "--mm");
    g_assert_true(mm || argc == 2);
    if (mm) {
        g_setenv("BANANUI_MODEM_BACKEND", "mm", TRUE);
        calls[0].path = MM_ROOT "/Call/1";
        calls[1].path = MM_ROOT "/Call/2";
    } else {
        g_unsetenv("BANANUI_MODEM_BACKEND");
        test_rollback();
    }
    g_autoptr(GError) error = NULL;
    bus = g_dbus_connection_new_for_address_sync(g_getenv("DBUS_SESSION_BUS_ADDRESS"),
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
    g_assert_no_error(error);
    client = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    g_assert_no_error(error);
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, &error);
    g_assert_no_error(error);
    const GDBusInterfaceVTable root_vtable = { .method_call = managed };
    const GDBusInterfaceVTable call_vtable = { .get_property = get_call };
    guint root = g_dbus_connection_register_object(bus, mm ? MM_ROOT : WROOMD_PATH, info->interfaces[0], &root_vtable, NULL, NULL, &error);
    g_assert_no_error(error);
    g_assert_cmpuint(root, >, 0);
    guint voice = 0;
    if (mm) {
        voice = g_dbus_connection_register_object(bus, mm_modem, info->interfaces[3], &call_vtable, NULL, NULL, &error);
        g_assert_no_error(error);
        g_assert_cmpuint(voice, >, 0);
    }
    for (guint i = 0; i < G_N_ELEMENTS(calls); i++) {
        calls[i].registration = g_dbus_connection_register_object(bus, calls[i].path, info->interfaces[mm ? 2 : 1],
                                                                &call_vtable, &calls[i], NULL, &error);
        g_assert_no_error(error);
        g_assert_cmpuint(calls[i].registration, >, 0);
    }
    own(TRUE);
    if (mm) test_mm_calls(info, &call_vtable, &voice);
    else { test_calls(); test_executable(argv[1]); }
    own(FALSE);
    for (guint i = 0; i < G_N_ELEMENTS(calls); i++) g_dbus_connection_unregister_object(bus, calls[i].registration);
    if (voice) g_dbus_connection_unregister_object(bus, voice);
    g_dbus_connection_unregister_object(bus, root);
    g_object_unref(client);
    g_dbus_connection_close_sync(bus, NULL, NULL);
    g_object_unref(bus);
    return 0;
}
