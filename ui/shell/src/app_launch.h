#pragma once
#include <gio/gdesktopappinfo.h>
void bsh_app_launch(GDesktopAppInfo *app);
void bsh_app_launch_mapped(const char *app_id);
void bsh_app_launch_cancel(void);
gboolean bsh_app_matches(GAppInfo *app, const char *app_id);
gboolean bsh_app_launch_pending(void);
gboolean bsh_app_launch_ignore_mapped(const char *app_id);
