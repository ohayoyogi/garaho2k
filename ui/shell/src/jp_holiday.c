/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "jp_holiday.h"

/* 0 = Sunday */
static int weekday(int y, int m, int d)
{
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y--;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

/* The n-th Monday of the month */
static int monday(int y, int m, int n)
{
  int first = weekday(y, m, 1);
  return 1 + (8 - first) % 7 + (n - 1) * 7;
}

static int equinox(int y, double base)
{
  return (int)(base + 0.242194 * (y - 1980)) - (y - 1980) / 4;
}

/* Holidays fixed by the calendar rules alone, before substitutes. */
static const char *base_holiday(int y, int m, int d)
{
  switch (m) {
  case 1:
    if (d == 1) return "元日";
    if (d == monday(y, 1, 2)) return "成人の日";
    break;
  case 2:
    if (d == 11) return "建国記念の日";
    if (d == 23 && y >= 2020) return "天皇誕生日";
    break;
  case 3:
    if (d == equinox(y, 20.8431)) return "春分の日";
    break;
  case 4:
    if (d == 29) return "昭和の日";
    break;
  case 5:
    if (d == 3) return "憲法記念日";
    if (d == 4) return "みどりの日";
    if (d == 5) return "こどもの日";
    break;
  case 7:
    if (y == 2020 && d == 23) return "海の日";
    if (y == 2020 && d == 24) return "スポーツの日";
    if (y == 2021 && d == 22) return "海の日";
    if (y == 2021 && d == 23) return "スポーツの日";
    if (y != 2020 && y != 2021 && d == monday(y, 7, 3)) return "海の日";
    break;
  case 8:
    if (y == 2020 && d == 10) return "山の日";
    if (y == 2021 && d == 8) return "山の日";
    if (y != 2020 && y != 2021 && d == 11) return "山の日";
    break;
  case 9:
    if (d == monday(y, 9, 3)) return "敬老の日";
    if (d == equinox(y, 23.2488)) return "秋分の日";
    break;
  case 10:
    if (y != 2020 && y != 2021 && d == monday(y, 10, 2)) return "スポーツの日";
    break;
  case 11:
    if (d == 3) return "文化の日";
    if (d == 23) return "勤労感謝の日";
    break;
  }
  return NULL;
}

static void shift(int *y, int *m, int *d, int days)
{
  GDate *date = g_date_new_dmy(*d, *m, *y);
  if (days > 0) g_date_add_days(date, days); else g_date_subtract_days(date, -days);
  *y = g_date_get_year(date); *m = g_date_get_month(date); *d = g_date_get_day(date);
  g_date_free(date);
}

const char *jp_holiday(int year, int month, int day)
{
  if (year < 1980 || year > 2099 || month < 1 || month > 12 || day < 1 ||
      !g_date_valid_dmy(day, month, year))
    return NULL;
  const char *name = base_holiday(year, month, day);
  if (name) return name;
  /* 振替休日: the first non-holiday after a run of holidays that began on a Sunday. */
  int y = year, m = month, d = day;
  for (;;) {
    shift(&y, &m, &d, -1);
    if (!base_holiday(y, m, d)) break;
    if (weekday(y, m, d) == 0) return "振替休日";
  }
  /* 国民の休日: a weekday squeezed between two holidays. */
  if (weekday(year, month, day) != 0) {
    int py = year, pm = month, pd = day, ny = year, nm = month, nd = day;
    shift(&py, &pm, &pd, -1); shift(&ny, &nm, &nd, 1);
    if (base_holiday(py, pm, pd) && base_holiday(ny, nm, nd)) return "国民の休日";
  }
  return NULL;
}
