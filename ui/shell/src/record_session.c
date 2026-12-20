/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "record_session.h"
#include "sysd_client.h"
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#define SAVE_LIMIT_MS 15000
static RecordState state;
static gboolean closed, lid_unavailable, deferred, expired, root, reported, started;
static guint deadline, renew, watch;
static gint64 acquire_until;
static GPid child;
static int input = -1;
static GIOChannel *output;
static const char *reason, *result;
static gboolean success;

static void start_child(void);
static void stop(const char *why);

static gboolean wake_write(gboolean hold)
{
	const char *value = hold ? "bananui-record 15000000000" : "bananui-record";
	int fd = open(hold ? "/sys/power/wake_lock" : "/sys/power/wake_unlock",
	              O_WRONLY | O_CLOEXEC);
	if (fd < 0) return FALSE;
	ssize_t n = write(fd, value, strlen(value));
	close(fd);
	return n == (ssize_t)strlen(value);
}

static void release(void)
{
	g_clear_handle_id(&deadline, g_source_remove);
	g_clear_handle_id(&renew, g_source_remove);
	if (root) {
		if (!wake_write(FALSE)) g_warning("Cannot release recording wake lock");
	} else {
		bsh_sysd_hold(BSH_SYSD_RECORD, FALSE);
	}
}

static gboolean expire(gpointer data)
{
	deadline = 0;
	expired = TRUE;
	release();
	/* Keep the child watch and serialize starts until the writer actually exits. */
	if (input >= 0) {
		close(input);
		input = -1;
	}
	record_message("録画", "保存に時間がかかっています", !closed);
	return G_SOURCE_REMOVE;
}

static void limit_save(void)
{
	if (deadline || expired) return;
	deadline = g_timeout_add(SAVE_LIMIT_MS, expire, NULL);
	/* One final kernel timeout covers the remaining save window even if the
	 * shell dies. Further renewals would extend it beyond that window. */
	if (root) {
		g_clear_handle_id(&renew, g_source_remove);
		if (!wake_write(TRUE)) g_warning("Cannot renew recording wake lock");
	}
}

static void finish(void)
{
	if (!expired) release();
	record_mark(IDLE);
	state = IDLE;
	if (deferred && !closed) {
		deferred = FALSE;
		g_idle_add(bsh_screen_record_recover, NULL);
	}
}

static void saving(const char *why)
{
	if (state == SAVING) return;
	reason = why;
	state = SAVING;
	record_mark(state);
	limit_save();
}

static void stop(const char *why)
{
	if (state != PREPARING && state != RECORDING) return;
	if (!child) {
		finish();
		record_message(why, "録画を中止しました", !closed);
		return;
	}
	saving(why);
	if (kill(child, SIGINT) < 0 && input >= 0) {
		close(input);
		input = -1;
	}
}

static void status_line(const char *line)
{
	if (state != RECOVERING && !strcmp(line, "recording")) {
		started = TRUE;
		if (state == PREPARING) {
			state = RECORDING;
			record_mark(state);
		}
		return;
	}
	if (state != RECOVERING && g_str_has_prefix(line, "saving ")) {
		const char *why = line + 7;
		saving(!strcmp(why, "space") ? "空き不足で停止" :
		       !strcmp(why, "user") ? "録画を停止" :
		       !strcmp(why, "limit") ? "30分で停止" : "録画が中断しました");
		return;
	}
	if (g_str_has_prefix(line, "saved ")) {
		result = "録画を保存しました";
		success = TRUE;
	} else if (g_str_has_prefix(line, "video-only ")) {
		result = "映像のみ保存しました";
		success = TRUE;
	} else if (g_str_has_prefix(line, "kept ")) {
		result = g_str_has_suffix(line, " space") ? "空き不足で保存を保留" :
		         g_str_has_suffix(line, " timeout") ? "時間切れで保存を保留" :
		         "保存を保留しました";
		success = FALSE;
	} else if (g_str_has_prefix(line, "failed ")) {
		result = !strcmp(line, "failed space") ? "空き容量が足りません" :
		         "録画できませんでした";
		success = FALSE;
	} else return;
	if (state == RECOVERING) {
		record_message("録画の復旧", result, !closed);
		reported = TRUE;
	}
}

static gboolean read_status(GIOChannel *io, GIOCondition condition, gpointer data)
{
	for (;;) {
		g_autofree char *line = NULL;
		GIOStatus status = g_io_channel_read_line(io, &line, NULL, NULL, NULL);
		if (status == G_IO_STATUS_AGAIN) return G_SOURCE_CONTINUE;
		if (status != G_IO_STATUS_NORMAL) {
			watch = 0;
			return G_SOURCE_REMOVE;
		}
		g_strchomp(line);
		status_line(line);
	}
}

static void exited(GPid pid, gint status, gpointer data)
{
	/* SIGCHLD may be dispatched before the last readable line. Never wait for
	 * EOF here: a grandchild could still have a copy of the write end. */
	g_clear_handle_id(&watch, g_source_remove);
	read_status(output, 0, NULL);
	g_clear_pointer(&output, g_io_channel_unref);
	if (input >= 0) close(input);
	input = -1;
	child = 0;
	g_spawn_close_pid(pid);
	gboolean ok = g_spawn_check_wait_status(status, NULL);
	if (state == RECOVERING) {
		if (!ok && !reported) record_message("録画", "復旧できませんでした", !closed);
	} else {
		/* Once recording has started, a recorder that died without a result
		 * leaves its .part directory for the next recovery. */
		if (!result) result = started ? "保存を保留しました" : "録画できませんでした";
		else if (success && !ok) result = "録画できませんでした";
		record_message(reason ? reason : "録画", result, !closed);
	}
	finish();
}

static void start_child(void)
{
	g_autofree char *dir = g_build_filename(g_get_user_data_dir(), "bananui-utils",
	                                       "files", "Videos", NULL);
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *name = g_date_time_format(now, "rec-%Y%m%d-%H%M%S");
	g_autofree char *path = g_strdup_printf("%s/%s.mp4", dir, name);
	g_autofree char *part = g_strdup_printf("%s/%s.part", dir, name);
	const char *fps = g_getenv("BANANUI_RECORD_FPS");
	gboolean recover = state == RECOVERING;
	char *argv[] = { BSH_LIBEXECDIR "/bananui-screen-record",
	                 recover ? "--recover" : path,
	                 recover ? dir : (char *)(fps && *fps ? fps : "15"), NULL };
	int fd;
	if (g_mkdir_with_parents(dir, 0755) < 0 ||
	    (!recover && (!access(path, F_OK) || !access(part, F_OK))) ||
	    !g_spawn_async_with_pipes(NULL, argv, NULL,
	                              G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_CLOEXEC_PIPES,
	                              NULL, NULL, &child, &input, &fd, NULL, NULL)) {
		finish();
		record_message("録画", recover ? "復旧できませんでした" : "録画を開始できません", !closed);
		return;
	}
	output = g_io_channel_unix_new(fd);
	g_io_channel_set_close_on_unref(output, TRUE);
	g_io_channel_set_encoding(output, NULL, NULL);
	g_io_channel_set_flags(output, G_IO_FLAG_NONBLOCK, NULL);
	watch = g_io_add_watch(output, G_IO_IN | G_IO_HUP | G_IO_ERR, read_status, NULL);
	g_child_watch_add(child, exited, NULL);
}

static gboolean check_lock(gpointer data)
{
	gboolean held = root ? wake_write(TRUE) : bsh_sysd_held(BSH_SYSD_RECORD);
	if (child) {
		if (!held) stop("録画が中断しました");
		return G_SOURCE_CONTINUE;
	}
	if (!held && !root && g_get_monotonic_time() < acquire_until)
		return G_SOURCE_CONTINUE;
	renew = 0;
	if (!held) {
		finish();
		record_message("録画", "電源制御ができません", !closed);
	} else {
		renew = g_timeout_add(root ? 5000 : 500, check_lock, NULL);
		start_child();
	}
	return G_SOURCE_REMOVE;
}

static void begin(RecordState next)
{
	state = next;
	expired = reported = success = started = FALSE;
	reason = result = NULL;
	root = geteuid() == 0;
	if (root) {
		check_lock(NULL);
	} else {
		acquire_until = g_get_monotonic_time() + 3 * G_USEC_PER_SEC;
		bsh_sysd_hold(BSH_SYSD_RECORD, TRUE);
		renew = g_timeout_add(50, check_lock, NULL);
	}
}

gboolean bsh_screen_record_active(void)
{
	return state != IDLE && !expired;
}

gboolean bsh_screen_record_keep_lit(void)
{
	return !closed && (state == PREPARING || state == RECORDING);
}

void bsh_screen_record_toggle(void)
{
	if (state == SAVING || state == RECOVERING)
		record_message("録画", state == SAVING ? "保存中です" : "復旧中です", !closed);
	else if (lid_unavailable)
		record_message("録画", "開閉を確認できません", !closed);
	else if (closed)
		record_message("録画", "開いてから録画してください", FALSE);
	else if (state != IDLE)
		stop("録画を停止");
	else
		begin(PREPARING);
}

void bsh_screen_record_lid_unavailable(void)
{
	lid_unavailable = TRUE;
	if (state == RECOVERING) limit_save();
	else stop("開閉を確認できません");
}

void bsh_screen_record_lid(gboolean value)
{
	lid_unavailable = FALSE;
	closed = value;
	if (closed) {
		if (state == RECOVERING) limit_save();
		else stop("閉じたため停止");
	} else if (deferred && state == IDLE) {
		g_idle_add(bsh_screen_record_recover, NULL);
		deferred = FALSE;
	}
}

gboolean bsh_screen_record_recover(gpointer data)
{
	deferred = closed || state != IDLE;
	if (!deferred) {
		begin(RECOVERING);
		if (lid_unavailable && state == RECOVERING) limit_save();
	}
	return G_SOURCE_REMOVE;
}
