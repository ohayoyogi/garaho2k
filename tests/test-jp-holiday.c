/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../src/jp_holiday.h"

static void check(int y, int m, int d, const char *want)
{
  const char *got = jp_holiday(y, m, d);
  if (g_strcmp0(got, want)) g_error("%d-%02d-%02d: %s, expected %s", y, m, d, got, want);
}

int main(void)
{
  /* Published by the Cabinet Office for 2025 and 2026. */
  check(2025, 1, 1, "元日"); check(2025, 1, 13, "成人の日");
  check(2025, 2, 24, "振替休日"); check(2025, 3, 20, "春分の日");
  check(2025, 5, 6, "振替休日"); check(2025, 7, 21, "海の日");
  check(2025, 8, 11, "山の日"); check(2025, 9, 15, "敬老の日");
  check(2025, 9, 23, "秋分の日"); check(2025, 10, 13, "スポーツの日");
  check(2025, 11, 24, "振替休日");
  check(2026, 1, 12, "成人の日"); check(2026, 3, 20, "春分の日");
  check(2026, 5, 6, "振替休日"); check(2026, 9, 21, "敬老の日");
  check(2026, 9, 22, "国民の休日"); check(2026, 9, 23, "秋分の日");
  check(2026, 11, 3, "文化の日"); check(2026, 11, 23, "勤労感謝の日");
  check(2026, 11, 24, NULL); check(2026, 12, 31, NULL);
  /* The 2020/2021 Olympic moves */
  check(2020, 7, 24, "スポーツの日"); check(2021, 8, 9, "振替休日");
  check(2021, 10, 11, NULL);
  /* Golden Week 2027: 5/3 Mon, 5/4, 5/5 */
  check(2027, 5, 3, "憲法記念日"); check(2027, 5, 6, NULL);
  return 0;
}
