/*
 * This file is part of bananui-shell.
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

#define G_LOG_DOMAIN "bsh-shell-ini"

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "shell_ini.h"

char *
bsh_shell_ini_path (void)
{
  g_autofree char *user = g_build_filename (g_get_user_config_dir (), "bananui", "shell.ini", NULL);

  if (g_file_test (user, G_FILE_TEST_EXISTS))
    return g_steal_pointer (&user);
  return g_strdup ("/etc/bananui/shell.ini");
}

static GKeyFile *
load (void)
{
  g_autofree char *path = bsh_shell_ini_path ();
  GKeyFile *file = g_key_file_new ();

  g_key_file_load_from_file (file, path, G_KEY_FILE_NONE, NULL);
  return file;
}

gboolean
bsh_shell_ini_get_boolean (const char *group, const char *key, gboolean fallback)
{
  g_autoptr(GKeyFile) file = load ();
  g_autoptr(GError) error = NULL;
  gboolean value = g_key_file_get_boolean (file, group, key, &error);

  return error ? fallback : value;
}

char *
bsh_shell_ini_get_string (const char *group, const char *key)
{
  g_autoptr(GKeyFile) file = load ();
  char *value = g_key_file_get_string (file, group, key, NULL);

  if (value)
    g_strstrip (value);
  return value;
}

/* As the settings app writes it: under a lock on a companion file (the file itself is
 * replaced), keeping comments, and atomically. */
gboolean
bsh_shell_ini_set (const char *group, const char *key, const char *value, GError **error)
{
  g_autofree char *path = bsh_shell_ini_path ();
  g_autofree char *dir = g_path_get_dirname (path);
  g_autofree char *lock = g_strconcat (path, ".lock", NULL);
  g_autoptr(GKeyFile) file = NULL;
  g_autoptr(GError) local = NULL;
  g_autofree char *data = NULL;
  gboolean ok = FALSE;
  struct stat st;
  gsize len;
  int fd;

  if (g_mkdir_with_parents (dir, 0755) < 0 ||
      (fd = open (lock, O_CREAT | O_RDWR | O_CLOEXEC, 0600)) < 0) {
    g_set_error_literal (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                         g_strerror (errno));
    return FALSE;
  }
  if (flock (fd, LOCK_EX) < 0) {
    g_set_error_literal (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                         g_strerror (errno));
    close (fd);
    return FALSE;
  }
  file = g_key_file_new ();
  if (!g_key_file_load_from_file (file, path,
                                  G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS,
                                  &local) &&
      !g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
    g_propagate_error (error, g_steal_pointer (&local));
  } else {
    g_key_file_set_string (file, group, key, value);
    data = g_key_file_to_data (file, &len, error);
    ok = data && g_file_set_contents_full (path, data, len,
                                           G_FILE_SET_CONTENTS_CONSISTENT |
                                           G_FILE_SET_CONTENTS_DURABLE,
                                           stat (path, &st) == 0 ? (st.st_mode & 0777) : 0644,
                                           error);
  }
  flock (fd, LOCK_UN);
  close (fd);
  return ok;
}
