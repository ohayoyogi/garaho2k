#include <glib.h>
#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "settings/audio.h"

static void test_audio(void)
{
  g_autofree char *dir = g_dir_make_tmp("quick-audio-XXXXXX", NULL);
  g_autofree char *config = g_build_filename(dir, "audio.ini", NULL);
  g_autofree char *fifo = g_build_filename(dir, "request", NULL);
  g_autofree char *lock = g_strconcat(config, ".lock", NULL);
  g_setenv("BANANUI_AUDIO_CONFIG", config, TRUE);
  g_setenv("BANANUI_AUDIO_REQUEST", fifo, TRUE);
  int level;
  gboolean muted;
  audio_read(&level, &muted);
  g_assert_cmpint(level, ==, 5);
  g_assert_false(muted);
  g_assert_true(g_file_set_contents(config, "# comment\n[volume]\nmaster=15\nmuted=true\nmedia=7\nring=3\n[other]\nx=y\n", -1, NULL));
  audio_read(&level, &muted);
  g_assert_cmpint(level, ==, 10);
  g_assert_true(muted);
  g_assert_cmpint(mkfifo(fifo, 0600), ==, 0);
  int fd = open(fifo, O_RDONLY | O_NONBLOCK);
  g_assert_cmpint(fd, >=, 0);
  g_assert_true(audio_set(FALSE, 4, NULL));
  g_assert_true(audio_set(TRUE, 0, NULL));
  char buf[64] = {0};
  g_assert_cmpint(read(fd, buf, sizeof(buf) - 1), >, 0);
  g_assert_cmpstr(buf, ==, "volume 4\nmute 0\n");
  audio_read(&level, &muted);
  g_assert_cmpint(level, ==, 4);
  g_assert_false(muted);
  g_autofree char *contents = NULL;
  g_assert_true(g_file_get_contents(config, &contents, NULL, NULL));
  g_assert_nonnull(strstr(contents, "# comment"));
  g_assert_nonnull(strstr(contents, "media=7"));
  g_assert_nonnull(strstr(contents, "ring=3"));
  g_assert_nonnull(strstr(contents, "[other]"));
  close(fd);
  g_assert_true(audio_set(TRUE, 1, NULL)); /* FIFO has no reader */
  audio_read(&level, &muted);
  g_assert_true(muted);
  g_assert_true(audio_set(FALSE, 6, NULL));
  audio_read(&level, &muted);
  g_assert_true(muted);
  g_assert_cmpint(level, ==, 6);
  g_unlink(fifo);
  g_assert_true(g_file_set_contents(fifo, "untouched", -1, NULL));
  g_assert_true(audio_set(FALSE, 2, NULL));
  g_autofree char *regular = NULL;
  g_assert_true(g_file_get_contents(fifo, &regular, NULL, NULL));
  g_assert_cmpstr(regular, ==, "untouched");
  g_unlink(fifo);
  g_unlink(config);
  g_unlink(lock);
  g_rmdir(dir);
}
int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/quick-audio/save-and-request", test_audio);
  return g_test_run();
}
