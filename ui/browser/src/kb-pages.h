/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-pages.h - built-in HTML pages (start, errors) */
#pragma once

#include <gio/gio.h>
#include "kb-store.h"

G_BEGIN_DECLS

char *kb_page_start (KbStore *bookmarks, const char *address_key, const char *bookmarks_key);
char *kb_page_error (const char *uri, const GError *error, const char *reload_key);
char *kb_page_tls_error (const char *uri, GTlsCertificateFlags errors);
char *kb_page_crashed (const char *uri, gboolean out_of_memory, const char *reload_key);
/* Human readable list of certificate problems, one per line. */
char *kb_tls_errors_describe (GTlsCertificateFlags errors);

G_END_DECLS
