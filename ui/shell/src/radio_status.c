/* SPDX-License-Identifier: GPL-3.0-or-later */
#define G_LOG_DOMAIN "bsh-radio-status"
#include "radio_status.h"
#include "cellular_manager.h"
#include "sysd_client.h"
#include <stdlib.h>
#include <bananui/device.h>
#include <string.h>
#include <unistd.h>

#define POLL_SECONDS 20
#define MIN_INTERVAL_US (5 * G_USEC_PER_SEC)

struct bsh_radio_status {
	BshStandby *standby;
	GCancellable *cancel;
	guint timer;
	gboolean active, running;
	gint64 polled_at;
	char *home_operator;
	/* Polls soon after airplane mode changed Wi-Fi, instead of at the next tick. */
	gulong airplane_id;
	guint recheck[2];
};

/* A D-Bus backend supplies the cellular state to homescreen.c. */
static gboolean cellular_backend_present(void)
{
	if (bsh_cellular_manager_uses_mm())
		return TRUE;
	g_autoptr(GPtrArray) slots =
		bsh_cellular_manager_get_sim_slots(bsh_cellular_manager_get_default());
	return slots && slots->len;
}

/* One process per poll. $1 set: the home operator is known, do not ask again.
 * $2 set: leave the modem alone (ModemManager has the port).
 * Only one client can have the QMI port open; if another one has it, the
 * modem part fails and the last values stay. */
static const char script[] =
	"w=/usr/sbin/wpa_cli q=/usr/bin/qmicli d=$4\n"
	"if [ -e \"/sys/class/net/$3\" ] && [ -x $w ]; then\n"
	"  $w -i \"$3\" status | grep '^wpa_state='\n"
	"  $w -i \"$3\" signal_poll | grep '^RSSI='\n"
	"fi\n"
	"if [ -z \"$2\" ] && [ -c \"$d\" ] && [ -x $q ]; then\n"
	"  echo modem=1\n"
	"  timeout 5 $q -d \"$d\" --nas-get-serving-system\n"
	"  timeout 5 $q -d \"$d\" --nas-get-signal-info\n"
	"  [ -n \"$1\" ] || timeout 5 $q -d \"$d\" --nas-get-home-network\n"
	"fi\n";

/* The integer after `key` (as in "RSRP: '-103 dBm'"), or `fallback`. */
static int number_after(const char *text, const char *key, int fallback)
{
	const char *p = text ? strstr(text, key) : NULL;
	return p ? atoi(p + strlen(key)) : fallback;
}

/* The quoted value after `key`, searched from `from`. */
static char *quoted_after(const char *from, const char *key)
{
	const char *p = from ? strstr(from, key) : NULL;
	if (!p) return NULL;
	p += strlen(key);
	const char *end = strchr(p, '\'');
	return end ? g_strndup(p, end - p) : NULL;
}

static int percent(int value, int low, int high)
{
	return CLAMP((value - low) * 100 / (high - low), 0, 100);
}

static void parse(struct bsh_radio_status *r, const char *out)
{
	/* Wi-Fi: RSSI -90 dBm is 0 %, -50 dBm 100 %. */
	int wifi = -1;
	if (strstr(out, "wpa_state=COMPLETED"))
		wifi = percent(number_after(out, "RSSI=", -90), -90, -50);
	bsh_standby_set_wifi(r->standby, wifi);

	if (cellular_backend_present())
		return;
	if (!strstr(out, "modem=1")) {
		bsh_standby_set_cellular(r->standby, "", -1);
		return;
	}
	const char *home = strstr(out, "home network");
	if (home) {
		g_autofree char *name = quoted_after(home, "Description: '");
		if (name && g_utf8_validate(name, -1, NULL) && name[0]) {
			g_free(r->home_operator);
			r->home_operator = g_steal_pointer(&name);
		}
	}
	g_autofree char *state = quoted_after(out, "Registration state: '");
	if (!state) return;	/* the port was busy: keep what is shown */
	if (strcmp(state, "registered")) {
		bsh_standby_set_cellular(r->standby, "圏外", -1);
		return;
	}
	/* LTE: RSRP -125 dBm is 0 %, -80 dBm 100 %; otherwise RSSI -110 to -50. */
	const char *signal = strstr(out, "signal info");
	int rsrp = number_after(signal, "RSRP: '", 0);
	int rssi = number_after(signal, "RSSI: '", 0);
	int level = rsrp < 0 ? percent(rsrp, -125, -80) :
		rssi < 0 ? percent(rssi, -110, -50) : -1;
	bsh_standby_set_cellular(r->standby,
		r->home_operator ? r->home_operator : "", level);
}

static void finished(GObject *source, GAsyncResult *result, gpointer data)
{
	g_autofree char *out = NULL;
	g_autoptr(GError) error = NULL;
	if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &out, NULL, &error)) {
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) return;
		g_debug("radio status: %s", error->message);
	}
	struct bsh_radio_status *r = data;
	r->running = FALSE;
	if (out) parse(r, out);
}

static void wifi_finished(GObject *source, GAsyncResult *result, gpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autofree char *reply = bsh_sysd_finish(result, &error);
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) return;
	struct bsh_radio_status *r = data;
	r->running = FALSE;
	int wifi = -1;
	if (reply && g_str_has_prefix(reply, "ok wpa_state=COMPLETED "))
		wifi = percent(number_after(reply, "rssi=", -90), -90, -50);
	bsh_standby_set_wifi(r->standby, wifi);
	if (!cellular_backend_present())
		bsh_standby_set_cellular(r->standby, "", -1);
}

static void poll_now(struct bsh_radio_status *r)
{
	if (r->running) return;
	if (geteuid() != 0) {
		r->running = TRUE;
		r->polled_at = g_get_monotonic_time();
		bsh_sysd_request("wifi-status", 1250, r->cancel, wifi_finished, r);
		return;
	}
	g_autoptr(GError) error = NULL;
	const char *wifi = bDeviceGetString("network", "wifi");
	const char *qmux = bDeviceGetString("network", "qmux");
	g_autoptr(GSubprocess) p = g_subprocess_new(
		G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &error,
		"/bin/sh", "-c", script, "sh", r->home_operator ? "1" : "",
		cellular_backend_present() ? "1" : "", wifi ? wifi : "", qmux ? qmux : "", NULL);
	if (!p) {
		g_debug("radio status: %s", error->message);
		return;
	}
	r->running = TRUE;
	r->polled_at = g_get_monotonic_time();
	g_subprocess_communicate_utf8_async(p, NULL, r->cancel, finished, r);
}

static gboolean tick(gpointer data)
{
	poll_now(data);
	return G_SOURCE_CONTINUE;
}

static gboolean recheck_cb(gpointer data)
{
	struct bsh_radio_status *r = data;
	/* One that is still reading gives an answer from before: read again a moment later. */
	if (r->running)
		return G_SOURCE_CONTINUE;
	for (int i = 0; i < 2; i++)
		if (r->recheck[i] == g_source_get_id(g_main_current_source()))
			r->recheck[i] = 0;
	poll_now(r);
	return G_SOURCE_REMOVE;
}

/* The panel only polled every 20 s, so Wi-Fi looked connected that long after airplane
 * mode had blocked it. Blocking takes the link down at once: hide the icon now and check
 * shortly after. Unblocking needs wpa_supplicant to associate again (a few seconds). */
static void airplane_applied(BshCellularManager *cm, gboolean on, gpointer data)
{
	struct bsh_radio_status *r = data;
	if (on)
		bsh_standby_set_wifi(r->standby, -1);
	for (int i = 0; i < 2; i++) {
		g_clear_handle_id(&r->recheck[i], g_source_remove);
		r->recheck[i] = g_timeout_add_seconds(on ? 2 + i * 3 : 5 + i * 5, recheck_cb, r);
	}
}

struct bsh_radio_status *bsh_radio_status_new(BshStandby *standby)
{
	struct bsh_radio_status *r = g_new0(struct bsh_radio_status, 1);
	r->standby = g_object_ref(standby);
	r->cancel = g_cancellable_new();
	r->airplane_id = g_signal_connect(bsh_cellular_manager_get_default(),
	                                  "airplane-mode-applied", G_CALLBACK(airplane_applied), r);
	bsh_radio_status_set_active(r, TRUE);
	return r;
}

void bsh_radio_status_set_active(struct bsh_radio_status *r, gboolean active)
{
	if (!r) return;
	/* Every key wakes the shell: only the display coming on reads at once. */
	if (active && !r->active && g_get_monotonic_time() - r->polled_at >= MIN_INTERVAL_US)
		poll_now(r);
	if (active && !r->timer)
		r->timer = g_timeout_add_seconds(POLL_SECONDS, tick, r);
	if (!active && r->timer) {
		g_source_remove(r->timer);
		r->timer = 0;
	}
	r->active = active;
}

void bsh_radio_status_free(struct bsh_radio_status *r)
{
	if (!r) return;
	bsh_radio_status_set_active(r, FALSE);
	g_clear_signal_handler(&r->airplane_id, bsh_cellular_manager_get_default());
	for (int i = 0; i < 2; i++)
		g_clear_handle_id(&r->recheck[i], g_source_remove);
	g_cancellable_cancel(r->cancel);
	g_object_unref(r->cancel);
	g_object_unref(r->standby);
	g_free(r->home_operator);
	g_free(r);
}
