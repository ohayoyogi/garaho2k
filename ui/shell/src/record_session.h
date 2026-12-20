/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "screen_record.h"

typedef enum { IDLE, PREPARING, RECORDING, SAVING, RECOVERING } RecordState;

/* Presentation hooks, also used by the headless session test. */
void record_mark(RecordState state);
void record_message(const char *title, const char *text, gboolean popup);
