/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>

/* Name of the Japanese public holiday on that date (the Act on National Holidays as
 * amended for 2020 onwards; equinoxes by the usual approximation, 1980-2099), or
 * NULL. Substitute holidays (振替休日) and citizens' holidays (国民の休日) count. */
const char *jp_holiday(int year, int month, int day);
