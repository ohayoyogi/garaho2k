/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "standby.h"

/* Wi-Fi and cellular state for the panel and the standby, read from
 * wpa_supplicant and the modem's QMI port (no NetworkManager or wroomd here). */
struct bsh_radio_status;

struct bsh_radio_status *bsh_radio_status_new(BshStandby *standby);
void bsh_radio_status_free(struct bsh_radio_status *r);
/* Poll while the display is on; turning it on reads at once (at most every few seconds). */
void bsh_radio_status_set_active(struct bsh_radio_status *r, gboolean active);
