/* SPDX-License-Identifier: GPL-3.0-or-later */
/* main.c - command line, rendering environment and application start */
#include "config.h"

#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <locale.h>
#include <stdio.h>

#include "kb-config.h"
#include "kb-window.h"

static KbConfig *config;
static KbTestOptions test;
static char *opt_size;
static char **opt_uris;
static KbWindow *window;

/* Keep everything on the CPU. Set only what the user has not set already,
 * so that each variable can still be overridden from the environment. */
static void
force_software_rendering (void)
{
  static const char *const vars[][2] = {
    { "GSK_RENDERER", "cairo" },               /* GTK draws with cairo */
    { "GDK_DISABLE", "gl,vulkan,dmabuf" },     /* GTK opens no GPU context */
    { "LIBGL_ALWAYS_SOFTWARE", "1" },          /* Mesa: llvmpipe for any EGL */
    { "GALLIUM_DRIVER", "llvmpipe" },
    { "WEBKIT_DMABUF_RENDERER_FORCE_SHM", "1" }, /* page buffers in shared memory */
    { "WEBKIT_DMABUF_RENDERER_DISABLE_GBM", "1" },
    { "WEBKIT_WEBGL_DISABLE_GBM", "1" },
    { "WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1" }, /* Skia paints on the CPU */
  };
  for (gsize i = 0; i < G_N_ELEMENTS (vars); i++)
    g_setenv (vars[i][0], vars[i][1], FALSE);
}

static void
activate (GApplication *app, gpointer data)
{
  if (!window) {
    window = kb_window_new (GTK_APPLICATION (app), config, &test);
    if (opt_size) {
      int w = 0, h = 0;
      if (sscanf (opt_size, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
        gtk_window_set_default_size (GTK_WINDOW (window), w, h);
    }
    kb_window_open (window, opt_uris && opt_uris[0] ? opt_uris[0] : config->home);
  }
  gtk_window_present (GTK_WINDOW (window));
}

static void
open_files (GApplication *app, GFile **files, int n, const char *hint, gpointer data)
{
  activate (app, NULL);
  if (n > 0) {
    g_autofree char *uri = g_file_get_uri (files[0]);
    kb_window_open (window, uri);
  }
}

int
main (int argc, char **argv)
{
  g_autofree char *opt_config = NULL;
  g_autofree char *opt_actions = NULL;
  gboolean opt_version = FALSE, opt_new = FALSE;
  int opt_delay = 0;
  g_autoptr (GError) error = NULL;
  g_autoptr (GString) warnings = g_string_new (NULL);
  GOptionEntry entries[] = {
    { "config", 'c', 0, G_OPTION_ARG_FILENAME, &opt_config, N_("Read settings from FILE as well"), N_("FILE") },
    { "size", 0, 0, G_OPTION_ARG_STRING, &opt_size, N_("Initial window size, e.g. 240x320"), N_("WxH") },
    { "new-instance", 0, 0, G_OPTION_ARG_NONE, &opt_new, N_("Do not reuse a running browser"), NULL },
    { "run-actions", 0, 0, G_OPTION_ARG_STRING, &opt_actions,
      N_("Testing: after the first page loads, run these comma-separated actions and quit"), N_("LIST") },
    { "action-delay", 0, 0, G_OPTION_ARG_INT, &opt_delay, N_("Testing: milliseconds between actions"), N_("MS") },
    { "print-focus", 0, 0, G_OPTION_ARG_NONE, &test.print_focus, N_("Testing: print the focused element after each action"), NULL },
    { "print-timing", 0, 0, G_OPTION_ARG_NONE, &test.print_timing, N_("Testing: print page load timings"), NULL },
    { "version", 0, 0, G_OPTION_ARG_NONE, &opt_version, N_("Show the version"), NULL },
    { G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &opt_uris, NULL, N_("[URL]") },
    { NULL }
  };
  g_autoptr (GOptionContext) oc = NULL;
  g_autoptr (GtkApplication) app = NULL;
  int status;

  setlocale (LC_ALL, "");
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  oc = g_option_context_new (NULL);
  g_option_context_set_summary (oc, _("A web browser for phones with a keypad."));
  g_option_context_add_main_entries (oc, entries, GETTEXT_PACKAGE);
  if (!g_option_context_parse (oc, &argc, &argv, &error)) {
    g_printerr ("%s\n", error->message);
    return 2;
  }
  if (opt_version) {
    printf ("keypad-browser %s\n", PACKAGE_VERSION);
    return 0;
  }

  /* Settings decide the rendering environment, so they are read before
   * GTK starts. */
  config = kb_config_load (opt_config, warnings);
  if (warnings->len)
    g_printerr ("keypad-browser: config: %s", warnings->str);
  if (config->software_rendering)
    force_software_rendering ();

  if (opt_actions) {
    test.run_actions = g_strsplit (opt_actions, ",", -1);
    test.action_delay = opt_delay > 0 ? opt_delay : 800;
    opt_new = TRUE;
  }

  app = gtk_application_new ("io.github.keypad_browser.KeypadBrowser",
                             G_APPLICATION_HANDLES_OPEN |
                             (opt_new ? G_APPLICATION_NON_UNIQUE : G_APPLICATION_DEFAULT_FLAGS));
  g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
  g_signal_connect (app, "open", G_CALLBACK (open_files), NULL);
  {
    /* URLs were already taken by the option parser. */
    char *av[] = { argv[0], NULL };
    status = g_application_run (G_APPLICATION (app), 1, av);
  }
  g_strfreev (test.run_actions);
  g_strfreev (opt_uris);
  g_free (opt_size);
  kb_config_free (config);
  return status;
}
