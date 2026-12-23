/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <sys/un.h>

#define WIFI_ROWS 24

enum wifi_step {
	WIFI_IDLE, WIFI_STATUS, WIFI_SIGNAL, WIFI_SCAN, WIFI_RESULTS, WIFI_NETWORKS,
	WIFI_FIND, WIFI_REPLACE, WIFI_ADD, WIFI_SSID, WIFI_KEY, WIFI_SAE, WIFI_PMF,
	WIFI_PRIORITY, WIFI_PRIORITIZE, WIFI_SELECT, WIFI_ENABLE, WIFI_REMOVE, WIFI_SAVE,
	WIFI_CLEANUP
};

struct wifi_row {
	char ssid[65];
	const char *flag;
	int number;
};

struct wifi {
	int fd;
	int64_t deadline;
	char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
	enum wifi_step step;
	bool legacy, sae, adding, choosing, found, selected;
	int id, priority;
	const char *state, *failure;
	char ssid[65], key[64];
	struct wifi_row results[WIFI_ROWS], networks[WIFI_ROWS];
	size_t result_count, network_count, replace_count, replaced, other_count, visited;
	/* Saved networks to remove (same SSID as an added one) and the others. */
	int replace[4096 / 5], others[4096 / 5];
};

void wifi_clear(struct wifi *wifi);
bool wifi_mutating(const struct wifi *wifi);
const char *wifi_request(struct wifi *wifi, const char *request, const char *local,
                         bool busy, int64_t now, char *reply);
const char *wifi_read(struct wifi *wifi, int64_t now, char *reply);
const char *wifi_expire(struct wifi *wifi, int64_t now);
