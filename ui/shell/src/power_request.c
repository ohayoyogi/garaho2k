#include "power_request.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
gboolean bsh_power_request(const char *request)
{
  g_autofree char *path = g_build_filename(g_get_user_runtime_dir(), "power-request", NULL);
  int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  struct stat st;
  if (fd >= 0 && (fstat(fd, &st) < 0 || !S_ISFIFO(st.st_mode))) {
    close(fd); fd = -1; errno = EINVAL;
  }
  gboolean ok = fd >= 0 && write(fd, request, strlen(request)) == (ssize_t)strlen(request);
  if (!ok) g_warning("Power request failed: %s", g_strerror(errno));
  if (fd >= 0) close(fd);
  return ok;
}
