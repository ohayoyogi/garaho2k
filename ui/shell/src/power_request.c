#include "power_request.h"
#include "sys_dir.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
gboolean bsh_power_request(const char *request)
{
  g_autofree char *path = bsh_sys_path("BANANUI_POWER_REQUEST", "power-request");
  int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
  struct stat st;
  if (fd >= 0 && (fstat(fd, &st) < 0 || !S_ISFIFO(st.st_mode))) {
    close(fd); fd = -1; errno = EINVAL;
  }
  gboolean ok = fd >= 0 && write(fd, request, strlen(request)) == (ssize_t)strlen(request);
  if (!ok) {
    if (strcmp(request, "suspend\n") == 0)
      g_debug("Suspend request failed: %s", g_strerror(errno));
    else
      g_warning("Power request failed: %s", g_strerror(errno));
  }
  if (fd >= 0) close(fd);
  return ok;
}
