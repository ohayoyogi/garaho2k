#include "photos.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

typedef struct { char *path; gint64 seconds; long nanoseconds; } Photo;

static void photo_free(gpointer data)
{
    Photo *photo = data; g_free(photo->path); g_free(photo);
}
static gint by_date(gconstpointer a, gconstpointer b)
{
    const Photo *x = *(Photo *const *)a, *y = *(Photo *const *)b;
    if (x->seconds != y->seconds) return x->seconds < y->seconds ? -1 : 1;
    if (x->nanoseconds != y->nanoseconds) return x->nanoseconds < y->nanoseconds ? -1 : 1;
    return strcmp(x->path, y->path);
}
static gboolean photo_name(const char *name)
{
    /* Hidden: a photo that is still being written */
    if (*name == '.') return FALSE;
    g_autofree char *lower = g_ascii_strdown(name, -1);
    return g_str_has_suffix(lower, ".jpg") || g_str_has_suffix(lower, ".jpeg") || g_str_has_suffix(lower, ".png");
}
GPtrArray *photos_list(const char *directory)
{
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    g_autoptr(GDir) dir = g_dir_open(directory, 0, NULL);
    if (!dir) return paths;
    g_autoptr(GPtrArray) found = g_ptr_array_new_with_free_func(photo_free);
    const char *name;
    while ((name = g_dir_read_name(dir))) {
        if (!photo_name(name)) continue;
        g_autofree char *path = g_build_filename(directory, name, NULL);
        struct stat st;
        if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        Photo *photo = g_new0(Photo, 1);
        photo->path = g_steal_pointer(&path);
        photo->seconds = st.st_mtim.tv_sec; photo->nanoseconds = st.st_mtim.tv_nsec;
        g_ptr_array_add(found, photo);
    }
    g_ptr_array_sort(found, by_date);
    for (guint i = 0; i < found->len; i++)
        g_ptr_array_add(paths, g_steal_pointer(&((Photo *)g_ptr_array_index(found, i))->path));
    return paths;
}
int photos_find(GPtrArray *photos, const char *path)
{
    for (guint i = 0; path && i < photos->len; i++)
        if (g_str_equal(g_ptr_array_index(photos, i), path)) return i;
    return -1;
}
cairo_surface_t *photo_read(const char *path, int width, int height, GError **error)
{
    int w = 0, h = 0;
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size > 32 * 1024 * 1024 || !gdk_pixbuf_get_file_info(path, &w, &h) ||
        w <= 0 || h <= 0 || (guint64)w * h > 64000000) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "この写真は表示できません");
        return NULL;
    }
    /* The photo may be stored lying down: fit its longer side into the larger limit first. */
    int limit = MAX(width, height);
    g_autoptr(GdkPixbuf) stored = MAX(w, h) > limit
        ? gdk_pixbuf_new_from_file_at_scale(path, limit, limit, TRUE, error) : gdk_pixbuf_new_from_file(path, error);
    if (!stored) return NULL;
    g_autoptr(GdkPixbuf) upright = gdk_pixbuf_apply_embedded_orientation(stored);
    if (!upright) upright = g_object_ref(stored);
    w = gdk_pixbuf_get_width(upright); h = gdk_pixbuf_get_height(upright);
    if (w > width || h > height) {
        double scale = MIN((double)width / w, (double)height / h);
        w = MAX(1, (int)(w * scale)); h = MAX(1, (int)(h * scale));
        GdkPixbuf *smaller = gdk_pixbuf_scale_simple(upright, w, h, GDK_INTERP_BILINEAR);
        if (!smaller) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "この写真は表示できません");
            return NULL;
        }
        g_object_unref(upright); upright = smaller;
    }
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "この写真は表示できません");
        return NULL;
    }
    int channels = gdk_pixbuf_get_n_channels(upright), stride = gdk_pixbuf_get_rowstride(upright);
    const guchar *pixels = gdk_pixbuf_read_pixels(upright);
    unsigned char *out = cairo_image_surface_get_data(surface);
    int out_stride = cairo_image_surface_get_stride(surface);
    cairo_surface_flush(surface);
    for (int y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(void *)(out + (size_t)y * out_stride);
        const guchar *p = pixels + (size_t)y * stride;
        for (int x = 0; x < w; x++, p += channels) {
            uint32_t a = channels == 4 ? p[3] : 255;
            row[x] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | p[2] * a / 255;
        }
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

typedef struct { char *path; int width, height; } Job;
static void job_free(gpointer data)
{
    Job *job = data; g_free(job->path); g_free(job);
}
static void read_thread(GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
    Job *job = data; GError *error = NULL;
    /* Passed over before its turn */
    if (g_task_return_error_if_cancelled(task)) return;
    cairo_surface_t *surface = photo_read(job->path, job->width, job->height, &error);
    if (surface) g_task_return_pointer(task, surface, (GDestroyNotify)cairo_surface_destroy);
    else g_task_return_error(task, error);
}
void photo_read_async(const char *path, int width, int height, GCancellable *cancellable,
                      GAsyncReadyCallback callback, gpointer data)
{
    g_autoptr(GTask) task = g_task_new(NULL, cancellable, callback, data);
    Job *job = g_new0(Job, 1); job->path = g_strdup(path); job->width = width; job->height = height;
    g_task_set_task_data(task, job, job_free);
    g_task_run_in_thread(task, read_thread);
}
cairo_surface_t *photo_read_finish(GAsyncResult *result, GError **error)
{
    return g_task_propagate_pointer(G_TASK(result), error);
}
