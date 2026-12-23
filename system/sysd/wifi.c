/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "client.h"
#include "operations.h"
#include "wifi.h"

#define WPA_REPLY_MAX 4096
#define WIFI_TIMEOUT 1000
#define WIFI_MUTATION_TIMEOUT 5000

static const char hex[] = "0123456789abcdef";

static void finish(struct wifi *wifi)
{
	if (wifi->fd >= 0) close(wifi->fd);
	if (wifi->path[0]) unlink(wifi->path);
	wifi->fd = -1;
	wifi->path[0] = '\0';
	wifi->deadline = 0;
	wifi->step = WIFI_IDLE;
	explicit_bzero(wifi->key, sizeof wifi->key);
}

void wifi_clear(struct wifi *wifi)
{
	finish(wifi);
	explicit_bzero(wifi, sizeof *wifi);
	wifi->fd = -1;
}

bool wifi_mutating(const struct wifi *wifi)
{
	return wifi->step >= WIFI_FIND;
}

static int digit(char c)
{
	const char *p = c ? strchr(hex, c) : NULL;
	return p ? (int)(p - hex) : -1;
}

static bool valid_hex(const char *s, size_t n)
{
	return !(n % 2) && strspn(s, hex) == n;
}

static bool decode_key(const char *s, char *key)
{
	size_t n = strlen(s);
	if (!n || n > 63 * 2 || !valid_hex(s, n)) return false;
	for (size_t i = 0; i < n; i += 2) {
		int byte = digit(s[i]) * 16 + digit(s[i + 1]);
		if (byte < 0x20 || byte > 0x7e) return false;
		key[i / 2] = byte;
	}
	key[n / 2] = '\0';
	return true;
}

/* Decode wpa_supplicant's printf_encode representation. */
static bool ssid_hex(const char *src, char out[65])
{
	size_t len = 0;
	while (*src) {
		unsigned char c = *src++;
		if (c == '\\') {
			switch (*src++) {
			case '\\': c = '\\'; break;
			case '"': c = '"'; break;
			case 'e': c = 27; break;
			case 'n': c = '\n'; break;
			case 'r': c = '\r'; break;
			case 't': c = '\t'; break;
			case 'x':
				if (digit(src[0]) < 0 || digit(src[1]) < 0) return false;
				c = digit(src[0]) * 16 + digit(src[1]);
				src += 2;
				break;
			default: return false;
			}
		}
		if (len == 64) return false;
		out[len++] = hex[c >> 4];
		out[len++] = hex[c & 15];
	}
	out[len] = '\0';
	return len != 0;
}

static bool number(const char *s, int min, int max, int *out)
{
	const char *digits = min < 0 && *s == '-' ? s + 1 : s;
	if (!*digits || digits[strspn(digits, "0123456789")]) return false;
	errno = 0;
	long value = strtol(s, NULL, 10);
	if (errno || value < min || value > max) return false;
	*out = value;
	return true;
}

static bool send_step(struct wifi *wifi, enum wifi_step step, const char *command)
{
	size_t n = strlen(command);
	if (send(wifi->fd, command, n, MSG_NOSIGNAL) != (ssize_t)n) return false;
	wifi->step = step;
	return true;
}

static bool open_wpa(struct wifi *wifi, const char *path)
{
	struct sockaddr_un server = { .sun_family = AF_UNIX };
	struct sockaddr_un local = { .sun_family = AF_UNIX };
	if (strlen(path) >= sizeof local.sun_path ||
	    !rooted_path(server.sun_path, sizeof server.sun_path, "/run/wpa_supplicant/wlan0"))
		return false;
	strcpy(local.sun_path, path);
	wifi->fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (wifi->fd < 0 || bind(wifi->fd, (struct sockaddr *)&local, sizeof local) < 0)
		return false;
	strcpy(wifi->path, path);
	return connect(wifi->fd, (struct sockaddr *)&server, sizeof server) == 0;
}

const char *wifi_request(struct wifi *wifi, const char *request, const char *local,
                         bool busy, int64_t now, char *reply)
{
	enum wifi_step step;
	const char *command;
	char remove[32];
	wifi->legacy = !strcmp(request, "wifi-status");
	wifi->sae = !strncmp(request, "wifi-add-sae ", 13);
	wifi->adding = wifi->sae || !strncmp(request, "wifi-add ", 9);
	wifi->choosing = !strncmp(request, "wifi-select ", 12);
	wifi->id = -1;
	wifi->priority = 0;
	wifi->found = wifi->selected = false;
	wifi->state = NULL;
	wifi->ssid[0] = '\0';
	wifi->replace_count = wifi->replaced = wifi->other_count = wifi->visited = 0;

	if (wifi->adding) {
		const char *ssid = request + (wifi->sae ? 13 : 9);
		const char *key = strchr(ssid, ' ');
		size_t n = key ? (size_t)(key++ - ssid) : 0;
		if (!n || n > 64 || (n % 2) || strspn(ssid, hex) != n) goto invalid;
		memcpy(wifi->ssid, ssid, n);
		wifi->ssid[n] = '\0';
		if (strcmp(key, "-") &&
		    (!decode_key(key, wifi->key) || strlen(wifi->key) < 8)) goto invalid;
		if (wifi->sae && !wifi->key[0]) goto invalid;
		step = WIFI_FIND;
		command = "LIST_NETWORKS";
	} else if (wifi->choosing) {
		if (!number(request + 12, 0, INT_MAX, &wifi->id)) goto invalid;
		step = WIFI_FIND;
		command = "LIST_NETWORKS";
	} else if (!strncmp(request, "wifi-remove ", 12)) {
		int id;
		if (!number(request + 12, 0, INT_MAX, &id)) goto invalid;
		snprintf(remove, sizeof remove, "REMOVE_NETWORK %d", id);
		step = WIFI_REMOVE;
		command = remove;
	} else {
		if (!strncmp(request, "wifi-result ", 12) || !strncmp(request, "wifi-network ", 13)) {
			bool saved = request[5] == 'n';
			size_t count = saved ? wifi->network_count : wifi->result_count;
			int i;
			if (!number(request + (saved ? 13 : 12), 0, WIFI_ROWS - 1, &i) ||
			    (size_t)i >= count) return "err index";
			const struct wifi_row *row = (saved ? wifi->networks : wifi->results) + i;
			snprintf(reply, SYSD_REPLY_MAX + 1, "ok %d %s %s", row->number, row->flag, row->ssid);
			return reply;
		}
		if (wifi->legacy || !strcmp(request, "wifi-current")) {
			step = WIFI_STATUS;
			command = "STATUS";
		} else if (!strcmp(request, "wifi-scan")) {
			step = WIFI_SCAN;
			command = "SCAN";
		} else if (!strcmp(request, "wifi-results")) {
			wifi->result_count = 0;
			step = WIFI_RESULTS;
			command = "SCAN_RESULTS";
		} else if (!strcmp(request, "wifi-networks")) {
			wifi->network_count = 0;
			step = WIFI_NETWORKS;
			command = "LIST_NETWORKS";
		} else return "error invalid";
	}
	if (busy && step >= WIFI_FIND) {
		finish(wifi);
		return "err busy";
	}
	if (!open_wpa(wifi, local) || !send_step(wifi, step, command)) {
		finish(wifi);
		return wifi->legacy ? "error wifi-unavailable" : "err unavailable";
	}
	wifi->deadline = now + (wifi_mutating(wifi) ? WIFI_MUTATION_TIMEOUT : WIFI_TIMEOUT);
	return NULL;
invalid:
	finish(wifi);
	return "error invalid";
}

static const char *state_token(const char *value)
{
	static const char *const states[] = {
		"DISCONNECTED", "INACTIVE", "INTERFACE_DISABLED", "SCANNING",
		"AUTHENTICATING", "ASSOCIATING", "ASSOCIATED", "4WAY_HANDSHAKE",
		"GROUP_HANDSHAKE", "COMPLETED"
	};
	for (size_t i = 0; i < sizeof states / sizeof *states; i++)
		if (!strcmp(states[i], value)) return states[i];
	return NULL;
}

static const char *security(const char *flags)
{
	if (strstr(flags, "EAP") || strstr(flags, "IEEE8021X")) return "eap";
	if (strstr(flags, "PSK")) return "psk";
	if (strstr(flags, "SAE")) return "sae";
	if (strstr(flags, "WEP")) return "wep";
	/* OWE and unrecognized protected networks cannot use key_mgmt NONE. */
	if (strstr(flags, "WPA") || strstr(flags, "RSN") || strstr(flags, "OWE") ||
	    strstr(flags, "PRIVACY")) return "eap";
	return "open";
}

static void insert_result(struct wifi *wifi, const struct wifi_row *row)
{
	struct wifi_row *rows = wifi->results;
	size_t n = wifi->result_count;
	for (size_t i = 0; i < n; i++) {
		if (strcmp(rows[i].ssid, row->ssid)) continue;
		if (rows[i].number >= row->number) return;
		memmove(rows + i, rows + i + 1, (--n - i) * sizeof *rows);
		break;
	}
	size_t i = 0;
	while (i < n && rows[i].number >= row->number) i++;
	if (i == WIFI_ROWS) return;
	if (n < WIFI_ROWS) n++;
	memmove(rows + i + 1, rows + i, (n - i - 1) * sizeof *rows);
	rows[i] = *row;
	wifi->result_count = n;
}

static void parse_table(struct wifi *wifi, char *lines, bool scan)
{
	char *line;
	while ((line = strsep(&lines, "\n"))) {
		char *first = strsep(&line, "\t");
		char *second = strsep(&line, "\t");
		char *third = strsep(&line, "\t");
		char *fourth = strsep(&line, "\t");
		struct wifi_row row;
		if (!fourth) continue;
		if (scan) {
			if (!line || !number(third, -200, 100, &row.number) ||
			    !ssid_hex(line, row.ssid)) continue;
			row.flag = security(fourth);
			insert_result(wifi, &row);
		} else {
			if (line || !number(first, 0, INT_MAX, &row.number) ||
			    !ssid_hex(second, row.ssid)) continue;
			if (wifi->step == WIFI_FIND) {
				if (wifi->adding && !strcmp(row.ssid, wifi->ssid)) {
					if (wifi->replace_count < sizeof wifi->replace / sizeof *wifi->replace)
						wifi->replace[wifi->replace_count++] = row.number;
				} else if (wifi->choosing && row.number == wifi->id) {
					wifi->found = true;
				} else if (wifi->other_count < sizeof wifi->others / sizeof *wifi->others) {
					wifi->others[wifi->other_count++] = row.number;
				}
			} else if (wifi->network_count < WIFI_ROWS) {
				row.flag = strstr(fourth, "[CURRENT]") ? "current" :
				           strstr(fourth, "[DISABLED]") ? "disabled" : "-";
				wifi->networks[wifi->network_count++] = row;
			}
		}
	}
}

static const char *fail(struct wifi *wifi, int64_t now, const char *error)
{
	if (wifi->adding && !wifi->selected && wifi->id >= 0 && wifi->step != WIFI_CLEANUP) {
		char command[32];
		snprintf(command, sizeof command, "REMOVE_NETWORK %d", wifi->id);
		if (send_step(wifi, WIFI_CLEANUP, command)) {
			explicit_bzero(wifi->key, sizeof wifi->key);
			wifi->failure = error;
			wifi->deadline = now + WIFI_TIMEOUT;
			return NULL;
		}
	}
	finish(wifi);
	return error;
}

const char *wifi_expire(struct wifi *wifi, int64_t now)
{
	return fail(wifi, now, wifi->step == WIFI_CLEANUP ? "err cleanup" :
	            wifi->legacy ? "error wifi-timeout" : "err timeout");
}

/*
 * A chosen network gets a priority above every other saved network before it is selected.
 * SELECT_NETWORK disables all the others; they are enabled again without connecting before
 * the configuration is saved, so they stay usable for automatic connection (and are not
 * saved as disabled). A scan that the selection started then still prefers the chosen one.
 */
static bool next_priority(struct wifi *wifi)
{
	char command[64];
	if (wifi->visited < wifi->other_count) {
		snprintf(command, sizeof command, "GET_NETWORK %d priority", wifi->others[wifi->visited++]);
		return send_step(wifi, WIFI_PRIORITY, command);
	}
	snprintf(command, sizeof command, "SET_NETWORK %d priority %d", wifi->id,
	         wifi->priority < INT_MAX ? wifi->priority + 1 : INT_MAX);
	wifi->visited = 0;
	return send_step(wifi, WIFI_PRIORITIZE, command);
}

static bool enable_others_or_save(struct wifi *wifi)
{
	char command[64];
	if (wifi->visited < wifi->other_count) {
		snprintf(command, sizeof command, "ENABLE_NETWORK %d no-connect", wifi->others[wifi->visited++]);
		return send_step(wifi, WIFI_ENABLE, command);
	}
	return send_step(wifi, WIFI_SAVE, "SAVE_CONFIG");
}

static bool remove_replaced_or_save(struct wifi *wifi)
{
	if (wifi->replaced == wifi->replace_count)
		return enable_others_or_save(wifi);
	char command[32];
	snprintf(command, sizeof command, "REMOVE_NETWORK %d", wifi->replace[wifi->replaced++]);
	return send_step(wifi, WIFI_REPLACE, command);
}

const char *wifi_read(struct wifi *wifi, int64_t now, char *reply)
{
	char data[WPA_REPLY_MAX + 1], command[128];
	const char *response = "err response";
	ssize_t n = recv(wifi->fd, data, WPA_REPLY_MAX, MSG_TRUNC);
	bool table = wifi->step == WIFI_RESULTS || wifi->step == WIFI_NETWORKS || wifi->step == WIFI_FIND;
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) return NULL;
	if (wifi->step == WIFI_CLEANUP) {
		response = n == 3 && !memcmp(data, "OK\n", 3) ? wifi->failure : "err cleanup";
		goto done;
	}
	if (n <= 0 || (!table && n > WPA_REPLY_MAX) ||
	    memchr(data, '\0', n > WPA_REPLY_MAX ? WPA_REPLY_MAX : n)) goto error;
	data[n > WPA_REPLY_MAX ? WPA_REPLY_MAX : n] = '\0';

	switch (wifi->step) {
	case WIFI_STATUS: {
		char *lines = data, *line;
		while ((line = strsep(&lines, "\n"))) {
			if (!strncmp(line, "wpa_state=", 10)) wifi->state = state_token(line + 10);
			if (!strncmp(line, "ssid=", 5) && !wifi->legacy &&
			    !ssid_hex(line + 5, wifi->ssid)) wifi->ssid[0] = '\0';
		}
		if (!wifi->state) goto error;
		if (!strcmp(wifi->state, "COMPLETED") && send_step(wifi, WIFI_SIGNAL, "SIGNAL_POLL"))
			return NULL;
		data[0] = '\0';
	}
	/* fall through */
	case WIFI_SIGNAL: {
		int rssi = -90;
		char *lines = data, *line;
		while ((line = strsep(&lines, "\n")))
			if (!strncmp(line, "RSSI=", 5) && number(line + 5, -200, 100, &rssi)) break;
		if (wifi->legacy)
			snprintf(reply, SYSD_REPLY_MAX + 1, "ok wpa_state=%s rssi=%d", wifi->state, rssi);
		else
			snprintf(reply, SYSD_REPLY_MAX + 1, "ok %s %d %s", wifi->state, rssi,
			         wifi->ssid[0] ? wifi->ssid : "-");
		response = reply;
		goto done;
	}
	case WIFI_SCAN:
		response = !strcmp(data, "OK\n") ? "ok" :
		           !strcmp(data, "FAIL-BUSY\n") ? "err busy" : "err scan";
		goto done;
	case WIFI_RESULTS:
	case WIFI_NETWORKS:
	case WIFI_FIND: {
		bool scan = wifi->step == WIFI_RESULTS;
		const char *header = scan ? "bssid / frequency / signal level / flags / ssid\n" :
		                            "network id / ssid / bssid / flags\n";
		if (strncmp(data, header, strlen(header))) goto error;
		char *last = strrchr(data, '\n');
		/* The server itself may run out of room before sending all saved rows. */
		if (wifi->step == WIFI_FIND && (n >= WPA_REPLY_MAX || last[1]))
			return fail(wifi, now, "err list-too-long");
		last[1] = '\0';
		parse_table(wifi, data + strlen(header), scan);
		if (wifi->step == WIFI_FIND) {
			if (wifi->choosing && !wifi->found) return fail(wifi, now, "err unknown");
			if (wifi->choosing ? next_priority(wifi) : send_step(wifi, WIFI_ADD, "ADD_NETWORK"))
				return NULL;
			goto error;
		}
		snprintf(reply, SYSD_REPLY_MAX + 1, "ok %zu", scan ? wifi->result_count : wifi->network_count);
		response = reply;
		goto done;
	}
	case WIFI_PRIORITY: {
		int priority;
		if (data[n - 1] == '\n') data[n - 1] = '\0';
		if (!number(data, INT_MIN, INT_MAX, &priority)) goto error;
		if (priority > wifi->priority) wifi->priority = priority;
		if (next_priority(wifi)) return NULL;
		goto error;
	}
	case WIFI_ADD:
		if (data[n - 1] == '\n') data[n - 1] = '\0';
		if (!number(data, 0, INT_MAX, &wifi->id)) goto error;
		snprintf(command, sizeof command, "SET_NETWORK %d ssid %s", wifi->id, wifi->ssid);
		if (send_step(wifi, WIFI_SSID, command)) return NULL;
		goto error;
	default:
		break;
	}

	if (strcmp(data, "OK\n")) {
		response = wifi->step == WIFI_SAVE ? "err save" : "err configure";
		goto error;
	}
	switch (wifi->step) {
	case WIFI_SSID: {
		if (wifi->key[0])
			snprintf(command, sizeof command, "SET_NETWORK %d psk \"%s\"", wifi->id, wifi->key);
		else
			snprintf(command, sizeof command, "SET_NETWORK %d key_mgmt NONE", wifi->id);
		bool sent = send_step(wifi, WIFI_KEY, command);
		explicit_bzero(command, sizeof command);
		explicit_bzero(wifi->key, sizeof wifi->key);
		if (sent) return NULL;
		break;
	}
	case WIFI_SAE:
		snprintf(command, sizeof command, "SET_NETWORK %d ieee80211w 2", wifi->id);
		if (send_step(wifi, WIFI_PMF, command)) return NULL;
		break;
	case WIFI_KEY:
		if (wifi->sae) {
			snprintf(command, sizeof command, "SET_NETWORK %d key_mgmt SAE", wifi->id);
			if (send_step(wifi, WIFI_SAE, command)) return NULL;
			break;
		}
		/* fall through */
	case WIFI_PMF:
		if (next_priority(wifi)) return NULL;
		break;
	case WIFI_PRIORITIZE:
		snprintf(command, sizeof command, "SELECT_NETWORK %d", wifi->id);
		if (send_step(wifi, WIFI_SELECT, command)) return NULL;
		break;
	case WIFI_SELECT:
		wifi->selected = true;
		/* fall through */
	case WIFI_REPLACE:
		if (remove_replaced_or_save(wifi)) return NULL;
		break;
	case WIFI_ENABLE:
		if (enable_others_or_save(wifi)) return NULL;
		break;
	case WIFI_REMOVE:
		if (send_step(wifi, WIFI_SAVE, "SAVE_CONFIG")) return NULL;
		break;
	case WIFI_SAVE:
		response = "ok";
		if (wifi->adding) {
			snprintf(reply, SYSD_REPLY_MAX + 1, "ok %d", wifi->id);
			response = reply;
		}
		goto done;
	default:
		break;
	}
error:
	return fail(wifi, now, wifi->legacy ? "error wifi-response" : response);
done:
	finish(wifi);
	return response;
}
