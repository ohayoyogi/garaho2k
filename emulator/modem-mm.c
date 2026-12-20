/* SPDX-License-Identifier: MIT */
#include <gio/gio.h>
#include "mock-mm.h"


#define SERVICE "org.freedesktop.ModemManager1"
#define ROOT "/org/freedesktop/ModemManager1"
#define CALLS ROOT "/Call/"
#define MESSAGES ROOT "/SMS/"
#define CTRL ROOT "/Control"
#define OPERATOR "エミュ通信"

/* Values from ModemManager-enums.h, without a libmm-glib dependency. */
enum { MODEM_FAILED = -1, MODEM_LOCKED = 2, MODEM_DISABLED, MODEM_ENABLED = 6,
       MODEM_REGISTERED = 8, MODEM_CONNECTED = 11 };
enum { FAILED_NONE = 0, FAILED_SIM_MISSING = 2 };
enum { POWER_OFF = 1, POWER_LOW, POWER_ON };
enum { LOCK_UNKNOWN, LOCK_NONE, LOCK_PIN, LOCK_PUK = 4 };
enum { REG_IDLE, REG_HOME, REG_ROAMING = 5 };
enum { ACCESS_LTE = 1 << 14, IP_STATIC = 2 };
enum { CALL_UNKNOWN, CALL_DIALING, CALL_RINGING_IN = 3, CALL_ACTIVE, CALL_TERMINATED = 7 };
enum { INCOMING = 1, OUTGOING };
enum { REASON_UNKNOWN, REASON_STARTED, REASON_INCOMING, REASON_ACCEPTED, REASON_TERMINATED };
enum { SMS_UNKNOWN, SMS_RECEIVING = 2, SMS_RECEIVED, SMS_SENDING, SMS_SENT };
enum { PDU_DELIVER = 1, PDU_SUBMIT = 2, STORAGE_UNKNOWN = 0, STORAGE_SIM = 1 };

static GDBusObjectManagerServer *manager;
static GHashTable *plain_objects;
static MockMmModem *modem;
static char *modem_path, *sim_path, *bearer_path;
static guint modem_id;
static MockMmModemModem3gpp *gpp;
static MockMmModemVoice *voice;
static MockMmModemMessaging *messaging;
static MockMmBearer *bearer;
static MockMmCall *current_call;
static gboolean present, enabled = TRUE, registered = TRUE, roaming;
static guint power = POWER_ON, lock = LOCK_NONE, bars = 4, call_id, sms_id;

static void flush(gpointer iface) {
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(iface));
}

static gboolean fail(GDBusMethodInvocation *i, const char *reason, const char *message) {
    g_autofree char *name = g_strconcat("org.freedesktop.ModemManager1.Error.Core.", reason, NULL);
    g_dbus_method_invocation_return_dbus_error(i, name, message);
    return TRUE;
}

static void unexport_interface(gpointer iface) {
    g_dbus_interface_skeleton_unexport(iface);
    g_object_unref(iface);
}

static void export_interface(const char *path, gpointer iface) {
    /* ModemManager advertises only modems through ObjectManager. */
    g_autoptr(GDBusConnection) bus = g_dbus_object_manager_server_get_connection(manager);
    g_autoptr(GError) error = NULL;
    if (!g_dbus_interface_skeleton_export(iface, bus, path, &error)) {
        g_error("Cannot export %s: %s", path, error->message);
    }
    g_hash_table_insert(plain_objects, g_strdup(path), g_object_ref(iface));
}

static char **paths(const char *prefix) {
    GPtrArray *result = g_ptr_array_new_with_free_func(g_free);
    GHashTableIter iter;
    gpointer key;
    g_hash_table_iter_init(&iter, plain_objects);
    while (g_hash_table_iter_next(&iter, &key, NULL)) {
        const char *path = key;
        if (g_str_has_prefix(path, prefix)) g_ptr_array_add(result, g_strdup(path));
    }
    g_ptr_array_add(result, NULL);
    return (char **)g_ptr_array_free(result, FALSE);
}

static gboolean available(void) {
    return modem && present && enabled && power == POWER_ON && lock == LOCK_NONE && registered;
}

static void call_state(MockMmCall *call, gint state, guint reason) {
    gint old = mock_mm_call_get_state(call);
    mock_mm_call_set_state(call, state);
    mock_mm_call_set_state_reason(call, reason);
    flush(call);
    mock_mm_call_emit_state_changed(call, old, state, reason);
}

static void end_call(void) {
    if (!current_call) return;
    call_state(current_call, CALL_TERMINATED, REASON_TERMINATED);
    /* Keep the object exported so call log clients can observe TERMINATED. */
    g_clear_object(&current_call);
}

static void registration(void) {
    gboolean online = available();
    if (!online) {
        if (bearer) mock_mm_bearer_set_connected(bearer, FALSE);
        end_call();
    }
    gint state;
    if (!present) state = MODEM_FAILED;
    else if (lock != LOCK_NONE) state = MODEM_LOCKED;
    else if (!enabled || power != POWER_ON) state = MODEM_DISABLED;
    else if (!online) state = MODEM_ENABLED;
    else state = bearer && mock_mm_bearer_get_connected(bearer) ? MODEM_CONNECTED : MODEM_REGISTERED;
    mock_mm_modem_set_state(modem, state);
    mock_mm_modem_set_state_failed_reason(modem, present ? FAILED_NONE : FAILED_SIM_MISSING);
    mock_mm_modem_voice_set_emergency_only(voice, !present);
    mock_mm_modem_set_power_state(modem, power);
    mock_mm_modem_set_sim(modem, present ? sim_path : "/");
    mock_mm_modem_set_unlock_required(modem, present ? lock : LOCK_UNKNOWN);
    GVariantBuilder retries;
    g_variant_builder_init(&retries, G_VARIANT_TYPE("a{uu}"));
    if (present && lock != LOCK_NONE) {
        g_variant_builder_add(&retries, "{uu}", (guint)LOCK_PIN, lock == LOCK_PUK ? 0u : 3u);
        g_variant_builder_add(&retries, "{uu}", (guint)LOCK_PUK, 10u);
    }
    mock_mm_modem_set_unlock_retries(modem, g_variant_builder_end(&retries));
    mock_mm_modem_set_signal_quality(modem, g_variant_new("(ub)", online ? bars * 20 : 0, online));
    mock_mm_modem_set_access_technologies(modem, online ? ACCESS_LTE : 0);
    if (!gpp) return;
    mock_mm_modem_modem3gpp_set_registration_state(gpp, online ? (roaming ? REG_ROAMING : REG_HOME) : REG_IDLE);
    mock_mm_modem_modem3gpp_set_operator_name(gpp, online ? OPERATOR : "");
    mock_mm_modem_modem3gpp_set_operator_code(gpp, online ? "00101" : "");
}

static gboolean enable(MockMmModem *m, GDBusMethodInvocation *i, gboolean on, gpointer data) {
    (void)data;
    if (on && (!present || lock != LOCK_NONE)) return fail(i, "WrongState", "SIM unavailable");
    enabled = on;
    if (on) power = POWER_ON;
    registration();
    mock_mm_modem_complete_enable(m, i);
    return TRUE;
}

static gboolean set_power(MockMmModem *m, GDBusMethodInvocation *i, guint state, gpointer data) {
    (void)data;
    if (state < POWER_OFF || state > POWER_ON) return fail(i, "InvalidArgs", "Invalid power state");
    power = state;
    registration();
    mock_mm_modem_complete_set_power_state(m, i);
    return TRUE;
}

static gboolean send_pin(MockMmSim *sim, GDBusMethodInvocation *i, const char *pin, gpointer data) {
    (void)data;
    if (lock != LOCK_PIN || !*pin) return fail(i, "WrongState", "SIM cannot be unlocked with a PIN");
    lock = LOCK_NONE;
    registration();
    mock_mm_sim_complete_send_pin(sim, i);
    return TRUE;
}

static gboolean send_puk(MockMmSim *sim, GDBusMethodInvocation *i, const char *puk, const char *pin, gpointer data) {
    (void)data;
    if (lock != LOCK_PUK || !*puk || !*pin) return fail(i, "WrongState", "SIM cannot be unlocked with a PUK");
    lock = LOCK_NONE;
    registration();
    mock_mm_sim_complete_send_puk(sim, i);
    return TRUE;
}

static void set_sim(gboolean inserted, guint new_lock) {
    if (inserted && !present) {
        MockMmSim *sim = mock_mm_sim_skeleton_new();
        mock_mm_sim_set_active(sim, TRUE);
        mock_mm_sim_set_operator_name(sim, OPERATOR);
        g_signal_connect(sim, "handle-send-pin", G_CALLBACK(send_pin), NULL);
        g_signal_connect(sim, "handle-send-puk", G_CALLBACK(send_puk), NULL);
        export_interface(sim_path, sim);
        g_object_unref(sim);
    } else if (!inserted && present) {
        g_hash_table_remove(plain_objects, sim_path);
    }
    present = inserted;
    lock = new_lock;
    registration();
}

static void network(gboolean on) {
    if (on && !bearer) {
        bearer = mock_mm_bearer_skeleton_new();
        GVariantBuilder ip;
        g_variant_builder_init(&ip, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&ip, "{sv}", "method", g_variant_new_uint32(IP_STATIC));
        g_variant_builder_add(&ip, "{sv}", "address", g_variant_new_string("192.0.2.2"));
        g_variant_builder_add(&ip, "{sv}", "prefix", g_variant_new_uint32(24));
        g_variant_builder_add(&ip, "{sv}", "gateway", g_variant_new_string("192.0.2.1"));
        g_variant_builder_add(&ip, "{sv}", "dns1", g_variant_new_string("192.0.2.53"));
        g_variant_builder_add(&ip, "{sv}", "dns2", g_variant_new_string("192.0.2.54"));
        g_variant_builder_add(&ip, "{sv}", "mtu", g_variant_new_uint32(1440));
        mock_mm_bearer_set_ip4_config(bearer, g_variant_builder_end(&ip));
        mock_mm_bearer_set_interface(bearer, "emu-wwan");
        mock_mm_bearer_set_connected(bearer, TRUE);
        export_interface(bearer_path, bearer);
        const char *list[] = { bearer_path, NULL };
        mock_mm_modem_set_bearers(modem, list);
    }
    if (bearer) mock_mm_bearer_set_connected(bearer, on);
    registration();
}

static gboolean connect_data(MockMmModemSimple *s, GDBusMethodInvocation *i, GVariant *properties, gpointer data) {
    (void)properties; (void)data;
    if (!available()) return fail(i, "WrongState", "Network unavailable");
    network(TRUE);
    mock_mm_modem_simple_complete_connect(s, i, bearer_path);
    return TRUE;
}

static gboolean disconnect_data(MockMmModemSimple *s, GDBusMethodInvocation *i, const char *path, gpointer data) {
    (void)data;
    if (!g_str_equal(path, "/") && !(bearer && g_str_equal(path, bearer_path))) {
        return fail(i, "NotFound", "Bearer not found");
    }
    network(FALSE);
    mock_mm_modem_simple_complete_disconnect(s, i);
    return TRUE;
}

static gboolean start(MockMmCall *call, GDBusMethodInvocation *i, gpointer data) {
    (void)data;
    if (call != current_call || mock_mm_call_get_direction(call) != OUTGOING ||
            mock_mm_call_get_state(call) != CALL_UNKNOWN) {
        return fail(i, "WrongState", "Call cannot be started");
    }
    call_state(call, CALL_DIALING, REASON_STARTED);
    call_state(call, CALL_ACTIVE, REASON_ACCEPTED);
    mock_mm_call_complete_start(call, i);
    return TRUE;
}

static gboolean accept(MockMmCall *call, GDBusMethodInvocation *i, gpointer data) {
    (void)data;
    if (mock_mm_call_get_state(call) != CALL_RINGING_IN) return fail(i, "WrongState", "Call is not ringing");
    call_state(call, CALL_ACTIVE, REASON_ACCEPTED);
    mock_mm_call_complete_accept(call, i);
    return TRUE;
}

static gboolean hangup(MockMmCall *call, GDBusMethodInvocation *i, gpointer data) {
    (void)data;
    if (call != current_call) return fail(i, "WrongState", "Call already ended");
    end_call();
    mock_mm_call_complete_hangup(call, i);
    return TRUE;
}

static void update_calls(void) {
    g_auto(GStrv) list = paths(CALLS);
    mock_mm_modem_voice_set_calls(voice, (const char *const *)list);
    flush(voice);
}

static char *new_call(const char *number, gint direction) {
    if (current_call) return NULL;
    char *path = g_strdup_printf(CALLS "%u", ++call_id);
    current_call = mock_mm_call_skeleton_new();
    mock_mm_call_set_number(current_call, number);
    mock_mm_call_set_direction(current_call, direction);
    mock_mm_call_set_state(current_call, direction == INCOMING ? CALL_RINGING_IN : CALL_UNKNOWN);
    mock_mm_call_set_state_reason(current_call, direction == INCOMING ? REASON_INCOMING : REASON_UNKNOWN);
    g_signal_connect(current_call, "handle-start", G_CALLBACK(start), NULL);
    g_signal_connect(current_call, "handle-accept", G_CALLBACK(accept), NULL);
    g_signal_connect(current_call, "handle-hangup", G_CALLBACK(hangup), NULL);
    export_interface(path, current_call);
    update_calls();
    mock_mm_modem_voice_emit_call_added(voice, path);
    return path;
}

static gboolean create_call(MockMmModemVoice *v, GDBusMethodInvocation *i, GVariant *properties, gpointer data) {
    (void)data;
    const char *number;
    if (!g_variant_lookup(properties, "number", "&s", &number) || !*number) {
        return fail(i, "InvalidArgs", "Number is required");
    }
    /* MM allows only these numbers in emergency-only mode without a SIM. */
    static const char *const emergency[] = { "112", "911", "000", "08", "110", "999", "118", "119", NULL };
    if (!present && !g_strv_contains(emergency, number)) {
        return fail(i, "Unauthorized", "Only emergency calls allowed");
    }
    if (present && !available()) return fail(i, "WrongState", "Call unavailable");
    g_autofree char *path = new_call(number, OUTGOING);
    if (!path) return fail(i, "WrongState", "Call unavailable");
    mock_mm_modem_voice_complete_create_call(v, i, path);
    return TRUE;
}

static gboolean delete_call(MockMmModemVoice *v, GDBusMethodInvocation *i, const char *path, gpointer data) {
    (void)data;
    if (!g_str_has_prefix(path, CALLS)) return fail(i, "NotFound", "Call not found");
    if (current_call && g_str_equal(path, g_dbus_interface_skeleton_get_object_path(G_DBUS_INTERFACE_SKELETON(current_call)))) {
        return fail(i, "WrongState", "Call has not ended");
    }
    if (!g_hash_table_remove(plain_objects, path)) return fail(i, "NotFound", "Call not found");
    update_calls();
    mock_mm_modem_voice_emit_call_deleted(v, path);
    mock_mm_modem_voice_complete_delete_call(v, i);
    return TRUE;
}

static gboolean send_sms(MockMmSms *sms, GDBusMethodInvocation *i, gpointer data) {
    (void)data;
    if (!available() || mock_mm_sms_get_state(sms) != SMS_UNKNOWN) return fail(i, "WrongState", "SMS cannot be sent");
    mock_mm_sms_set_state(sms, SMS_SENDING);
    flush(sms);
    mock_mm_sms_set_state(sms, SMS_SENT);
    flush(sms);
    mock_mm_sms_complete_send(sms, i);
    return TRUE;
}

static gboolean finish_receive(gpointer data) {
    MockMmSms *sms = data;
    mock_mm_sms_set_text(sms, g_object_get_data(G_OBJECT(sms), "assembled-text"));
    mock_mm_sms_set_state(sms, SMS_RECEIVED);
    return G_SOURCE_REMOVE;
}

static void update_messages(void) {
    g_auto(GStrv) list = paths(MESSAGES);
    mock_mm_modem_messaging_set_messages(messaging, (const char *const *)list);
    flush(messaging);
}

static char *new_sms(const char *number, const char *text, gboolean received, gboolean multipart) {
    char *path = g_strdup_printf(MESSAGES "%u", ++sms_id);
    MockMmSms *sms = mock_mm_sms_skeleton_new();
    mock_mm_sms_set_state(sms, received ? (multipart ? SMS_RECEIVING : SMS_RECEIVED) : SMS_UNKNOWN);
    mock_mm_sms_set_pdu_type(sms, received ? PDU_DELIVER : PDU_SUBMIT);
    mock_mm_sms_set_number(sms, number);
    mock_mm_sms_set_text(sms, multipart ? "" : text);
    mock_mm_sms_set_data(sms, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, NULL, 0, 1));
    mock_mm_sms_set_storage(sms, received ? STORAGE_SIM : STORAGE_UNKNOWN);
    if (received) {
        g_autoptr(GDateTime) now = g_date_time_new_now_local();
        g_autofree char *time = g_date_time_format_iso8601(now);
        mock_mm_sms_set_timestamp(sms, time);
    }
    g_signal_connect(sms, "handle-send", G_CALLBACK(send_sms), NULL);
    export_interface(path, sms);
    update_messages();
    mock_mm_modem_messaging_emit_added(messaging, path, received);
    if (multipart) {
        /* Publish the assembled text only when the final part arrives. */
        g_object_set_data_full(G_OBJECT(sms), "assembled-text", g_strdup(text), g_free);
        g_timeout_add_full(G_PRIORITY_DEFAULT, 2000, finish_receive, g_object_ref(sms), g_object_unref);
    }
    g_object_unref(sms);
    return path;
}

static gboolean create_sms(MockMmModemMessaging *m, GDBusMethodInvocation *i, GVariant *properties, gpointer data) {
    (void)data;
    const char *number, *text;
    if (!g_variant_lookup(properties, "number", "&s", &number) || !*number ||
            !g_variant_lookup(properties, "text", "&s", &text)) {
        return fail(i, "InvalidArgs", "Number and text are required");
    }
    g_autofree char *path = new_sms(number, text, FALSE, FALSE);
    mock_mm_modem_messaging_complete_create(m, i, path);
    return TRUE;
}

static gboolean list_sms(MockMmModemMessaging *m, GDBusMethodInvocation *i, gpointer data) {
    (void)data;
    mock_mm_modem_messaging_complete_list(m, i, mock_mm_modem_messaging_get_messages(m));
    return TRUE;
}

static gboolean delete_sms(MockMmModemMessaging *m, GDBusMethodInvocation *i, const char *path, gpointer data) {
    (void)data;
    if (!g_str_has_prefix(path, MESSAGES) || !g_hash_table_remove(plain_objects, path)) {
        return fail(i, "NotFound", "SMS not found");
    }
    update_messages();
    mock_mm_modem_messaging_complete_delete(m, i);
    return TRUE;
}

static void remove_modem(void) {
    /* Child objects only belong to this modem, including terminated calls. */
    g_hash_table_remove_all(plain_objects);
    g_dbus_object_manager_server_unexport(manager, modem_path);
    g_clear_object(&current_call);
    g_clear_object(&bearer);
    g_clear_object(&messaging);
    g_clear_object(&voice);
    g_clear_object(&gpp);
    g_clear_object(&modem);
    g_clear_pointer(&modem_path, g_free);
    g_clear_pointer(&sim_path, g_free);
    g_clear_pointer(&bearer_path, g_free);
    present = FALSE;
}

static void export_modem(gboolean with_sim) {
    modem_path = g_strdup_printf(ROOT "/Modem/%u", modem_id);
    sim_path = g_strdup_printf(ROOT "/SIM/%u", modem_id);
    bearer_path = g_strdup_printf(ROOT "/Bearer/%u", modem_id++);
    enabled = registered = TRUE;
    roaming = FALSE;
    power = POWER_ON;
    bars = 4;
    modem = mock_mm_modem_skeleton_new();
    voice = mock_mm_modem_voice_skeleton_new();
    mock_mm_modem_set_manufacturer(modem, "Bananui");
    mock_mm_modem_set_revision(modem, "0.1.0");
    /* Array properties start empty: generated code rejects a NULL list on export. */
    static const char *const none[] = { NULL };
    mock_mm_modem_set_bearers(modem, none);
    mock_mm_modem_set_own_numbers(modem, none);
    mock_mm_modem_voice_set_calls(voice, none);
    g_signal_connect(modem, "handle-enable", G_CALLBACK(enable), NULL);
    g_signal_connect(modem, "handle-set-power-state", G_CALLBACK(set_power), NULL);
    g_signal_connect(voice, "handle-create-call", G_CALLBACK(create_call), NULL);
    g_signal_connect(voice, "handle-delete-call", G_CALLBACK(delete_call), NULL);
    g_autoptr(GDBusObjectSkeleton) obj = g_dbus_object_skeleton_new(modem_path);
    g_dbus_object_skeleton_add_interface(obj, G_DBUS_INTERFACE_SKELETON(modem));
    g_dbus_object_skeleton_add_interface(obj, G_DBUS_INTERFACE_SKELETON(voice));
    if (with_sim) {
        gpp = mock_mm_modem_modem3gpp_skeleton_new();
        messaging = mock_mm_modem_messaging_skeleton_new();
        MockMmModemSimple *simple = mock_mm_modem_simple_skeleton_new();
        mock_mm_modem_messaging_set_messages(messaging, none);
        g_signal_connect(messaging, "handle-list", G_CALLBACK(list_sms), NULL);
        g_signal_connect(messaging, "handle-create", G_CALLBACK(create_sms), NULL);
        g_signal_connect(messaging, "handle-delete", G_CALLBACK(delete_sms), NULL);
        g_signal_connect(simple, "handle-connect", G_CALLBACK(connect_data), NULL);
        g_signal_connect(simple, "handle-disconnect", G_CALLBACK(disconnect_data), NULL);
        g_dbus_object_skeleton_add_interface(obj, G_DBUS_INTERFACE_SKELETON(gpp));
        g_dbus_object_skeleton_add_interface(obj, G_DBUS_INTERFACE_SKELETON(messaging));
        g_dbus_object_skeleton_add_interface(obj, G_DBUS_INTERFACE_SKELETON(simple));
        g_object_unref(simple);
    }
    /* Populate the properties before announcing the replacement. */
    set_sim(with_sim, LOCK_NONE);
    g_dbus_object_manager_server_export(manager, obj);
}

static const char control_xml[] =
    "<node><interface name='org.freedesktop.ModemManager1.Emulator'>"
    "<method name='Execute'><arg type='s' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/></method></interface></node>";

static void control(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
        GVariant *args, GDBusMethodInvocation *i, gpointer data) {
    (void)c; (void)sender; (void)path; (void)iface; (void)method; (void)data;
    const char *cmd, *a, *b;
    g_variant_get(args, "(&s&s&s)", &cmd, &a, &b);
    gboolean on = g_str_equal(a, "on"), off = g_str_equal(a, "off");
    gboolean ok = TRUE;
    if (g_str_equal(cmd, "modem-remove") && modem) {
        remove_modem();
    } else if (g_str_equal(cmd, "modem-export") && !modem &&
            (g_str_equal(a, "present") || g_str_equal(a, "absent"))) {
        export_modem(g_str_equal(a, "present"));
    } else if (!modem) {
        ok = FALSE;
    } else if ((g_str_equal(cmd, "sms") || g_str_equal(cmd, "sms-multipart")) && *a && *b && available()) {
        g_autofree char *sms_path = new_sms(a, b, TRUE, g_str_equal(cmd, "sms-multipart"));
    } else if (g_str_equal(cmd, "call") && *a && available()) {
        g_autofree char *call_path = new_call(a, INCOMING);
        ok = call_path != NULL;
    } else if (g_str_equal(cmd, "hangup") && current_call) {
        end_call();
    } else if (g_str_equal(cmd, "signal") && *a >= '0' && *a <= '5' && !a[1]) {
        bars = *a - '0';
        registration();
    } else if (g_str_equal(cmd, "roam") && (on || off)) {
        roaming = on;
        registration();
    } else if (g_str_equal(cmd, "registration") && (on || off)) {
        registered = on;
        registration();
    } else if (g_str_equal(cmd, "sim") && gpp && g_str_equal(a, "absent")) {
        set_sim(FALSE, LOCK_NONE);
    } else if (g_str_equal(cmd, "sim") && gpp && g_str_equal(a, "present")) {
        set_sim(TRUE, LOCK_NONE);
    } else if (g_str_equal(cmd, "sim") && gpp && g_str_equal(a, "locked")) {
        set_sim(TRUE, LOCK_PIN);
    } else if (g_str_equal(cmd, "sim") && gpp && g_str_equal(a, "puk")) {
        set_sim(TRUE, LOCK_PUK);
    } else if (g_str_equal(cmd, "data") && gpp && (off || (on && available()))) {
        network(on);
    } else {
        ok = FALSE;
    }
    if (ok) g_dbus_method_invocation_return_value(i, NULL);
    else fail(i, "InvalidArgs", "Invalid command or modem state");
}

static const GDBusInterfaceVTable vtable = { .method_call = control };

int main(void) {
    /* The fixture must be pointed at the emulator's private bus. */
    const char *address = g_getenv("DBUS_SYSTEM_BUS_ADDRESS");
    if (!address || !*address) {
        g_printerr("DBUS_SYSTEM_BUS_ADDRESS is required\n");
        return 1;
    }
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!bus) {
        g_printerr("バスに接続できません: %s\n", error->message);
        return 1;
    }

    manager = g_dbus_object_manager_server_new(ROOT);
    plain_objects = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, unexport_interface);
    g_dbus_object_manager_server_set_connection(manager, bus);
    export_modem(TRUE);

    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(control_xml, NULL);
    if (!g_dbus_connection_register_object(bus, CTRL, info->interfaces[0], &vtable, NULL, NULL, &error)) {
        g_printerr("%s\n", error->message);
        return 1;
    }
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "RequestName", g_variant_new("(su)", SERVICE, 4u),
            G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    guint result = 0;
    if (reply) g_variant_get(reply, "(u)", &result);
    if (result != 1) {
        g_printerr("名前を取得できません\n");
        return 1;
    }
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(loop);
    return 0;
}
