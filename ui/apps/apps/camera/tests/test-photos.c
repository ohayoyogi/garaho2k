#include "../src/photos.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
static char *dir;

/* Red on the left half, blue on the right */
static char *photo(const char *name, int w, int h, const char *orientation, time_t date)
{
    char *path = g_build_filename(dir, name, NULL);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
    gdk_pixbuf_fill(image, 0xff0000ff);
    g_autoptr(GdkPixbuf) right = gdk_pixbuf_new_subpixbuf(image, w / 2, 0, w - w / 2, h);
    gdk_pixbuf_fill(right, 0x0000ffff);
    GError *error = NULL;
    gdk_pixbuf_save(image, path, "jpeg", &error, "quality", "95", NULL);
    g_assert_no_error(error);
    if (orientation) {
        /* A minimal EXIF block after the start marker, holding only the orientation */
        g_autofree char *data = NULL; gsize length;
        g_assert_true(g_file_get_contents(path, &data, &length, NULL));
        GByteArray *out = g_byte_array_new();
        const guint8 exif[] = { 0xff, 0xe1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1,
            0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, (guint8)(*orientation - '0'), 0, 0, 0, 0, 0, 0 };
        g_byte_array_append(out, (guint8 *)data, 2);
        g_byte_array_append(out, exif, sizeof exif);
        g_byte_array_append(out, (guint8 *)data + 2, length - 2);
        g_assert_true(g_file_set_contents(path, (char *)out->data, out->len, NULL));
        g_byte_array_unref(out);
    }
    struct timespec times[2] = { { date, 0 }, { date, 0 } };
    g_assert_cmpint(utimensat(AT_FDCWD, path, times, 0), ==, 0);
    return path;
}
static uint32_t pixel(cairo_surface_t *s, int x, int y)
{
    return *(uint32_t *)(void *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s) + x * 4);
}
static gboolean red(uint32_t p) { return (p >> 16 & 255) > 200 && (p & 255) < 60; }
static gboolean blue(uint32_t p) { return (p & 255) > 200 && (p >> 16 & 255) < 60; }

static void order(void)
{
    g_autofree char *b = photo("b.jpg", 16, 16, NULL, 1000), *a = photo("a.JPG", 16, 16, NULL, 3000),
        *c = photo("c.jpeg", 16, 16, NULL, 2000), *same = photo("bb.jpg", 16, 16, NULL, 1000),
        *partial = photo(".kyf31-shot.abc.jpg", 16, 16, NULL, 4000);
    g_autofree char *text = g_build_filename(dir, "note.txt", NULL), *link = g_build_filename(dir, "link.jpg", NULL),
        *folder = g_build_filename(dir, "folder.jpg", NULL);
    g_file_set_contents(text, "x", 1, NULL); g_assert_cmpint(symlink(a, link), ==, 0); g_mkdir(folder, 0700);
    g_autoptr(GPtrArray) list = photos_list(dir);
    g_assert_cmpuint(list->len, ==, 4);
    g_assert_cmpstr(g_ptr_array_index(list, 0), ==, b); g_assert_cmpstr(g_ptr_array_index(list, 1), ==, same);
    g_assert_cmpstr(g_ptr_array_index(list, 2), ==, c); g_assert_cmpstr(g_ptr_array_index(list, 3), ==, a);
    g_assert_cmpint(photos_find(list, c), ==, 2); g_assert_cmpint(photos_find(list, "none"), ==, -1);
    g_assert_cmpint(photos_find(list, NULL), ==, -1);
    g_autoptr(GPtrArray) none = photos_list("/nonexistent"); g_assert_cmpuint(none->len, ==, 0);
}
static void size(void)
{
    GError *error = NULL;
    g_autofree char *big = photo("big.jpg", 2464, 3280, NULL, 1), *small = photo("small.jpg", 40, 20, NULL, 1);
    cairo_surface_t *s = photo_read(big, 480, 854, &error);
    g_assert_no_error(error);
    g_assert_cmpint(cairo_image_surface_get_width(s), ==, 480); g_assert_cmpint(cairo_image_surface_get_height(s), <=, 854);
    g_assert_true(red(pixel(s, 20, 300))); g_assert_true(blue(pixel(s, 460, 300)));
    cairo_surface_destroy(s);
    s = photo_read(small, 480, 854, &error); g_assert_no_error(error);
    g_assert_cmpint(cairo_image_surface_get_width(s), ==, 40); cairo_surface_destroy(s);
}
static void orientation(void)
{
    GError *error = NULL;
    /* 6: turn clockwise to view, so the red left side is on top */
    g_autofree char *path = photo("turned.jpg", 1600, 800, "6", 1);
    cairo_surface_t *s = photo_read(path, 480, 854, &error);
    g_assert_no_error(error);
    int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
    g_assert_cmpint(w, <, h); g_assert_cmpint(w, <=, 480); g_assert_cmpint(h, <=, 854);
    g_assert_true(red(pixel(s, w / 2, 20))); g_assert_true(blue(pixel(s, w / 2, h - 20)));
    cairo_surface_destroy(s);
}
static void bad(void)
{
    GError *error = NULL;
    g_autofree char *path = g_build_filename(dir, "bad.jpg", NULL);
    g_file_set_contents(path, "not a photo", -1, NULL);
    g_assert_null(photo_read(path, 480, 854, &error)); g_assert_nonnull(error); g_clear_error(&error);
    g_assert_null(photo_read("/nonexistent.jpg", 480, 854, &error)); g_assert_nonnull(error); g_clear_error(&error);
}
static int results, cancelled;
static void done(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    cairo_surface_t *s = photo_read_finish(result, &error);
    if (s) cairo_surface_destroy(s);
    else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) cancelled++;
    results++;
}
static void async(void)
{
    g_autofree char *path = photo("async.jpg", 800, 800, NULL, 1);
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    photo_read_async(path, 480, 854, cancel, done, NULL); photo_read_async(path, 480, 854, NULL, done, NULL);
    g_cancellable_cancel(cancel);
    while (results < 2) g_main_context_iteration(NULL, TRUE);
    /* A cancelled one never brings a picture, however far it got. */
    g_assert_cmpint(cancelled, ==, 1);
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    dir = g_dir_make_tmp("photos-XXXXXX", NULL);
    g_test_add_func("/photos/order", order); g_test_add_func("/photos/size", size);
    g_test_add_func("/photos/orientation", orientation); g_test_add_func("/photos/bad", bad); g_test_add_func("/photos/async", async);
    int result = g_test_run();
    g_autoptr(GDir) d = g_dir_open(dir, 0, NULL); const char *name;
    while ((name = g_dir_read_name(d))) { g_autofree char *p = g_build_filename(dir, name, NULL); g_remove(p); }
    g_rmdir(dir); g_free(dir);
    return result;
}
