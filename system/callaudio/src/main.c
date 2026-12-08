/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "service.h"
#include "alsa.h"
#include <glib-unix.h>
#include <locale.h>
#include <signal.h>

static GMainLoop *loop;
static gboolean failed;
static Service *service;
static gboolean stop(gpointer data)
{
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}
static gboolean fail(gpointer data)
{
    failed = TRUE;
    return stop(NULL);
}
static gboolean lost(gpointer data) { return service_audio_lost(service); }
static void closed(GDBusConnection *bus, gboolean remote, GError *error, gpointer data)
{
    g_printerr("D-Busとの接続が終了しました\n");
    fail(NULL);
}
int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    gboolean session = FALSE, help = FALSE;
    g_autofree char *card = NULL, *pcm = NULL;
    GOptionEntry options[] = {
        { "help", 'h', 0, G_OPTION_ARG_NONE, &help, "使い方を表示", NULL },
        { "session-bus", 0, 0, G_OPTION_ARG_NONE, &session, "検証用のセッションバスを使う", NULL },
        { "card", 0, 0, G_OPTION_ARG_STRING, &card, "ALSA制御カード（既定：hw:0）", "カード" },
        { "pcm", 0, 0, G_OPTION_ARG_STRING, &pcm, "VoLTE PCM（既定：hw:0,2）", "PCM" },
        { NULL }
    };
    g_autoptr(GOptionContext) options_context = g_option_context_new("— 通話音声サービス");
    g_option_context_set_help_enabled(options_context, FALSE);
    g_option_context_add_main_entries(options_context, options, NULL);
    g_autoptr(GError) error = NULL;
    if (!g_option_context_parse(options_context, &argc, &argv, &error) || argc != 1) {
        g_printerr("起動引数を確認してください：%s\n", error ? error->message : "余分な引数があります");
        return 1;
    }
    if (help) {
        g_print("使い方：kyf31-callaudio [オプション]\n"
                "VoLTE通話音声サービス（通常はrootで起動）\n\n"
                "  -h, --help        使い方を表示\n"
                "  --session-bus     検証用のセッションバスを使う\n"
                "  --card カード     ALSA制御カード（既定：hw:0）\n"
                "  --pcm PCM         VoLTE PCM（既定：hw:0,2）\n");
        return 0;
    }
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(session ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!bus) { g_printerr("D-Busに接続できません：%s\n", error->message); return 1; }
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    loop = g_main_loop_new(NULL, FALSE);
    AudioBackend *backend = alsa_backend_new(card ? card : "hw:0", pcm ? pcm : "hw:0,2", lost, NULL);
    service = service_new(bus, backend, fail, NULL, &error);
    if (!service) {
        g_printerr("通話音声サービスを開始できません：%s\n", error->message);
        alsa_backend_free(backend);
        g_main_loop_unref(loop);
        return 1;
    }
    g_signal_connect(bus, "closed", G_CALLBACK(closed), NULL);
    guint term = g_unix_signal_add(SIGTERM, stop, NULL);
    guint interrupt = g_unix_signal_add(SIGINT, stop, NULL);
    g_main_loop_run(loop);
    /* Signal sources may already have removed themselves. */
    GSource *source = g_main_context_find_source_by_id(NULL, term);
    if (source) g_source_destroy(source);
    source = g_main_context_find_source_by_id(NULL, interrupt);
    if (source) g_source_destroy(source);
    service_free(service);
    service = NULL;
    alsa_backend_free(backend);
    g_main_loop_unref(loop);
    return failed ? 1 : 0;
}
