/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-store.c - bookmarks and history kept in plain tab-separated files */
#include "kb-store.h"

#include <errno.h>
#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>

struct _KbStore {
  char *path;
  guint max_entries;
  GPtrArray *entries; /* KbEntry*, newest first */
};

static void
entry_free (gpointer p)
{
  KbEntry *e = p;
  g_free (e->url);
  g_free (e->title);
  g_free (e);
}

static char *
clean_field (const char *s)
{
  char *r = g_strdup (s ? s : "");
  for (char *p = r; *p; p++)
    if (*p == '\t' || *p == '\n' || *p == '\r')
      *p = ' ';
  return g_strstrip (r);
}

KbStore *
kb_store_new (const char *path, guint max_entries)
{
  KbStore *s = g_new0 (KbStore, 1);
  s->path = g_strdup (path);
  s->max_entries = max_entries;
  s->entries = g_ptr_array_new_with_free_func (entry_free);
  return s;
}

void
kb_store_free (KbStore *store)
{
  if (!store)
    return;
  g_ptr_array_unref (store->entries);
  g_free (store->path);
  g_free (store);
}

static void
trim (KbStore *store)
{
  if (store->max_entries && store->entries->len > store->max_entries)
    g_ptr_array_set_size (store->entries, store->max_entries);
}

gboolean
kb_store_load (KbStore *store, GError **error)
{
  g_autofree char *data = NULL;
  g_auto (GStrv) lines = NULL;
  g_autoptr (GError) e = NULL;

  g_ptr_array_set_size (store->entries, 0);
  if (!g_file_get_contents (store->path, &data, NULL, &e)) {
    if (g_error_matches (e, G_FILE_ERROR, G_FILE_ERROR_NOENT))
      return TRUE;
    g_propagate_error (error, g_steal_pointer (&e));
    return FALSE;
  }
  /* The file is stored oldest first so that appending stays cheap. */
  lines = g_strsplit (data, "\n", -1);
  for (int i = 0; lines[i]; i++) {
    g_auto (GStrv) f = NULL;
    KbEntry *ent;

    if (!*lines[i] || lines[i][0] == '#')
      continue;
    f = g_strsplit (lines[i], "\t", 3);
    if (!f[0] || !f[1] || !*f[1])
      continue;
    ent = g_new0 (KbEntry, 1);
    ent->time = g_ascii_strtoll (f[0], NULL, 10);
    ent->url = g_strdup (f[1]);
    ent->title = g_strdup (f[2] ? f[2] : "");
    g_ptr_array_insert (store->entries, 0, ent);
  }
  trim (store);
  return TRUE;
}

gboolean
kb_store_save (KbStore *store, GError **error)
{
  g_autoptr (GString) out = g_string_new (NULL);
  g_autofree char *dir = g_path_get_dirname (store->path);

  for (int i = store->entries->len - 1; i >= 0; i--) {
    KbEntry *e = g_ptr_array_index (store->entries, i);
    g_string_append_printf (out, "%" G_GINT64_FORMAT "\t%s\t%s\n", e->time, e->url, e->title);
  }
  if (g_mkdir_with_parents (dir, 0700) < 0) {
    g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                 "cannot create %s", dir);
    return FALSE;
  }
  return g_file_set_contents (store->path, out->str, out->len, error);
}

guint
kb_store_length (const KbStore *store)
{
  return store->entries->len;
}

const KbEntry *
kb_store_get (const KbStore *store, guint index)
{
  if (index >= store->entries->len)
    return NULL;
  return g_ptr_array_index (store->entries, index);
}

int
kb_store_find (const KbStore *store, const char *url)
{
  for (guint i = 0; i < store->entries->len; i++) {
    KbEntry *e = g_ptr_array_index (store->entries, i);
    if (g_strcmp0 (e->url, url) == 0)
      return i;
  }
  return -1;
}

void
kb_store_add (KbStore *store, const char *url, const char *title,
              gint64 time, gboolean unique)
{
  KbEntry *e;

  if (!url || !*url)
    return;
  if (unique) {
    int i = kb_store_find (store, url);
    if (i >= 0)
      g_ptr_array_remove_index (store->entries, i);
  }
  e = g_new0 (KbEntry, 1);
  e->url = clean_field (url);
  e->title = clean_field (title);
  e->time = time;
  g_ptr_array_insert (store->entries, 0, e);
  trim (store);
}

void
kb_store_remove (KbStore *store, guint index)
{
  if (index < store->entries->len)
    g_ptr_array_remove_index (store->entries, index);
}

void
kb_store_clear (KbStore *store)
{
  g_ptr_array_set_size (store->entries, 0);
}

GArray *
kb_store_search (const KbStore *store, const char *query, guint limit)
{
  GArray *res = g_array_new (FALSE, FALSE, sizeof (guint));
  g_autofree char *q = g_utf8_casefold (query ? query : "", -1);
  g_auto (GStrv) words = g_strsplit_set (q, " \t", -1);

  for (guint i = 0; i < store->entries->len; i++) {
    KbEntry *e = g_ptr_array_index (store->entries, i);
    g_autofree char *u = g_utf8_casefold (e->url, -1);
    g_autofree char *t = g_utf8_casefold (e->title, -1);
    gboolean ok = TRUE;

    for (int w = 0; words[w] && ok; w++)
      if (*words[w] && !strstr (u, words[w]) && !strstr (t, words[w]))
        ok = FALSE;
    if (ok)
      g_array_append_val (res, i);
    if (limit && res->len >= limit)
      break;
  }
  return res;
}
