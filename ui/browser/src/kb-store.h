/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-store.h - bookmarks and history kept in plain tab-separated files */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
  char *url;
  char *title;
  gint64 time; /* seconds since the epoch; 0 when unknown */
} KbEntry;

typedef struct _KbStore KbStore;

/* A list of entries backed by @path (created on the first save).
 * The file format is one entry per line: "time<TAB>url<TAB>title".
 * Tabs and newlines inside fields are replaced by spaces.
 * @max_entries: 0 for no limit; otherwise the oldest entries are dropped. */
KbStore       *kb_store_new (const char *path, guint max_entries);
void           kb_store_free (KbStore *store);

gboolean       kb_store_load (KbStore *store, GError **error);
gboolean       kb_store_save (KbStore *store, GError **error);

guint          kb_store_length (const KbStore *store);
/* Index 0 is the newest entry. */
const KbEntry *kb_store_get (const KbStore *store, guint index);
int            kb_store_find (const KbStore *store, const char *url);

/* Adds an entry at the top. With @unique, an entry with the same URL is moved
 * to the top (and its title updated) instead of being duplicated. */
void           kb_store_add (KbStore *store, const char *url, const char *title,
                             gint64 time, gboolean unique);
void           kb_store_remove (KbStore *store, guint index);
void           kb_store_clear (KbStore *store);

/* Entries whose URL or title contains every word of @query (case-insensitive),
 * newest first, at most @limit (0 = all).  Returns indexes. */
GArray        *kb_store_search (const KbStore *store, const char *query, guint limit);

G_END_DECLS
