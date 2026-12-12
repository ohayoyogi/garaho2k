/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb-flash.h"

#include <string.h>

gboolean
kb_flash_is_response (const char *uri, const char *mime, gboolean supported)
{
  if (mime && (g_ascii_strcasecmp (mime, "application/x-shockwave-flash") == 0 ||
               g_ascii_strcasecmp (mime, "application/futuresplash") == 0))
    return TRUE;
  if (!uri || (supported && (!mime || g_ascii_strcasecmp (mime, "application/octet-stream") != 0)))
    return FALSE;

  g_autoptr (GUri) parsed = g_uri_parse (uri, G_URI_FLAGS_ENCODED, NULL);
  const char *path = parsed ? g_uri_get_path (parsed) : "";
  gsize len = strlen (path);
  return len >= 4 && g_ascii_strcasecmp (path + len - 4, ".swf") == 0;
}

char *
kb_flash_dup_query (const char *uri)
{
  if (!uri)
    return NULL;

  const char *query = strpbrk (uri, "?#");
  if (!query || *query != '?')
    return NULL;
  query++;
  gsize len = strcspn (query, "#");
  return len ? g_strndup (query, len) : NULL;
}
