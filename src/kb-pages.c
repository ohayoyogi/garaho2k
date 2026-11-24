/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-pages.c - built-in HTML pages (start, errors) */
#include "config.h"
#include "kb-pages.h"

#include <glib/gi18n.h>

/* Small, readable pages: they must work at 192 CSS px and without images. */
static const char page_style[] =
  "<meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
  "<style>"
  "body{font:16px/1.4 sans-serif;margin:8px;color:#202124;background:#fff;word-wrap:break-word}"
  "h1{font-size:1.15em;margin:.2em 0 .5em}"
  "h1.bad{color:#b3261e}"
  "p{margin:.4em 0}"
  ".url{color:#5f6368;font-size:.85em;word-break:break-all}"
  "ul{padding-left:1.1em}li{margin:.35em 0}"
  "a{color:#1a56c4}"
  ".hint{color:#5f6368;font-size:.85em}"
  "kbd{border:1px solid #9aa0a6;border-radius:3px;padding:0 3px;font:inherit}"
  "@media (prefers-color-scheme:dark){body{background:#1f1f1f;color:#e3e3e3}a{color:#8ab4f8}.url,.hint{color:#9aa0a6}h1.bad{color:#f2b8b5}}"
  "</style>";

static char *
esc (const char *s)
{
  return g_markup_escape_text (s ? s : "", -1);
}

char *
kb_page_start (KbStore *bookmarks, const char *address_key, const char *bookmarks_key)
{
  GString *h = g_string_new ("<!doctype html><html><head>");
  g_autofree char *title = esc (_("Start"));
  g_autofree char *heading = esc (_("Bookmarks"));
  g_autofree char *akey = esc (address_key ? address_key : "");
  g_autofree char *bkey = esc (bookmarks_key ? bookmarks_key : "");
  guint n = bookmarks ? kb_store_length (bookmarks) : 0;

  g_string_append (h, page_style);
  g_string_append_printf (h, "<title>%s</title></head><body>", title);
  if (*akey) {
    /* Escape the sentence, then put the key markup into it. */
    g_autofree char *t = g_strdup_printf (_("Press %s to type an address or search words."), "KBKEY");
    g_autofree char *te = esc (t);
    g_autoptr (GString) line = g_string_new (te);
    g_autofree char *kbd = g_strdup_printf ("<kbd>%s</kbd>", akey);
    g_string_replace (line, "KBKEY", kbd, 1);
    g_string_append_printf (h, "<p class='hint'>%s</p>", line->str);
  }
  g_string_append_printf (h, "<h1>%s</h1><ul>", heading);
  for (guint i = 0; i < n && i < 50; i++) {
    const KbEntry *e = kb_store_get (bookmarks, i);
    g_autofree char *u = esc (e->url);
    g_autofree char *t = esc (e->title && *e->title ? e->title : e->url);
    g_string_append_printf (h, "<li><a href='%s'>%s</a></li>", u, t);
  }
  g_string_append (h, "</ul>");
  if (n == 0) {
    g_autofree char *t = esc (_("No bookmarks yet. Open the menu and choose \"Add bookmark\"."));
    g_string_append_printf (h, "<p class='hint'>%s</p>", t);
  } else if (*bkey) {
    g_autofree char *t = esc (_("All bookmarks:"));
    g_string_append_printf (h, "<p class='hint'>%s <kbd>%s</kbd></p>", t, bkey);
  }
  g_string_append (h, "</body></html>");
  return g_string_free (h, FALSE);
}

char *
kb_page_error (const char *uri, const GError *error, const char *reload_key)
{
  g_autofree char *title = esc (_("Cannot open the page"));
  g_autofree char *u = esc (uri);
  g_autofree char *msg = esc (error ? error->message : "");
  g_autofree char *hint = NULL;
  g_autofree char *tryagain = NULL;

  if (reload_key && *reload_key)
    tryagain = g_strdup_printf (_("Press %s to try again."), reload_key);
  else
    tryagain = g_strdup (_("Reload to try again."));
  hint = esc (tryagain);
  return g_strdup_printf ("<!doctype html><html><head>%s<title>%s</title></head><body>"
                          "<h1 class='bad'>%s</h1><p class='url'>%s</p><p>%s</p>"
                          "<p class='hint'>%s</p></body></html>",
                          page_style, title, title, u, msg, hint);
}

char *
kb_tls_errors_describe (GTlsCertificateFlags f)
{
  GString *s = g_string_new (NULL);
#define ADD(flag, text) if (f & (flag)) g_string_append_printf (s, "%s\n", text)
  ADD (G_TLS_CERTIFICATE_UNKNOWN_CA, _("The certificate is not signed by a trusted authority."));
  ADD (G_TLS_CERTIFICATE_BAD_IDENTITY, _("The certificate belongs to a different site."));
  ADD (G_TLS_CERTIFICATE_NOT_ACTIVATED, _("The certificate is not valid yet (check the phone's clock)."));
  ADD (G_TLS_CERTIFICATE_EXPIRED, _("The certificate has expired (or the phone's clock is wrong)."));
  ADD (G_TLS_CERTIFICATE_REVOKED, _("The certificate has been revoked."));
  ADD (G_TLS_CERTIFICATE_INSECURE, _("The certificate uses insecure cryptography."));
  ADD (G_TLS_CERTIFICATE_GENERIC_ERROR, _("The certificate could not be checked."));
#undef ADD
  if (s->len == 0)
    g_string_append_printf (s, "%s\n", _("The certificate could not be checked."));
  g_string_truncate (s, s->len - 1);
  return g_string_free (s, FALSE);
}

char *
kb_page_tls_error (const char *uri, GTlsCertificateFlags errors)
{
  g_autofree char *title = esc (_("Certificate error"));
  g_autofree char *lead = esc (_("The connection to this site is not private. Someone could be reading or changing the page."));
  g_autofree char *u = esc (uri);
  g_autofree char *reasons = kb_tls_errors_describe (errors);
  g_auto (GStrv) lines = g_strsplit (reasons, "\n", -1);
  g_autofree char *advice = esc (_("Go back. Only if you trust this network and site, open the menu and choose \"Continue anyway (unsafe)\"."));
  GString *li = g_string_new (NULL);

  for (int i = 0; lines[i]; i++) {
    g_autofree char *l = esc (lines[i]);
    g_string_append_printf (li, "<li>%s</li>", l);
  }
  char *res = g_strdup_printf ("<!doctype html><html><head>%s<title>%s</title></head><body>"
                               "<h1 class='bad'>&#9888; %s</h1><p class='url'>%s</p><p>%s</p>"
                               "<ul>%s</ul><p class='hint'>%s</p></body></html>",
                               page_style, title, title, u, lead, li->str, advice);
  g_string_free (li, TRUE);
  return res;
}

char *
kb_page_crashed (const char *uri, gboolean out_of_memory, const char *reload_key)
{
  g_autofree char *title = esc (out_of_memory ? _("The page used too much memory")
                                              : _("The page stopped working"));
  g_autofree char *u = esc (uri);
  g_autofree char *t = reload_key && *reload_key ? g_strdup_printf (_("Press %s to try again."), reload_key)
                                                 : g_strdup (_("Reload to try again."));
  g_autofree char *hint = esc (t);
  g_autofree char *tip = esc (out_of_memory ? _("Turning images off in the menu can help.") : "");
  return g_strdup_printf ("<!doctype html><html><head>%s<title>%s</title></head><body>"
                          "<h1 class='bad'>%s</h1><p class='url'>%s</p><p class='hint'>%s</p>"
                          "<p class='hint'>%s</p></body></html>",
                          page_style, title, title, u, hint, tip);
}
