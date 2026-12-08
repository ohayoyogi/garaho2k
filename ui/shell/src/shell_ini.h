#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* shell.ini: the user's (~/.config/bananui/shell.ini) if it exists, else the system's
 * (/etc/bananui/shell.ini), as the settings app chooses. */
char     *bsh_shell_ini_path        (void);
gboolean  bsh_shell_ini_get_boolean (const char *group,
                                     const char *key,
                                     gboolean    fallback);
char     *bsh_shell_ini_get_string  (const char *group,
                                     const char *key);
gboolean  bsh_shell_ini_set         (const char  *group,
                                     const char  *key,
                                     const char  *value,
                                     GError     **error);

G_END_DECLS
