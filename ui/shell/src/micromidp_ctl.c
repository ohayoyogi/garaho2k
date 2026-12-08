/*
 * This file is part of bananui-shell.
 */
#define G_LOG_DOMAIN "bsh-micromidp-ctl"

#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib-unix.h>
#include "micromidp_ctl.h"

#define STOP_TIMEOUT_MS 1500	/* waiting for "input off" */
#define PAUSE_TIMEOUT_MS 4000	/* waiting for "pause done" (micromidp itself gives up at 3 s) */
#define EXIT_TIMEOUT_MS 7000	/* micromidp reports exit no-response at 5 s */
#define KILL_TIMEOUT_MS 3000

enum mm_phase { MM_IDLE, MM_STOPPING, MM_DIALOG, MM_PAUSING, MM_SUSPENDED, MM_EXITING };

static struct {
	bool enabled, inited;
	int notify_fd;
	GString *line;
	pid_t pid;		/* 0: no instance known */
	enum mm_phase phase;
	guint timer;
	void (*cb)(gpointer);
	gpointer cb_data;
	bool term_sent;
} mm = { .notify_fd = -1 };

static char *mm_path(const char *name)
{
	return g_build_filename(g_get_user_runtime_dir(), name, NULL);
}

static bool mm_alive(void)
{
	if (mm.pid > 0 && kill(mm.pid, 0) == 0)
		return true;
	if (mm.pid > 0)
		g_debug("micromidp %d is gone", (int)mm.pid);
	mm.pid = 0;
	mm.phase = MM_IDLE;
	return false;
}

static void mm_clear_timer(void)
{
	if (mm.timer) g_source_remove(mm.timer);
	mm.timer = 0;
}

/* One batch of commands, one line each, written in a single write(). */
static bool mm_send(const char *commands)
{
	g_autofree char *path = mm_path("micromidp.ctl");
	struct stat st;
	int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
	bool ok = false;

	if (fd >= 0 && (fstat(fd, &st) < 0 || !S_ISFIFO(st.st_mode))) {
		close(fd);
		fd = -1;
		errno = EINVAL;
	}
	if (fd >= 0) {
		ok = write(fd, commands, strlen(commands)) == (ssize_t)strlen(commands);
		close(fd);
	}
	if (!ok)
		g_warning("Cannot write to micromidp control FIFO: %s", g_strerror(errno));
	return ok;
}

static gboolean mm_stop_ready(gpointer data);
static gboolean mm_suspend_done(gpointer data);

/* "input off" was answered (or never was): the MIDlet holds no keys. Freeze it and
 * take its picture off the update path; the caller draws the dialog. */
static void mm_stopped(void)
{
	mm_clear_timer();
	mm_send("freeze\ndisplay off\n");
	mm.phase = MM_DIALOG;
	if (mm.cb) {
		void (*cb)(gpointer) = mm.cb;
		mm.cb = NULL;
		cb(mm.cb_data);
	}
}

static gboolean mm_stop_ready(gpointer data)
{
	mm.timer = 0;
	g_warning("micromidp did not answer input off; going on");
	mm_stopped();
	return G_SOURCE_REMOVE;
}

static void mm_paused(void)
{
	mm_clear_timer();
	/* Also after no-response: a frozen MIDlet is what a suspended one is. */
	mm_send("freeze\n");
	mm.phase = MM_SUSPENDED;
	if (mm.cb) {
		void (*cb)(gpointer) = mm.cb;
		mm.cb = NULL;
		cb(mm.cb_data);
	}
}

static gboolean mm_suspend_done(gpointer data)
{
	mm.timer = 0;
	g_warning("micromidp did not answer pause; freezing anyway");
	mm_paused();
	return G_SOURCE_REMOVE;
}

static gboolean mm_kill_timeout(gpointer data)
{
	mm.timer = 0;
	if (!mm_alive())
		return G_SOURCE_REMOVE;
	if (!mm.term_sent) {
		g_warning("micromidp did not exit; sending SIGTERM");
		kill(mm.pid, SIGTERM);
		mm.term_sent = true;
		mm.timer = g_timeout_add(KILL_TIMEOUT_MS, mm_kill_timeout, NULL);
	} else {
		g_warning("micromidp ignored SIGTERM; sending SIGKILL");
		kill(mm.pid, SIGKILL);
		mm.pid = 0;
		mm.phase = MM_IDLE;
	}
	return G_SOURCE_REMOVE;
}

static void mm_notice(const char *msg)
{
	g_debug("micromidp: %s", msg);
	if (g_str_has_prefix(msg, "hello ")) {
		const char *p = strstr(msg, "pid=");
		mm.pid = p ? atoi(p + 4) : 0;
		mm.phase = MM_IDLE;
		mm.term_sent = false;
	} else if (g_str_has_prefix(msg, "bye ")) {
		mm_clear_timer();
		mm.pid = 0;
		mm.phase = MM_IDLE;
	} else if (g_str_has_prefix(msg, "input off")) {
		if (mm.phase == MM_STOPPING) mm_stopped();
	} else if (g_str_has_prefix(msg, "pause done") ||
		   g_str_has_prefix(msg, "pause no-response") ||
		   g_str_has_prefix(msg, "pause rejected")) {
		if (mm.phase == MM_PAUSING) mm_paused();
	} else if (g_str_has_prefix(msg, "exit no-response")) {
		if (mm.phase == MM_EXITING) {
			mm_clear_timer();
			mm_kill_timeout(NULL);
		}
	}
}

static gboolean mm_notify_readable(gint fd, GIOCondition cond, gpointer data)
{
	char buf[1024];
	ssize_t n = read(fd, buf, sizeof(buf));
	if (n <= 0)
		return G_SOURCE_CONTINUE;	/* O_RDWR: never a real EOF */
	for (ssize_t i = 0; i < n; i++) {
		if (buf[i] != '\n') {
			if (mm.line->len < 4096) g_string_append_c(mm.line, buf[i]);
			continue;
		}
		/* Only "[ldev] " lines are notifications; the rest is VM and MIDlet output. */
		if (g_str_has_prefix(mm.line->str, "[ldev] "))
			mm_notice(mm.line->str + 7);
		g_string_truncate(mm.line, 0);
	}
	return G_SOURCE_CONTINUE;
}

static void mm_load_config(void)
{
	g_autofree char *user = g_build_filename(g_get_user_config_dir(), "bananui", "shell.ini", NULL);
	const char *paths[] = { user, "/etc/bananui/shell.ini" };
	g_autoptr(GKeyFile) file = g_key_file_new();
	for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
		if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, NULL)) continue;
		mm.enabled = g_key_file_get_boolean(file, "power", "micromidp-dialog", NULL);
		break;
	}
}

void mmctl_init(void)
{
	g_autofree char *path = NULL;
	if (mm.inited) return;
	mm.inited = true;
	mm_load_config();
	if (!mm.enabled) return;
	mm.line = g_string_new(NULL);
	/* Both FIFOs belong to the session. micromidp-launch reads the existence of the
	 * notification FIFO as "the shell is listening". */
	path = mm_path("micromidp.ctl");
	if (mkfifo(path, 0600) != 0 && errno != EEXIST)
		g_warning("mkfifo %s: %s", path, g_strerror(errno));
	g_free(path);
	path = mm_path("micromidp.notify");
	if (mkfifo(path, 0600) != 0 && errno != EEXIST)
		g_warning("mkfifo %s: %s", path, g_strerror(errno));
	/* Read-write, so micromidp coming and going is never end of input. */
	mm.notify_fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
	if (mm.notify_fd < 0) {
		g_warning("open %s: %s; micromidp dialog disabled", path, g_strerror(errno));
		mm.enabled = false;
		return;
	}
	g_unix_fd_add(mm.notify_fd, G_IO_IN, mm_notify_readable, NULL);
	g_message("micromidp end-key dialog enabled");
}

gboolean mmctl_enabled(void)
{
	return mm.enabled;
}

gboolean mmctl_dialog_available(void)
{
	return mm.enabled && mm_alive() && mm.phase == MM_IDLE;
}

gboolean mmctl_is_suspended(void)
{
	return mm.enabled && mm_alive() && mm.phase == MM_SUSPENDED;
}

void mmctl_dialog_start(void (*ready)(gpointer), gpointer data)
{
	mm.cb = ready;
	mm.cb_data = data;
	mm.phase = MM_STOPPING;
	/* input off first: freezing before the releases are processed would leave keys held. */
	if (!mm_send("input off\n")) {
		mm_stopped();
		return;
	}
	mm.timer = g_timeout_add(STOP_TIMEOUT_MS, mm_stop_ready, NULL);
}

void mmctl_dialog_cancel(void)
{
	mm_clear_timer();
	mm.cb = NULL;
	if (mm.phase == MM_STOPPING || mm.phase == MM_DIALOG) {
		mm_send("thaw\ndisplay on\ninput on\n");
		mm.phase = MM_IDLE;
	}
}

void mmctl_dialog_exit(void)
{
	mm_clear_timer();
	mm.cb = NULL;
	/* exit thaws a frozen micromidp itself. */
	mm_send("exit\n");
	mm.phase = MM_EXITING;
	mm.term_sent = false;
	mm.timer = g_timeout_add(EXIT_TIMEOUT_MS, mm_kill_timeout, NULL);
}

void mmctl_dialog_suspend(void (*done)(gpointer), gpointer data)
{
	mm_clear_timer();
	mm.cb = done;
	mm.cb_data = data;
	mm.phase = MM_PAUSING;
	/* thaw first: a frozen VM could not run pauseApp(). */
	if (!mm_send("thaw\npause\n")) {
		mm_paused();
		return;
	}
	mm.timer = g_timeout_add(PAUSE_TIMEOUT_MS, mm_suspend_done, NULL);
}

void mmctl_resume_if_suspended(void)
{
	if (!mmctl_is_suspended())
		return;
	mm_send("thaw\nresume\ndisplay on\ninput on\n");
	mm.phase = MM_IDLE;
}
