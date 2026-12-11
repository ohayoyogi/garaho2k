#pragma once
#include <glib.h>

/* MMModemAccessTechnology can contain more than one radio family. */
static inline const char *mm_radio_technology(guint technologies)
{
    if (technologies & ((1u << 14) | (1u << 16) | (1u << 17))) return "LTE";
    if (technologies & (0x1fu << 5)) return "UMTS";
    if (technologies & (0x0fu << 1)) return "GSM";
    return "不明";
}
