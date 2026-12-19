/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#define LIBFEEDBACK_USE_UNSTABLE_API
#include <libfeedback.h>
#include "shell.h"
#include "homescreen.h"
#include "touchpad.h"
#include "sysd_client.h"

/* udev's input_id builtin tags touchpads with ID_INPUT_TOUCHPAD; read its database
 * entry for the event node, so that no device name has to be known here. */
static gboolean is_touchpad(const char *entry)
{
	g_autofree char *dev_path = g_strdup_printf("/sys/class/input/%s/dev", entry);
	g_autofree char *dev = NULL, *db_path = NULL, *db = NULL;
	if (!g_file_get_contents(dev_path, &dev, NULL, NULL)) return FALSE;
	db_path = g_strdup_printf("/run/udev/data/c%s", g_strstrip(dev));
	if (!g_file_get_contents(db_path, &db, NULL, NULL)) return FALSE;
	return g_str_has_prefix(db, "E:ID_INPUT_TOUCHPAD=1\n") ||
		strstr(db, "\nE:ID_INPUT_TOUCHPAD=1\n") != NULL;
}

/* A sysfs attribute takes a plain write; g_file_set_contents would make a temp file. */
static gboolean write_uevent(const char *path, const char *action)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0) return FALSE;
	gboolean ok = write(fd, action, strlen(action)) == (ssize_t)strlen(action);
	int saved = errno;
	close(fd);
	errno = saved;
	return ok;
}

/* Replay the device's removal and addition, so that udev reapplies its rules and the
 * compositor's libinput drops or picks up the device. */
static gboolean touchpad_replug(void)
{
	g_autoptr(GDir) dir = g_dir_open("/sys/class/input", 0, NULL);
	const char *entry;
	gboolean found = FALSE;
	if (!dir) return FALSE;
	while ((entry = g_dir_read_name(dir))) {
		if (!g_str_has_prefix(entry, "event")) continue;
		if (!is_touchpad(entry)) continue;
		g_autofree char *uevent = g_strdup_printf("/sys/class/input/%s/uevent", entry);
		if (!write_uevent(uevent, "remove") || !write_uevent(uevent, "add")) {
			g_warning("touchpad: %s: %s", uevent, g_strerror(errno));
			continue;
		}
		found = TRUE;
	}
	return found;
}

static void touchpad_report(const char *text)
{
	BshShell *shell = bsh_shell_get_default();
	g_message("touchpad: %s", text);
	if (shell && shell->homescreen) homescreen_toast(shell->homescreen, text);
	/* A short buzz, so that the change is felt inside apps too. */
	g_autoptr(LfbEvent) fb = lfb_event_new("screen-capture");
	lfb_event_trigger_feedback_async(fb, NULL, NULL, NULL);
}

static gboolean toggling;

static void touchpad_done(GObject *source, GAsyncResult *result, gpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autofree char *reply = bsh_sysd_finish(result, &error);
	const char *text;
	toggling = FALSE;
	if (!g_strcmp0(reply, "ok"))
		text = GPOINTER_TO_INT(data) ? "タッチ操作をオフにしました" : "タッチ操作をオンにしました";
	else if (!g_strcmp0(reply, "error touchpad-device"))
		text = "タッチセンサーが見つかりません";
	else {
		g_warning("touchpad: %s", error ? error->message : reply);
		text = "タッチ操作を切り替えられませんでした";
	}
	touchpad_report(text);
}

void bsh_touchpad_toggle(void)
{
	gboolean off = !g_file_test(TOUCHPAD_OFF_FLAG, G_FILE_TEST_EXISTS);
	if (geteuid() != 0) {
		if (toggling) return;
		toggling = TRUE;
		bsh_sysd_request(off ? "touchpad 1" : "touchpad 0", 500, NULL,
			touchpad_done, GINT_TO_POINTER(off));
		return;
	}
	const char *text;
	if (off ? !g_file_set_contents(TOUCHPAD_OFF_FLAG, "", 0, NULL)
		: unlink(TOUCHPAD_OFF_FLAG) < 0 && errno != ENOENT)
		text = "タッチ操作を切り替えられませんでした";
	else if (!touchpad_replug())
		text = "タッチセンサーが見つかりません";
	else
		text = off ? "タッチ操作をオフにしました" : "タッチ操作をオンにしました";
	touchpad_report(text);
}
