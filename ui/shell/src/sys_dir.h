#pragma once
#include <glib.h>

static inline char *bsh_sys_path(const char *override, const char *name)
{
  const char *path = g_getenv(override);
  const char *dir = g_getenv("BANANUI_SYS_DIR");
  if (path && *path)
    return g_strdup(path);
  /* Keep working with older supervisors that use the session runtime directory. */
  if (!dir || !*dir)
    dir = g_file_test("/run/bananui-sys", G_FILE_TEST_IS_DIR)
        ? "/run/bananui-sys" : g_get_user_runtime_dir();
  return g_build_filename(dir, name, NULL);
}
