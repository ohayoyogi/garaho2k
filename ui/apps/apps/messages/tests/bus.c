/* SPDX-License-Identifier: MIT */
#include "../src/store.h"
#include "../src/mm.h"
#include "fake-mm.h"
#include <glib-unix.h>
#include <signal.h>
#include <locale.h>
#include <unistd.h>
#include <glib/gstdio.h>
#define SERVICE "de.abscue.obp.Wroomd"
#define ROOT "/de/abscue/obp/Wroomd"
#define PATH ROOT "/test/0"
#define SLOT SERVICE ".Slot"
static GDBusConnection *bus;static GMainLoop *loop;static guint calls;static gboolean reply_done;
static const char xml[]="<node>"
"<interface name='org.freedesktop.DBus.ObjectManager'><method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method></interface>"
"<interface name='de.abscue.obp.Wroomd.Slot'><method name='SendMessage'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='out'/></method>"
"<signal name='MessageSending'><arg type='s'/><arg type='s'/><arg type='s'/></signal>"
"<signal name='MessageSent'><arg type='s'/><arg type='s'/><arg type='s'/><arg type='b'/><arg type='s'/></signal>"
"<signal name='MessageReceived'><arg type='s'/><arg type='s'/><arg type='s'/><arg type='(qyy)'/></signal></interface></node>";
static void emit(const char *name,GVariant *params){GError *error=NULL;g_assert_true(g_dbus_connection_emit_signal(bus,NULL,PATH,SLOT,name,params,&error));g_assert_no_error(error);}
static void method(GDBusConnection *c,const char *s,const char *p,const char *i,const char *name,GVariant *params,GDBusMethodInvocation *inv,gpointer data)
{
    if(g_str_equal(name,"GetManagedObjects")){
        GVariantBuilder objects,interfaces,props;g_variant_builder_init(&objects,G_VARIANT_TYPE("a{oa{sa{sv}}}"));g_variant_builder_init(&interfaces,G_VARIANT_TYPE("a{sa{sv}}"));g_variant_builder_init(&props,G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&props,"{sv}","CardPresent",g_variant_new_boolean(TRUE));g_variant_builder_add(&props,"{sv}","Lock",g_variant_new_string("none"));
        g_variant_builder_add(&interfaces,"{sa{sv}}",SLOT,&props);g_variant_builder_add(&objects,"{oa{sa{sv}}}",PATH,&interfaces);g_dbus_method_invocation_return_value(inv,g_variant_new("(a{oa{sa{sv}}})",&objects));return;
    }
    const char *number,*text;g_variant_get(params,"(&s&s)",&number,&text);calls++;
    g_autofree char *id=g_strdup_printf("fake-%u",calls);
    emit("MessageSending",g_variant_new("(sss)",id,number,text));
    g_dbus_method_invocation_return_value(inv,g_variant_new("(s)",id));
    emit("MessageSent",g_variant_new("(sssbs)",id,number,text,FALSE,"0/1通受付済み; QMI 55 (WmsMessageNotSent); RP=None; TP=None"));
}
static const GDBusInterfaceVTable vtable={.method_call=method};
static void own(gboolean acquire)
{
    g_autoptr(GVariant) result=g_dbus_connection_call_sync(bus,"org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus",acquire?"RequestName":"ReleaseName",acquire?g_variant_new("(su)",SERVICE,4):g_variant_new("(s)",SERVICE),G_VARIANT_TYPE("(u)"),G_DBUS_CALL_FLAGS_NONE,10000,NULL,NULL);g_assert_nonnull(result);
}
static gboolean has_daemon(void)
{
    g_autoptr(GVariant) result=g_dbus_connection_call_sync(bus,"org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","NameHasOwner",g_variant_new("(s)","de.abscue.obp.Messages"),G_VARIANT_TYPE("(b)"),G_DBUS_CALL_FLAGS_NONE,10000,NULL,NULL);gboolean b=FALSE;if(result)g_variant_get(result,"(b)",&b);return b;
}
static void spin(void){while(g_main_context_iteration(NULL,FALSE));g_usleep(10000);}
static void wait_daemon(gboolean wanted){gint64 until=g_get_monotonic_time()+60*G_TIME_SPAN_SECOND;while(has_daemon()!=wanted && g_get_monotonic_time()<until)spin();g_assert_cmpint(has_daemon(),==,wanted);}
static GPtrArray *messages(void){g_autoptr(GKeyFile) f=sms_load(NULL);return f?sms_list(f):NULL;}
static void wait_count(guint count){gint64 until=g_get_monotonic_time()+60*G_TIME_SPAN_SECOND;for(;;){g_autoptr(GPtrArray) list=messages();if(list && list->len==count)return;g_assert_cmpint(g_get_monotonic_time(),<,until);spin();}}
static void reply(GObject *source,GAsyncResult *result,gpointer data){GError *e=NULL;g_autoptr(GVariant) r=g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),result,&e);g_assert_no_error(e);g_assert_nonnull(r);reply_done=TRUE;}
static GSubprocess *start_daemon(const char *program){GError *e=NULL;GSubprocess *p=g_subprocess_new(G_SUBPROCESS_FLAGS_NONE,&e,program,"--session-bus",NULL);g_assert_no_error(e);g_assert_nonnull(p);wait_daemon(TRUE);return p;}
static void stop_daemon(GSubprocess *p){g_subprocess_send_signal(p,SIGTERM);g_assert_true(g_subprocess_wait_check(p,NULL,NULL));g_object_unref(p);wait_daemon(FALSE);}
static gboolean stop(gpointer data){g_main_loop_quit(loop);return G_SOURCE_REMOVE;}
static void demo(void)
{
    g_assert_true(sms_receive(PATH,"090-0000-0001","明日の待ち合わせは、駅前でお願いします。","2026-11-15 09:30:00+09:00",0,0,0,NULL,NULL));
    g_assert_true(sms_outgoing(PATH,"demo-failed","090-0000-0002","こんにちは。メッセージの送信テストです。","failed","QMI 55 (WmsMessageNotSent)",NULL));
    g_assert_true(sms_receive(PATH,"090-0000-0003","届いたら返信してください。","2026-11-15 10:15:00+09:00",0,0,0,NULL,NULL));
    const char *contacts=g_getenv("BANANUI_CONTACTS_DIR");if(contacts){g_mkdir_with_parents(contacts,0700);g_autofree char *p=g_build_filename(contacts,"contacts.ini",NULL);g_assert_true(g_file_set_contents(p,"[形式]\n版=1\n[11111111-1111-4111-8111-111111111111]\nname=テスト連絡先\nnumber0=090-0000-0001\n",-1,NULL));}
}
#define MODEM MM_ROOT "/Modem/0"
#define SMS_PATH MM_ROOT "/SMS/1"
static gboolean listed(FakeMmModemMessaging *messaging, GDBusMethodInvocation *inv, gpointer data)
{
    fake_mm_modem_messaging_complete_list(messaging, inv, fake_mm_modem_messaging_get_messages(messaging));
    return TRUE;
}
static gboolean deleted(FakeMmModemMessaging *messaging, GDBusMethodInvocation *inv, const char *path, gpointer data)
{
    FakeMmSms *sms = data;
    g_assert_cmpstr(path, ==, SMS_PATH);
    g_assert_cmpuint(fake_mm_sms_get_state(sms), ==, MM_SMS_RECEIVED);
    g_autoptr(GPtrArray) list = messages();
    g_assert_nonnull(list);
    gboolean binary = g_variant_n_children(fake_mm_sms_get_data(sms)) != 0;
    if (binary) {
        g_assert_cmpuint(list->len, ==, calls);
    } else {
        g_assert_cmpuint(list->len, ==, calls + 1 - (calls >= 5));
        gboolean found = FALSE;
        for (guint i = 0; i < list->len; i++) {
            Sms *stored = g_ptr_array_index(list, i);
            if (g_str_equal(stored->text, fake_mm_sms_get_text(sms))) {
                g_assert_cmpstr(stored->time, ==, "2026-11-15 09:30:00+09:00");
                found = TRUE;
            }
        }
        g_assert_true(found);
    }
    calls++;
    const char *empty[] = { NULL };
    fake_mm_modem_messaging_set_messages(messaging, empty);
    g_dbus_interface_skeleton_unexport(G_DBUS_INTERFACE_SKELETON(sms));
    fake_mm_modem_messaging_complete_delete(messaging, inv);
    fake_mm_modem_messaging_emit_deleted(messaging, path);
    return TRUE;
}
static void mm_sms(FakeMmModemMessaging *messaging, FakeMmSms *sms, guint state, const char *body)
{
    fake_mm_sms_set_data(sms, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, NULL, 0, 1));
    fake_mm_sms_set_number(sms, "090-0000-0001");
    fake_mm_sms_set_timestamp(sms, "2026-11-15T09:30:00+09:00");
    fake_mm_sms_set_text(sms, body);
    fake_mm_sms_set_state(sms, state);
    const char *paths[] = { SMS_PATH, NULL };
    fake_mm_modem_messaging_set_messages(messaging, paths);
    /* Messaging.List returns paths to Sms objects outside ObjectManager. */
    g_assert_true(g_dbus_interface_skeleton_export(G_DBUS_INTERFACE_SKELETON(sms), bus, SMS_PATH, NULL));
}
static void wait_deletes(guint count)
{
    gint64 until = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (calls < count && g_get_monotonic_time() < until) spin();
    g_assert_cmpuint(calls, ==, count);
}
#define MESSAGES "de.abscue.obp.Messages"
#define MESSAGES_PATH "/de/abscue/obp/Messages"
static guint failures, recoveries, stored;
static void store_signal(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                         const char *signal, GVariant *args, gpointer data)
{
    if (g_str_equal(signal, "StoreFailed")) {
        const char *reason;
        g_variant_get(args, "(&s)", &reason);
        g_assert_cmpstr(reason, ==, "no-space");
        failures++;
    } else if (g_str_equal(signal, "StoreRecovered")) recoveries++;
    else if (g_str_equal(signal, "Stored")) stored++;
}
static void request_done(GObject *source, GAsyncResult *result, gpointer data)
{
    GAsyncResult **done = data;
    *done = g_object_ref(result);
}
static GVariant *request(const char *method, GVariant *params)
{
    GError *error = NULL;
    /* After acquiring its name smsd calls Messaging.List synchronously.
     * Keep serving the fake modem while waiting for the daemon's reply. */
    g_autoptr(GAsyncResult) done = NULL;
    g_dbus_connection_call(bus, MESSAGES, MESSAGES_PATH, MESSAGES, method,
        params, NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, request_done, &done);
    while (!done) g_main_context_iteration(NULL, TRUE);
    GVariant *reply = g_dbus_connection_call_finish(bus, done, &error);
    if (error) g_error("%s failed after %u deletes: %s", method, calls, error->message);
    g_assert_nonnull(reply);
    return reply;
}
static void test_mm(const char *program, const char *dir)
{
    g_autoptr(GDBusObjectManagerServer) manager = g_dbus_object_manager_server_new(MM_ROOT);
    g_dbus_object_manager_server_set_connection(manager, bus);
    g_autoptr(FakeMmObjectSkeleton) modem = fake_mm_object_skeleton_new(MODEM);
    FakeMmModemMessaging *messaging = fake_mm_modem_messaging_skeleton_new();
    FakeMmSms *sms = fake_mm_sms_skeleton_new();
    /* List needs a terminated vector even when the modem has no messages. */
    const char *empty[] = { NULL };
    fake_mm_modem_messaging_set_messages(messaging, empty);
    g_signal_connect(messaging, "handle-list", G_CALLBACK(listed), NULL);
    g_signal_connect(messaging, "handle-delete", G_CALLBACK(deleted), sms);
    fake_mm_object_skeleton_set_modem_messaging(modem, messaging);
    g_dbus_object_manager_server_export(manager, G_DBUS_OBJECT_SKELETON(modem));
    g_autoptr(GVariant) owner = g_dbus_connection_call_sync(bus,"org.freedesktop.DBus","/org/freedesktop/DBus",
        "org.freedesktop.DBus","RequestName",g_variant_new("(su)",MM,4),G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE,10000,NULL,NULL);
    g_assert_nonnull(owner);
    guint status;
    g_variant_get(owner, "(u)", &status);
    g_assert_cmpuint(status, ==, 1);

    GSubprocess *daemon = start_daemon(program);
    mm_sms(messaging, sms, MM_SMS_RECEIVING, "前");
    fake_mm_modem_messaging_emit_added(messaging, SMS_PATH, TRUE);
    for (guint i = 0; i < 25; i++) spin();
    g_autoptr(GPtrArray) before = messages();
    g_assert_cmpuint(before->len, ==, 0);
    g_assert_cmpuint(calls, ==, 0);
    fake_mm_sms_set_text(sms, "前後");
    fake_mm_sms_set_state(sms, MM_SMS_RECEIVED);
    g_dbus_interface_skeleton_flush(G_DBUS_INTERFACE_SKELETON(sms));
    wait_count(1);
    wait_deletes(1);
    stop_daemon(daemon);

    /* Startup List finds a complete message without a new Added signal. */
    mm_sms(messaging, sms, MM_SMS_RECEIVED, "起動前");
    daemon = start_daemon(program);
    wait_count(2);
    wait_deletes(2);

    /* The modem vanishes while a multipart message is incomplete. */
    mm_sms(messaging, sms, MM_SMS_RECEIVING, "未完");
    fake_mm_modem_messaging_emit_added(messaging, SMS_PATH, TRUE);
    for (guint i = 0; i < 25; i++) spin();
    g_dbus_object_manager_server_unexport(manager, MODEM);
    g_dbus_interface_skeleton_unexport(G_DBUS_INTERFACE_SKELETON(sms));

    /* Reuse the SMS path and return it from the new modem's startup List. */
    g_autoptr(FakeMmObjectSkeleton) replacement = fake_mm_object_skeleton_new(MM_ROOT "/Modem/1");
    g_object_unref(messaging);
    messaging = fake_mm_modem_messaging_skeleton_new();
    g_signal_connect(messaging, "handle-list", G_CALLBACK(listed), NULL);
    g_signal_connect(messaging, "handle-delete", G_CALLBACK(deleted), sms);
    fake_mm_object_skeleton_set_modem_messaging(replacement, messaging);
    mm_sms(messaging, sms, MM_SMS_RECEIVED, "交換後の一覧");
    g_dbus_object_manager_server_export(manager, G_DBUS_OBJECT_SKELETON(replacement));
    wait_deletes(3);

    mm_sms(messaging, sms, MM_SMS_RECEIVED, "交換後の通知");
    fake_mm_modem_messaging_emit_added(messaging, SMS_PATH, TRUE);
    wait_deletes(4);
    wait_count(4);

    stop_daemon(daemon);

    /* A Data-only message is deleted without adding an empty text record. */
    daemon = g_subprocess_new(G_SUBPROCESS_FLAGS_STDERR_PIPE, NULL, program, "--session-bus", NULL);
    g_assert_nonnull(daemon);
    wait_daemon(TRUE);
    mm_sms(messaging, sms, MM_SMS_RECEIVED, "");
    const guint8 payload[] = { 0, 1, 2 };
    fake_mm_sms_set_data(sms, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
        payload, G_N_ELEMENTS(payload), sizeof payload[0]));
    fake_mm_modem_messaging_emit_added(messaging, SMS_PATH, TRUE);
    wait_deletes(5);
    wait_count(4);
    g_subprocess_send_signal(daemon, SIGTERM);
    g_autofree char *log = NULL;
    g_assert_true(g_subprocess_communicate_utf8(daemon, NULL, NULL, NULL, &log, NULL));
    g_assert_true(g_subprocess_get_successful(daemon));
    g_assert_cmpstr(log, ==, "Deleted non-text SMS 1 (3 bytes)\n");
    g_assert_null(strstr(log, fake_mm_sms_get_number(sms)));
    g_object_unref(daemon);
    wait_daemon(FALSE);

    daemon = start_daemon(program);
    guint sub = g_dbus_connection_signal_subscribe(bus, MESSAGES, MESSAGES, NULL, MESSAGES_PATH,
        NULL, G_DBUS_SIGNAL_FLAGS_NONE, store_signal, NULL, NULL);
    g_autofree char *marker = g_build_filename(dir, "no-space", NULL);
    g_assert_true(g_file_set_contents(marker, "", 0, NULL));
    mm_sms(messaging, sms, MM_SMS_RECEIVED, "保存失敗");
    fake_mm_modem_messaging_emit_added(messaging, SMS_PATH, TRUE);
    gint64 until = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (!failures && g_get_monotonic_time() < until) spin();
    g_assert_cmpuint(failures, ==, 1);
    g_assert_true(has_daemon());
    g_assert_cmpuint(calls, ==, 5);
    g_assert_nonnull(g_dbus_interface_skeleton_get_object_path(G_DBUS_INTERFACE_SKELETON(sms)));
    g_autoptr(GVariant) failing = request("StoreState", NULL);
    g_assert_cmpstr(g_variant_get_string(g_variant_get_child_value(failing, 0), NULL), ==, "no-space");
    g_assert_cmpint(g_unlink(marker), ==, 0);
    wait_count(5);
    wait_deletes(6);
    spin();
    g_assert_cmpuint(recoveries, ==, 1);
    g_assert_cmpuint(stored, ==, 1);
    g_autoptr(GVariant) working = request("StoreState", NULL);
    g_assert_cmpstr(g_variant_get_string(g_variant_get_child_value(working, 0), NULL), ==, "");
    g_dbus_connection_signal_unsubscribe(bus, sub);

    g_autoptr(GVariant) reply = request("ListUnnotified", NULL);
    g_autoptr(GVariant) rows = g_variant_get_child_value(reply, 0);
    g_assert_cmpuint(g_variant_n_children(rows), ==, 5);
    const char *id, *number, *text;
    g_variant_get_child(rows, 0, "(&s&s&s)", &id, &number, &text);
    g_assert_cmpstr(text, ==, "前後");
    const char *ids[] = { id, NULL };
    g_autoptr(GVariant) ack = request("MarkNotified", g_variant_new("(^as)", ids));
    stop_daemon(daemon);
    daemon = start_daemon(program);
    g_autoptr(GVariant) again = request("ListUnnotified", NULL);
    g_autoptr(GVariant) remaining = g_variant_get_child_value(again, 0);
    g_assert_cmpuint(g_variant_n_children(remaining), ==, 4);
    stop_daemon(daemon);
    g_object_unref(sms);
    g_object_unref(messaging);
}
static void cleanup(const char *dir)
{
    g_autoptr(GDir) d=g_dir_open(dir,0,NULL);const char *name;
    while((name=g_dir_read_name(d))){g_autofree char *p=g_build_filename(dir,name,NULL);g_unlink(p);}
    g_rmdir(dir);
}
int main(int argc,char **argv)
{
    setlocale(LC_ALL, "");
    gboolean is_demo=argc==2 && g_str_equal(argv[1],"--demo");
    gboolean mm=argc==3 && g_str_equal(argv[2],"--mm");g_assert_true(mm || argc==2);
    if (mm) g_setenv("BANANUI_MODEM_BACKEND","mm",TRUE);
    else g_unsetenv("BANANUI_MODEM_BACKEND");
    GError *error=NULL;bus=g_bus_get_sync(G_BUS_TYPE_SESSION,NULL,&error);g_assert_no_error(error);
    if(mm){
        g_autofree char *dir=g_dir_make_tmp("sms-mm-bus-XXXXXX",NULL);
        g_setenv("BANANUI_SMS_DIR",dir,TRUE);
        test_mm(argv[1],dir);cleanup(dir);return 0;
    }
    g_autoptr(GDBusNodeInfo) info=g_dbus_node_info_new_for_xml(xml,&error);g_assert_no_error(error);
    g_assert_cmpuint(g_dbus_connection_register_object(bus,ROOT,info->interfaces[0],&vtable,NULL,NULL,&error),>,0);g_assert_no_error(error);
    g_assert_cmpuint(g_dbus_connection_register_object(bus,PATH,info->interfaces[1],&vtable,NULL,NULL,&error),>,0);g_assert_no_error(error);own(TRUE);
    if(is_demo){demo();loop=g_main_loop_new(NULL,FALSE);g_unix_signal_add(SIGTERM,stop,NULL);g_main_loop_run(loop);return 0;}
    g_autofree char *dir=g_dir_make_tmp("sms-bus-XXXXXX",NULL);g_setenv("BANANUI_SMS_DIR",dir,TRUE);
    GSubprocess *daemon=start_daemon(argv[1]);
    emit("MessageReceived",g_variant_new("(sss(qyy))","090-0000-0001","後","2026-11-15 09:30:01+09:00",42,2,2));
    emit("MessageReceived",g_variant_new("(sss(qyy))","090-0000-0001","前","2026-11-15 09:30:00+09:00",42,2,1));
    emit("MessageReceived",g_variant_new("(sss(qyy))","090-0000-0001","前","2026-11-15 09:30:00+09:00",42,2,1));
    g_dbus_connection_call(bus,SERVICE,PATH,SLOT,"SendMessage",g_variant_new("(ss)","090-0000-0002","日本語の試験"),G_VARIANT_TYPE("(s)"),G_DBUS_CALL_FLAGS_NONE,10000,NULL,reply,NULL);
    wait_count(2);gint64 until=g_get_monotonic_time()+60*G_TIME_SPAN_SECOND;
    for(;;){g_autoptr(GKeyFile) f=sms_load(NULL);g_autofree char *status=g_key_file_get_string(f,"fake-1","status",NULL);if(reply_done && g_strcmp0(status,"failed")==0)break;g_assert_cmpint(g_get_monotonic_time(),<,until);spin();}
    g_assert_cmpuint(calls,==,1);
    emit("MessageSending",g_variant_new("(sss)","pending","090-0000-0003","未確定"));wait_count(3);
    own(FALSE);
    for(;;){g_autoptr(GKeyFile) f=sms_load(NULL);g_autofree char *status=g_key_file_get_string(f,"pending","status",NULL);if(g_strcmp0(status,"unknown")==0)break;g_assert_cmpint(g_get_monotonic_time(),<,until);spin();}
    own(TRUE);emit("MessageReceived",g_variant_new("(sss(qyy))","090-0000-0001","復帰後","2026-11-15 10:30:00+09:00",0,0,0));wait_count(4);
    stop_daemon(daemon);daemon=start_daemon(argv[1]);g_autoptr(GPtrArray) list=messages();g_assert_cmpuint(list->len,==,4);stop_daemon(daemon);
    cleanup(dir);
    g_print("私有D-Bus：受信連結・重複抑止・送信失敗・切断復帰・保存継続を確認しました\n");return 0;
}
