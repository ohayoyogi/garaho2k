#include "audio.h"
#include "../sys_dir.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *config_path(void)
{
  const char *path = g_getenv("BANANUI_AUDIO_CONFIG");
  return path && *path ? path : "/etc/bananui/audio.ini";
}

void audio_read(int *volume, gboolean *muted)
{
  g_autoptr(GKeyFile) file = g_key_file_new();
  g_key_file_load_from_file(file, config_path(), G_KEY_FILE_NONE, NULL);
  g_autoptr(GError) error = NULL;
  int value = g_key_file_get_integer(file, "volume", "master", &error);
  *volume = error ? 5 : CLAMP(value, 0, 10);
  g_clear_error(&error);
  *muted = g_key_file_get_boolean(file, "volume", "muted", &error);
  if (error)
    *muted = FALSE;
}

static gboolean send_request(const char *command, int value)
{
  g_autofree char *path = bsh_sys_path("BANANUI_AUDIO_REQUEST", "audio-request");
  int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0)
    return FALSE;
  gboolean sent = FALSE;
  struct stat st;
  if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) {
    g_autofree char *line = g_strdup_printf("%s %d\n", command, value);
    /* The reader may disappear after open. Keep SIGPIPE local to this thread. */
    sigset_t mask, old, pending;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (pthread_sigmask(SIG_BLOCK, &mask, &old) == 0) {
      sigpending(&pending);
      gboolean already_pending = sigismember(&pending, SIGPIPE);
      ssize_t written = write(fd, line, strlen(line));
      int write_error = errno;
      if (written < 0 && write_error == EPIPE && !already_pending) {
        struct timespec zero = {0, 0};
        sigtimedwait(&mask, NULL, &zero);
      }
      pthread_sigmask(SIG_SETMASK, &old, NULL);
      sent = written == (ssize_t)strlen(line);
      if (!sent)
        g_debug("Could not send audio request");
    }
  }
  close(fd);
  return sent;
}

gboolean audio_send_manner(gboolean suppress)
{
  return send_request("manner", !!suppress);
}

gboolean audio_set(gboolean mute, int value, GError **error)
{
  const char *path = config_path();
  g_autofree char *dir = g_path_get_dirname(path);
  g_autofree char *lock = g_strconcat(path, ".lock", NULL);
  g_autoptr(GKeyFile) file = NULL;
  g_autoptr(GError) local = NULL;
  if (g_mkdir_with_parents(dir, 0755) < 0)
    goto fail;
  int fd = open(lock, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (fd < 0)
    goto fail;
  if (flock(fd, LOCK_EX) < 0) {
    close(fd);
    goto fail;
  }
  file = g_key_file_new();
  gboolean ok = g_key_file_load_from_file(file, path,
      G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS, &local);
  if (!ok && !g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
    g_propagate_error(error, g_steal_pointer(&local));
  } else {
    value = mute ? !!value : CLAMP(value, 0, 10);
    if (mute)
      g_key_file_set_boolean(file, "volume", "muted", value);
    else
      g_key_file_set_integer(file, "volume", "master", value);
    gsize len;
    g_autofree char *data = g_key_file_to_data(file, &len, error);
    struct stat st;
    int mode = stat(path, &st) == 0 ? (st.st_mode & 0777) : 0644;
    ok = data && g_file_set_contents_full(path, data, len,
        G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, mode, error);
  }
  flock(fd, LOCK_UN);
  close(fd);
  if (ok)
    send_request(mute ? "mute" : "volume", value);
  return ok;
fail:
  g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(errno),
      "Cannot save audio configuration");
  return FALSE;
}
