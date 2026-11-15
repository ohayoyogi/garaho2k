/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * Based on https://gitlab.gnome.org/World/Phosh/phosh/-/blob/main/src/settings/brightness.c
 *
 * Copyright (C) 2018 Purism SPC
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#define G_LOG_DOMAIN "settings-brightness"
#include "brightness.h"
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

/* The panel's slider, in percent of max_brightness, set in steps of STEP. */
#define STEP 10
#define MIN_PERCENT 10

static const char *backlight_root (void)
{
  const char *root = g_getenv ("BANANUI_BACKLIGHT_DIR");
  return root && *root ? root : "/sys/class/backlight";
}

static int read_int (const char *dir, const char *name)
{
  g_autofree char *path = g_build_filename (dir, name, NULL);
  g_autofree char *text = NULL;
  if (!g_file_get_contents (path, &text, NULL, NULL))
    return -1;
  return atoi (text);
}

/* The first backlight's brightness in percent, or -1. */
static int read_percent (void)
{
  GDir *dir = g_dir_open (backlight_root (), 0, NULL);
  const char *name;
  int percent = -1;
  while (dir && percent < 0 && (name = g_dir_read_name (dir))) {
    g_autofree char *base = g_build_filename (backlight_root (), name, NULL);
    int max = read_int (base, "max_brightness"), value = read_int (base, "brightness");
    if (max > 0 && value >= 0)
      percent = (int)((gint64)value * 100 / max);
  }
  if (dir)
    g_dir_close (dir);
  return percent;
}

/* Writes every backlight, as the settings app does: under its lock, and into the
 * shell's dim journal too when the display is dimmed, so that waking restores it. */
static gboolean write_percent (int percent)
{
  g_autofree char *control = g_build_filename (g_get_user_runtime_dir (), "brightness.control.lock", NULL);
  g_autofree char *journal = g_build_filename (g_get_user_runtime_dir (), "brightness.orig", NULL);
  int lock = open (control, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (lock < 0 || flock (lock, LOCK_EX) < 0) {
    if (lock >= 0)
      close (lock);
    return FALSE;
  }
  GDir *dir = g_dir_open (backlight_root (), 0, NULL);
  const char *name;
  gboolean ok = dir != NULL;
  while (dir && (name = g_dir_read_name (dir))) {
    g_autofree char *base = g_build_filename (backlight_root (), name, NULL);
    g_autofree char *path = g_build_filename (base, "brightness", NULL);
    int max = read_int (base, "max_brightness");
    if (max <= 0)
      continue;
    g_autofree char *value = g_strdup_printf ("%d", MAX (1, (int)((gint64)max * percent / 100)));
    g_autoptr(GKeyFile) file = g_key_file_new ();
    if (g_key_file_load_from_file (file, journal, G_KEY_FILE_NONE, NULL) &&
        g_key_file_has_key (file, "brightness", path, NULL)) {
      g_key_file_set_string (file, "brightness", path, value);
      if (!g_key_file_save_to_file (file, journal, NULL)) {
        ok = FALSE;
        continue;
      }
    }
    if (!g_file_set_contents_full (path, value, -1, G_FILE_SET_CONTENTS_NONE, 0644, NULL))
      ok = FALSE;
  }
  if (dir)
    g_dir_close (dir);
  close (lock);
  return ok;
}

static void show (struct bsh_setting_brightness *data)
{
  data->slider_fill_style.items.min_width = data->brightness * SLIDER_WIDTH / 100;
  bInvalidateWithChildren (data->box);
  if (*data->wnd)
    bRequestFrame (*data->wnd);
}

void
brightness_refresh (struct bsh_setting_brightness *data)
{
  int percent = read_percent ();
  if (percent >= 0)
    data->brightness = CLAMP (percent, 0, 100);
  show (data);
}

static void step (struct bsh_setting_brightness *data, int delta)
{
  /* From the current value, rounded to a step. */
  int current = read_percent ();
  if (current < 0)
    return;
  int target = CLAMP ((current + STEP / 2) / STEP * STEP + delta, MIN_PERCENT, 100);
  if (!write_percent (target))
    g_warning ("Cannot set the brightness to %d %%", target);
  brightness_refresh (data);
}

void
brightness_decrease (struct bsh_setting_brightness *data)
{
  step (data, -STEP);
}

void
brightness_increase (struct bsh_setting_brightness *data)
{
  step (data, STEP);
}

void
brightness_add (bWindow                       **wnd,
                bBox                          *parent,
                struct bsh_setting_brightness *data)
{
  data->wnd = wnd;
  data->brightness = 100;

  bAddBox (parent,
           data->box = bCreateBox("shell settings brightness"));
  bAddBox (data->box,
           data->iconbox = bCreateBox("shell settings brightness icon"));
  bAddContent (data->iconbox,
               data->icon = bCreateIcon("display-brightness-symbolic", 24));
  bAddBox (data->box,
           data->slider = bCreateBox("shell settings slider"));
  bAddBox (data->slider,
           data->slider_fill = bCreateBox("shell settings slider fill"));
  bAddBox (data->slider,
           data->slider_handle = bCreateBox("shell settings slider handle"));
  data->slider_fill_style.override_min_width = 1;
  data->slider_fill_style.items.min_width = SLIDER_WIDTH;
  data->slider_fill->custom_style = &data->slider_fill_style;
}
