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
#include "layerwindow.h"
#include <pango/pangocairo.h>
#include <signal.h>
#include <sys/types.h>

static GPid recorder;
static char *recording_path;
/* A small "● REC" mark over everything, top right, while recording: it shows in the
 * video too, which tells the viewer it is a recording. */
static bWindow *mark;

static int mark_render(void *param, void *data)
{
	bWindow *wnd = mark;
	if (!wnd) return 1;
	cairo_t *cr = wnd->renderer;
	cairo_set_source_rgba(cr, 0, 0, 0, .55);
	cairo_rectangle(cr, 0, 0, wnd->width, wnd->height);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, .9, .1, .1);
	cairo_arc(cr, 8, wnd->height / 2., 4, 0, 2 * G_PI);
	cairo_fill(cr);
	g_autoptr(PangoLayout) layout = pango_cairo_create_layout(cr);
	PangoFontDescription *font = pango_font_description_from_string("Sans Bold 8");
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_text(layout, "REC", -1);
	int w, h;
	pango_layout_get_pixel_size(layout, &w, &h);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_move_to(cr, 15, (wnd->height - h) / 2.);
	pango_cairo_show_layout(cr, layout);
	return 1;
}

static void mark_show(gboolean show)
{
	if (!show) {
		g_clear_pointer(&mark, bDestroyWindow);
		return;
	}
	if (mark) return;
	mark = bCreateLayerWindow("bananui recording", NULL, 38, 14,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 32, 0, 0, 2,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, -1, 0);
	if (!mark) return;
	bRegisterEventHandler(&mark->redraw, mark_render, NULL);
	bRequestFrame(mark);
}

/* The compositor stacks layer surfaces of one layer in the order they were made. The
 * homescreen is made again each time it shows (after an app, say), and it covered the
 * mark: make the mark again, on top, after any window as tall as the screen. */
static guint raise_id;

static gboolean raise_mark(gpointer data)
{
	raise_id = 0;
	if (mark) {
		mark_show(FALSE);
		mark_show(TRUE);
	}
	return G_SOURCE_REMOVE;
}

static void layer_created(const char *namespace, int layer, int height)
{
	if (!mark || raise_id || height != 0 || layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
	    g_strcmp0(namespace, "bananui recording") == 0)
		return;
	raise_id = g_idle_add(raise_mark, NULL);
}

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
	g_clear_handle_id(&raise_id, g_source_remove);
	mark_show(FALSE);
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
	if (!fps || !*fps) fps = "15";
	/* The helper adds the sound the phone plays when the ALSA loopback is set up; it
	 * stops on SIGINT like wf-recorder. Without it, plain wf-recorder. */
	g_autofree char *helper = g_build_filename(BSH_LIBEXECDIR, "bananui-screen-record", NULL);
	char *helper_argv[] = { helper, recording_path, (char *)fps, NULL };
	char *wf_argv[] = { "wf-recorder", "-y", "-c", "libx264", "-x", "yuv420p",
		"-p", "preset=ultrafast", "-p", "tune=zerolatency", "-p", "crf=26",
		"-r", (char *)fps, "-f", recording_path, NULL };
	char **argv = g_file_test(helper, G_FILE_TEST_IS_EXECUTABLE) ? helper_argv : wf_argv;
	g_autoptr(GError) error = NULL;
	if (!g_spawn_async(NULL, argv, NULL,
	                   G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
	                   G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDIN_FROM_DEV_NULL,
	                   NULL, NULL, &recorder, &error)) {
		g_warning("Cannot start %s: %s", argv[0], error->message);
		g_clear_pointer(&recording_path, g_free);
		recorder = 0;
		say("録画を開始できませんでした");
		return;
	}
	g_child_watch_add(recorder, recorder_exited, NULL);
	bLayerSetCreatedHook(layer_created);
	mark_show(TRUE);
	g_message("Screen recording to %s", recording_path);
	feedback("screen-capture");
	say("録画を開始しました（もう一度押すと停止）");
}
