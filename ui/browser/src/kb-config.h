/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-config.h - settings read from config.ini */
#pragma once

#include <glib.h>
#include "kb-keymap.h"

G_BEGIN_DECLS

typedef struct {
  char *home;              /* start page; "keypad:start" by default */
  char *search_url;        /* "%s" is replaced by the escaped query */
  char *user_agent;        /* empty: built-in mobile user agent */
  char *flash_player;      /* executable for downloaded SWFs */
  guint viewport_width;    /* CSS px the page lays out at; 0 = widget width */
  guint minimum_font_size; /* CSS px, 0 = off */
  gboolean load_images;
  gboolean javascript;
  guint max_tabs;
  guint web_memory_limit;  /* MB for the web process; 0 = WebKit default */
  gboolean hardware_acceleration; /* WebKit compositing (may still be CPU) */
  gboolean software_rendering;    /* never touch the GPU (see docs) */
  gboolean decorated;
  gboolean fullscreen;
  gboolean system_softkeys; /* use the shell's soft-key bar when offered */
  double scroll_step;      /* fraction of the view for an Up/Down scroll */
  /* pointer mode, in logical pixels per second */
  double pointer_speed;
  double pointer_max_speed;
  double pointer_accel;
  guint history_size;
  KbKeymap *keymap;
} KbConfig;

KbConfig *kb_config_new_default (void);
void      kb_config_free (KbConfig *cfg);

/* Merge the settings found in @kf on top of @cfg.  Bad values are reported
 * as warnings in @warnings (may be NULL) and otherwise ignored. */
void      kb_config_merge_keyfile (KbConfig *cfg, GKeyFile *kf, GString *warnings);

/* Load the built-in defaults, then every config.ini found in
 * $XDG_CONFIG_DIRS/keypad-browser/ (lowest priority first), then
 * $XDG_CONFIG_HOME/keypad-browser/config.ini, then @extra_path if given. */
KbConfig *kb_config_load (const char *extra_path, GString *warnings);

/* Turn what the user typed into a URL: an URL is kept, "example.org" gets
 * "https://", anything else becomes a search using @search_url. */
char     *kb_input_to_url (const char *input, const char *search_url);

G_END_DECLS
