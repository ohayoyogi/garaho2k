/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-config.c - settings read from config.ini */
#include "kb-config.h"

#include <string.h>

#define G_GENERAL "general"
#define G_RENDER "rendering"
#define G_POINTER "pointer"
#define G_KEYS "keys"

KbConfig *
kb_config_new_default (void)
{
  KbConfig *c = g_new0 (KbConfig, 1);
  c->home = g_strdup ("keypad:start");
  c->search_url = g_strdup ("https://html.duckduckgo.com/html/?q=%s");
  c->user_agent = g_strdup ("");
  c->flash_player = g_strdup ("flashlite-run");
  c->viewport_width = 320;
  c->minimum_font_size = 0;
  c->load_images = TRUE;
  c->javascript = TRUE;
  c->max_tabs = 8;
  c->web_memory_limit = 300;
  c->hardware_acceleration = TRUE;
  c->software_rendering = FALSE;
  c->decorated = TRUE;
  c->fullscreen = FALSE;
  c->system_softkeys = TRUE;
  c->scroll_step = 0.6;
  c->pointer_speed = 60;
  c->pointer_max_speed = 400;
  c->pointer_accel = 500;
  c->history_size = 500;
  c->keymap = kb_keymap_new_default ();
  return c;
}

void
kb_config_free (KbConfig *c)
{
  if (!c)
    return;
  g_free (c->home);
  g_free (c->search_url);
  g_free (c->user_agent);
  g_free (c->flash_player);
  kb_keymap_free (c->keymap);
  g_free (c);
}

static void
warn (GString *w, const char *group, const char *key, GError *e)
{
  if (w)
    g_string_append_printf (w, "[%s] %s: %s\n", group, key, e->message);
}

static void
get_str (GKeyFile *kf, const char *g, const char *k, char **dst)
{
  char *v = g_key_file_get_string (kf, g, k, NULL);
  if (v) {
    g_free (*dst);
    *dst = g_strstrip (v);
  }
}

static void
get_bool (GKeyFile *kf, const char *g, const char *k, gboolean *dst, GString *w)
{
  g_autoptr (GError) e = NULL;
  gboolean v;
  if (!g_key_file_has_key (kf, g, k, NULL))
    return;
  v = g_key_file_get_boolean (kf, g, k, &e);
  if (e)
    warn (w, g, k, e);
  else
    *dst = v;
}

static void
get_uint (GKeyFile *kf, const char *g, const char *k, guint *dst, guint max, GString *w)
{
  g_autoptr (GError) e = NULL;
  int v;
  if (!g_key_file_has_key (kf, g, k, NULL))
    return;
  v = g_key_file_get_integer (kf, g, k, &e);
  if (!e && (v < 0 || (guint) v > max))
    e = g_error_new (G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "out of range (0-%u)", max);
  if (e)
    warn (w, g, k, e);
  else
    *dst = v;
}

static void
get_double (GKeyFile *kf, const char *g, const char *k, double *dst, double min, double max, GString *w)
{
  g_autoptr (GError) e = NULL;
  double v;
  if (!g_key_file_has_key (kf, g, k, NULL))
    return;
  v = g_key_file_get_double (kf, g, k, &e);
  if (!e && (v < min || v > max))
    e = g_error_new (G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "out of range (%g-%g)", min, max);
  if (e)
    warn (w, g, k, e);
  else
    *dst = v;
}

void
kb_config_merge_keyfile (KbConfig *c, GKeyFile *kf, GString *w)
{
  g_autoptr (GError) e = NULL;

  get_str (kf, G_GENERAL, "home", &c->home);
  get_str (kf, G_GENERAL, "search-url", &c->search_url);
  get_str (kf, G_GENERAL, "user-agent", &c->user_agent);
  get_str (kf, G_GENERAL, "flash_player", &c->flash_player);
  get_uint (kf, G_GENERAL, "viewport-width", &c->viewport_width, 4096, w);
  get_uint (kf, G_GENERAL, "minimum-font-size", &c->minimum_font_size, 72, w);
  get_bool (kf, G_GENERAL, "load-images", &c->load_images, w);
  get_bool (kf, G_GENERAL, "javascript", &c->javascript, w);
  get_uint (kf, G_GENERAL, "max-tabs", &c->max_tabs, 32, w);
  get_uint (kf, G_GENERAL, "history-size", &c->history_size, 100000, w);
  get_double (kf, G_GENERAL, "scroll-step", &c->scroll_step, 0.1, 1.0, w);
  get_bool (kf, G_GENERAL, "decorated", &c->decorated, w);
  get_bool (kf, G_GENERAL, "fullscreen", &c->fullscreen, w);
  get_bool (kf, G_GENERAL, "system-softkeys", &c->system_softkeys, w);
  get_uint (kf, G_RENDER, "web-process-memory-limit", &c->web_memory_limit, 65536, w);
  get_bool (kf, G_RENDER, "hardware-acceleration", &c->hardware_acceleration, w);
  get_bool (kf, G_RENDER, "software-rendering", &c->software_rendering, w);
  get_double (kf, G_POINTER, "speed", &c->pointer_speed, 1, 10000, w);
  get_double (kf, G_POINTER, "max-speed", &c->pointer_max_speed, 1, 10000, w);
  get_double (kf, G_POINTER, "acceleration", &c->pointer_accel, 0, 100000, w);
  if (c->max_tabs < 1)
    c->max_tabs = 1;

  if (!kb_keymap_load_keyfile (c->keymap, kf, G_KEYS, &e) && w)
    g_string_append_printf (w, "[keys] %s\n", e->message);
}

static void
merge_file (KbConfig *c, const char *path, GString *w)
{
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autoptr (GError) e = NULL;

  if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, &e)) {
    if (!g_error_matches (e, G_FILE_ERROR, G_FILE_ERROR_NOENT) && w)
      g_string_append_printf (w, "%s: %s\n", path, e->message);
    return;
  }
  kb_config_merge_keyfile (c, kf, w);
}

KbConfig *
kb_config_load (const char *extra_path, GString *w)
{
  KbConfig *c = kb_config_new_default ();
  const char *const *dirs = g_get_system_config_dirs ();
  int n = 0;

  while (dirs[n])
    n++;
  /* XDG_CONFIG_DIRS lists the most important directory first. */
  for (int i = n - 1; i >= 0; i--) {
    g_autofree char *p = g_build_filename (dirs[i], "keypad-browser", "config.ini", NULL);
    merge_file (c, p, w);
  }
  {
    g_autofree char *p = g_build_filename (g_get_user_config_dir (), "keypad-browser", "config.ini", NULL);
    merge_file (c, p, w);
  }
  if (extra_path)
    merge_file (c, extra_path, w);
  return c;
}

static gboolean
has_scheme (const char *s)
{
  const char *colon = strchr (s, ':');
  if (!colon || colon == s)
    return FALSE;
  for (const char *p = s; p < colon; p++)
    if (!g_ascii_isalnum (*p) && *p != '+' && *p != '-' && *p != '.')
      return FALSE;
  /* "localhost:8080" has no scheme: a port follows. */
  if (g_ascii_isdigit (colon[1]))
    return FALSE;
  return TRUE;
}

char *
kb_input_to_url (const char *input, const char *search_url)
{
  g_autofree char *s = g_strstrip (g_strdup (input ? input : ""));
  g_autofree char *q = NULL;
  const char *tmpl = search_url && *search_url ? search_url : "https://html.duckduckgo.com/html/?q=%s";
  const char *pct;

  if (!*s)
    return NULL;
  if (!strchr (s, ' ')) {
    if (has_scheme (s)) {
      static const char *const known[] = { "http:", "https:", "file:", "about:", "data:", "keypad:", "view-source:", NULL };
      for (int i = 0; known[i]; i++)
        if (g_ascii_strncasecmp (s, known[i], strlen (known[i])) == 0)
          return g_steal_pointer (&s);
    }
    /* Looks like a host name: has a dot (not at the ends) or is localhost. */
    const char *slash = strchr (s, '/');
    g_autofree char *host = g_strndup (s, slash ? (gsize) (slash - s) : strlen (s));
    char *colon = strchr (host, ':');
    if (colon)
      *colon = 0;
    if (g_ascii_strcasecmp (host, "localhost") == 0 ||
        (strchr (host, '.') && host[0] != '.' && host[strlen (host) - 1] != '.'))
      return g_strconcat (g_ascii_strcasecmp (host, "localhost") == 0 ? "http://" : "https://", s, NULL);
  }

  q = g_uri_escape_string (s, NULL, FALSE);
  pct = strstr (tmpl, "%s");
  if (!pct)
    return g_strconcat (tmpl, q, NULL);
  return g_strdup_printf ("%.*s%s%s", (int) (pct - tmpl), tmpl, q, pct + 2);
}
