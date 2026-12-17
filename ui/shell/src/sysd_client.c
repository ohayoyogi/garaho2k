/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <glib-unix.h>

#include "../../../system/sysd/client.h"
#include "sysd_client.h"

static const char *const lock_requests[][2] = {
	[BSH_SYSD_CALL] = { "wakelock call off", "wakelock call on" },
	[BSH_SYSD_LOW_BATTERY] = { "wakelock low-battery off", "wakelock low-battery on" },
	[BSH_SYSD_RECORD] = { "wakelock record off", "wakelock record on" },
};
static guint wanted, sent, pending, lock_watch, lock_timeout, retry;
static int lock_fd = -1;
static gboolean lock_warned;

static void lock_disconnect(void)
{
	g_clear_handle_id(&lock_watch, g_source_remove);
	g_clear_handle_id(&lock_timeout, g_source_remove);
	if (lock_fd >= 0) close(lock_fd);
	lock_fd = -1;
	pending = sent = 0;
}

static void lock_failed(const char *error)
{
	if (!lock_warned) g_warning("sysd wake lock: %s", error);
	lock_warned = TRUE;
	lock_disconnect();
}

static gboolean locks_update(gpointer data);

static gboolean lock_timed_out(gpointer data)
{
	lock_timeout = 0;
	lock_failed(g_strerror(ETIMEDOUT));
	return G_SOURCE_REMOVE;
}

static gboolean lock_event(int fd, GIOCondition condition, gpointer data)
{
	char reply[SYSD_REPLY_MAX + 1];
	if (condition & (G_IO_HUP | G_IO_ERR)) {
		/* A rejected connection must wait for the timer, or a full daemon
		 * would keep sending HUP and make the shell reconnect in a loop. */
		if ((condition & G_IO_IN) && sysd_recv(fd, reply) == 0 && strcmp(reply, "ok"))
			lock_failed(reply);
		else {
			gboolean established = sent != 0;
			lock_disconnect();
			if (established) locks_update(NULL);
		}
		return G_SOURCE_REMOVE;
	}
	if (sysd_recv(fd, reply) < 0)
		lock_failed(g_strerror(errno));
	else if (!pending || strcmp(reply, "ok"))
		lock_failed(reply);
	else {
		g_clear_handle_id(&lock_timeout, g_source_remove);
		sent ^= pending;
		pending = 0;
		locks_update(NULL);
	}
	return G_SOURCE_CONTINUE;
}

/* A single socket owns the shell's locks. Reconnect first, then replay the desired set. */
static gboolean locks_update(gpointer data)
{
	if (!wanted) {
		/* Closing the socket releases all locks even if a response is pending. */
		lock_disconnect();
		lock_warned = FALSE;
		return G_SOURCE_CONTINUE;
	}
	if (lock_fd < 0) {
		lock_fd = sysd_connect();
		if (lock_fd < 0) {
			lock_failed(g_strerror(errno));
			return G_SOURCE_CONTINUE;
		}
		lock_watch = g_unix_fd_add(lock_fd, G_IO_IN | G_IO_HUP | G_IO_ERR, lock_event, NULL);
	}
	if (pending) return G_SOURCE_CONTINUE;
	for (guint i = 0; i < G_N_ELEMENTS(lock_requests); i++) {
		guint bit = 1u << i;
		if (!((wanted ^ sent) & bit)) continue;
		if (sysd_send(lock_fd, lock_requests[i][!!(wanted & bit)]) < 0) {
			gboolean disconnected = sent && errno == EPIPE;
			lock_failed(g_strerror(errno));
			if (disconnected) locks_update(NULL);
		} else {
			pending = bit;
			lock_timeout = g_timeout_add(SYSD_SHORT_TIMEOUT, lock_timed_out, NULL);
		}
		return G_SOURCE_CONTINUE;
	}
	lock_warned = FALSE;
	return G_SOURCE_CONTINUE;
}

gboolean bsh_sysd_held(BshSysdLock lock)
{
	guint bit = 1u << lock;
	return (sent & bit) && pending != bit;
}

void bsh_sysd_hold(BshSysdLock lock, gboolean hold)
{
	guint bit = 1u << lock;
	if (!!(wanted & bit) == !!hold) return;
	if (hold) wanted |= bit;
	else wanted &= ~bit;
	locks_update(NULL);
	if (wanted && !retry) retry = g_timeout_add_seconds(1, locks_update, NULL);
	if (!wanted) g_clear_handle_id(&retry, g_source_remove);
}

struct request {
	GTask *task;
	int fd;
	guint watch, timeout;
	GSource *cancel;
};

static void request_complete(struct request *r, const char *reply, int err)
{
	g_clear_handle_id(&r->watch, g_source_remove);
	g_clear_handle_id(&r->timeout, g_source_remove);
	if (r->cancel) {
		g_source_destroy(r->cancel);
		g_source_unref(r->cancel);
	}
	if (r->fd >= 0) close(r->fd);
	if (!g_task_return_error_if_cancelled(r->task)) {
		if (reply) g_task_return_pointer(r->task, g_strdup(reply), g_free);
		else g_task_return_new_error(r->task, G_IO_ERROR, g_io_error_from_errno(err),
			"%s", g_strerror(err));
	}
	g_object_unref(r->task);
	g_free(r);
}

static gboolean request_read(int fd, GIOCondition condition, gpointer data)
{
	struct request *r = data;
	char reply[SYSD_REPLY_MAX + 1];
	r->watch = 0;
	if (sysd_recv(fd, reply) == 0) request_complete(r, reply, 0);
	else request_complete(r, NULL, errno);
	return G_SOURCE_REMOVE;
}

static gboolean request_timeout(gpointer data)
{
	struct request *r = data;
	r->timeout = 0;
	request_complete(r, NULL, ETIMEDOUT);
	return G_SOURCE_REMOVE;
}

static gboolean request_cancel(GCancellable *cancel, gpointer data)
{
	request_complete(data, NULL, ECANCELED);
	return G_SOURCE_REMOVE;
}

void bsh_sysd_request(const char *request, guint timeout_ms, GCancellable *cancel,
	GAsyncReadyCallback callback, gpointer data)
{
	struct request *r = g_new0(struct request, 1);
	r->task = g_task_new(NULL, cancel, callback, data);
	r->fd = -1;
	if (g_cancellable_is_cancelled(cancel)) {
		request_complete(r, NULL, ECANCELED);
		return;
	}
	r->fd = sysd_connect();
	if (r->fd < 0 || sysd_send(r->fd, request) < 0) {
		request_complete(r, NULL, errno);
		return;
	}
	r->watch = g_unix_fd_add(r->fd, G_IO_IN | G_IO_HUP | G_IO_ERR, request_read, r);
	r->timeout = g_timeout_add(timeout_ms, request_timeout, r);
	if (cancel) {
		r->cancel = g_cancellable_source_new(cancel);
		g_source_set_callback(r->cancel, G_SOURCE_FUNC(request_cancel), r, NULL);
		g_source_attach(r->cancel, NULL);
	}
}

char *bsh_sysd_finish(GAsyncResult *result, GError **error)
{
	return g_task_propagate_pointer(G_TASK(result), error);
}
