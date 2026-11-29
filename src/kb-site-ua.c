/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb-site-ua.h"

/* Late-2000s handset UA formats; terminal identifiers are deliberately omitted. */
static const char *const presets[] = {
  NULL,
  /* Kyocera au EZweb: KDDI model, UP.Browser and MMP versions. */
  "KDDI-KC3Z UP.Browser/6.2_7.2.7.1.K.4.305 (GUI) MMP/2.0",
  /* DoCoMo i-mode: model, cache, browser and display dimensions. */
  "DoCoMo/2.0 P905i(c100;TB;W24H15)",
  /* SoftBank NetFront: model and software version, without serial field. */
  "SoftBank/1.0/945SH/SHJ001 Browser/NetFront/3.5 Profile/MIDP-2.0 Configuration/CLDC-1.1"
};

char *
kb_site_ua_host (const char *uri)
{
  g_autoptr (GUri) parsed = uri ? g_uri_parse (uri, G_URI_FLAGS_NONE, NULL) : NULL;
  const char *host, *scheme;
  if (!parsed || !(scheme = g_uri_get_scheme (parsed)) ||
      (g_ascii_strcasecmp (scheme, "http") && g_ascii_strcasecmp (scheme, "https")) ||
      !(host = g_uri_get_host (parsed)) || !*host)
    return NULL;
  return g_ascii_strdown (host, -1);
}

KbUa
kb_site_ua_get (KbStore *store, const char *uri)
{
  g_autofree char *host = kb_site_ua_host (uri);
  int i = host ? kb_store_find (store, host) : -1;
  const KbEntry *entry = i >= 0 ? kb_store_get (store, i) : NULL;
  if (entry) {
    for (int n = 1; n < KB_UA_COUNT; n++)
      if (!g_strcmp0 (entry->title, n == KB_UA_AU ? "au" : n == KB_UA_DOCOMO ? "docomo" : "softbank"))
        return n;
  }
  return KB_UA_DEFAULT;
}

void
kb_site_ua_set (KbStore *store, const char *uri, KbUa ua)
{
  g_autofree char *host = kb_site_ua_host (uri);
  int i;
  if (!host || ua < KB_UA_DEFAULT || ua >= KB_UA_COUNT)
    return;
  i = kb_store_find (store, host);
  if (i >= 0)
    kb_store_remove (store, i);
  if (ua != KB_UA_DEFAULT)
    kb_store_add (store, host, ua == KB_UA_AU ? "au" : ua == KB_UA_DOCOMO ? "docomo" : "softbank", 0, TRUE);
}

const char *
kb_site_ua_string (KbStore *store, const char *uri, const char *fallback)
{
  KbUa ua = kb_site_ua_get (store, uri);
  return ua == KB_UA_DEFAULT ? fallback : presets[ua];
}
