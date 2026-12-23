/* SPDX-License-Identifier: GPL-3.0-or-later */
#define main daemon_main
#include "sysd.c"
#undef main
#include <assert.h>

static unsigned writes;

bool __wrap_wake_write(const char *name, bool hold)
{
	assert(!strcmp(name, "bananui-record"));
	assert(hold == (writes == 0));
	writes++;
	return true;
}

int main(void)
{
	struct client *a = clients, *b = clients + 1;
	char message[SYSD_REPLY_MAX + 1];
	a->fd = b->fd = a->wifi.fd = b->wifi.fd = -1;
	assert(!strcmp(dispatch(a, "wakelock record on", message), "ok"));
	assert(!strcmp(dispatch(b, "wakelock record on", message), "ok"));
	assert(!strcmp(dispatch(a, "wakelock record off", message), "ok"));
	assert(writes == 1);
	close_client(b);
	assert(writes == 2);
	return 0;
}
