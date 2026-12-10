#pragma once
#include <glib.h>

static inline char *sys_path(const char *override, const char *name)
{
    const char *path = override ? g_getenv(override) : NULL;
    const char *dir = g_getenv("BANANUI_SYS_DIR");
    if (path && *path) return g_strdup(path);
    /* Keep the old bridge path when an older supervisor is running. */
    if (!dir || !*dir)
        dir = g_file_test("/run/bananui-sys", G_FILE_TEST_IS_DIR) ? "/run/bananui-sys" : "/run/bananui";
    return g_build_filename(dir, name, NULL);
}
