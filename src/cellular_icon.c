#include <string.h>
#include "cellular_icon.h"

const char *bsh_cellular_icon(gboolean airplane, int signal, gboolean has_operator,
                              gboolean data_active, const char *technology)
{
#define ICONS(n) { "bananui-cellular-" #n "-none-symbolic", \
 "bananui-cellular-" #n "-2g-symbolic", "bananui-cellular-" #n "-3g-symbolic", \
 "bananui-cellular-" #n "-4g-symbolic", "bananui-cellular-" #n "-data-symbolic" }
 static const char *const icons[5][5] = { ICONS(0), ICONS(1), ICONS(2), ICONS(3), ICONS(4) };
#undef ICONS
 if (airplane) return "airplane-mode-symbolic";
 if (signal < 0) return has_operator ? "network-cellular-offline-symbolic" : NULL;
 int level = signal <= 0 ? 0 : signal < 25 ? 1 : signal < 50 ? 2 : signal < 75 ? 3 : 4;
 int tech = data_active ? 4 : 0;
 if (data_active && technology) {
  if (!strcmp(technology, "lte")) tech = 3;
  else if (!strcmp(technology, "umts") || !strcmp(technology, "hsdpa") ||
           !strcmp(technology, "hsupa") || !strcmp(technology, "hspa+")) tech = 2;
  else if (!strcmp(technology, "gsm") || !strcmp(technology, "gprs") ||
           !strcmp(technology, "edge")) tech = 1;
 }
 return icons[level][tech];
}
