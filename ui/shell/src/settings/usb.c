#include "usb.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

static char *runtime_path(const char *env, const char *name)
{
  const char *path = g_getenv(env);
  if (path && *path)
    return g_strdup(path);
  return g_build_filename(g_get_user_runtime_dir(), name, NULL);
}

UsbMtpState usb_mtp_read(void)
{
  g_autofree char *path = runtime_path("BANANUI_USB_STATE", "usb-mtp");
  g_autofree char *text = NULL;
  if (!g_file_get_contents(path, &text, NULL, NULL))
    return USB_MTP_UNAVAILABLE;
  g_strstrip(text);
  if (!strcmp(text, "on"))
    return USB_MTP_ON;
  if (!strcmp(text, "error"))
    return USB_MTP_ERROR;
  return USB_MTP_OFF;
}

gboolean usb_mtp_request(gboolean on)
{
  g_autofree char *path = runtime_path("BANANUI_USB_REQUEST", "usb-request");
  const char *line = on ? "mtp 1\n" : "mtp 0\n";
  gboolean ok = FALSE;
  int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0)
    return FALSE;
  struct stat st;
  if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) {
    /* The reader may disappear after open. Keep SIGPIPE local to this thread. */
    sigset_t mask, old, pending;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (pthread_sigmask(SIG_BLOCK, &mask, &old) == 0) {
      sigpending(&pending);
      gboolean already_pending = sigismember(&pending, SIGPIPE);
      ssize_t written = write(fd, line, strlen(line));
      if (written < 0 && errno == EPIPE && !already_pending) {
        struct timespec zero = {0, 0};
        sigtimedwait(&mask, NULL, &zero);
      }
      pthread_sigmask(SIG_SETMASK, &old, NULL);
      ok = written == (ssize_t)strlen(line);
    }
  }
  close(fd);
  return ok;
}
