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

gboolean
kb_flash_is_http_url (const char *uri)
{
  if (!uri)
    return FALSE;
  for (const char *p = uri; *p; p++)
    if (g_ascii_isspace (*p) || g_ascii_iscntrl (*p) || *p == '\\')
      return FALSE;

  g_autoptr (GUri) parsed = g_uri_parse (uri, G_URI_FLAGS_ENCODED, NULL);
  const char *host = parsed ? g_uri_get_host (parsed) : NULL;
  const char *scheme = parsed ? g_uri_get_scheme (parsed) : NULL;
  return host && *host && (!g_strcmp0 (scheme, "http") || !g_strcmp0 (scheme, "https"));
}
