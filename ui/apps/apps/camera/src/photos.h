#pragma once
#include <cairo.h>
#include <gio/gio.h>

/* The photos of a directory (JPEG and PNG paths), oldest first: by date, then by name. */
GPtrArray *photos_list(const char *directory);
/* The place of path in the list, or -1. */
int photos_find(GPtrArray *photos, const char *path);
/* Read a photo turned upright, at most width x height pixels (never enlarged). */
cairo_surface_t *photo_read(const char *path, int width, int height, GError **error);
/* The same in a thread; photo_read_finish returns the picture. */
void photo_read_async(const char *path, int width, int height, GCancellable *cancellable,
                      GAsyncReadyCallback callback, gpointer data);
cairo_surface_t *photo_read_finish(GAsyncResult *result, GError **error);
