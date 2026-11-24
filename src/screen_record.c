/* SPDX-License-Identifier: GPL-3.0-or-later
 * Screen recording through wlr-screencopy (wf-recorder). H.264 in software: the phone's
 * Venus block only decodes. The frame rate is kept low enough for the CPU to follow while
 * a Flash game is running too.
 */
#include "screen_record.h"
#include "homescreen.h"
#include "shell.h"
#define LIBFEEDBACK_USE_UNSTABLE_API
#include <libfeedback.h>
#include <signal.h>
#include <sys/types.h>

static GPid recorder;
static char *recording_path;

static void feedback(const char *event)
{
	g_autoptr(LfbEvent) fb = lfb_event_new(event);
	lfb_event_trigger_feedback_async(fb, NULL, NULL, NULL);
}

static void say(const char *text)
{
	BshShell *shell = bsh_shell_get_default();
	if (shell && shell->homescreen && homescreen_is_active(shell->homescreen))
		homescreen_toast(shell->homescreen, text);
}

static void recorder_exited(GPid pid, gint status, gpointer data)
{
	g_spawn_close_pid(pid);
	if (pid != recorder) return;
	recorder = 0;
	g_autofree char *path = g_steal_pointer(&recording_path);
	if (path && g_file_test(path, G_FILE_TEST_EXISTS)) {
		g_message("Screen recording saved: %s", path);
		g_autofree char *base = g_path_get_basename(path);
		g_autofree char *text = g_strdup_printf("録画を保存しました（Videos/%s）", base);
		say(text);
	} else {
		g_warning("Screen recording failed (status %d)", status);
		say("録画できませんでした");
	}
	feedback("screen-capture");
}

gboolean bsh_screen_record_active(void)
{
	return recorder != 0;
}

void bsh_screen_record_toggle(void)
{
	if (recorder) {
		/* wf-recorder finishes the file on SIGINT. */
		kill(recorder, SIGINT);
		return;
	}
	g_autofree char *dir = g_build_filename(g_get_user_data_dir(), "bananui-utils", "files",
	                                        "Videos", NULL);
	g_mkdir_with_parents(dir, 0755);
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *name = g_date_time_format(now, "rec-%Y%m%d-%H%M%S.mp4");
	recording_path = g_build_filename(dir, name, NULL);
	const char *fps = g_getenv("BANANUI_RECORD_FPS");
	char *argv[] = { "wf-recorder", "-y", "-c", "libx264", "-x", "yuv420p",
		"-p", "preset=ultrafast", "-p", "tune=zerolatency", "-p", "crf=26",
		"-r", (char *)(fps && *fps ? fps : "15"), "-f", recording_path, NULL };
	g_autoptr(GError) error = NULL;
	if (!g_spawn_async(NULL, argv, NULL,
	                   G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
	                   G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDIN_FROM_DEV_NULL,
	                   NULL, NULL, &recorder, &error)) {
		g_warning("Cannot start wf-recorder: %s", error->message);
		g_clear_pointer(&recording_path, g_free);
		recorder = 0;
		say("録画を開始できませんでした");
		return;
	}
	g_child_watch_add(recorder, recorder_exited, NULL);
	g_message("Screen recording to %s", recording_path);
	feedback("screen-capture");
	say("録画を開始しました（もう一度押すと停止）");
}
