/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cellular_manager.h"

void bsh_manner_start(BshCellularManager *manager, void (*changed)(void));
void bsh_manner_stop(void);
const char *bsh_manner_profile(void);
