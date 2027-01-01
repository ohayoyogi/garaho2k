/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "operations.h"

const char *root = ".";
gid_t ui_gid;

static void put(const char *path, const char *data)
{
	FILE *file = fopen(path, "w");
	assert(file);
	assert(fputs(data, file) != EOF);
	assert(fclose(file) == 0);
}

static void expect(const char *path, const char *data)
{
	char buf[128];
	FILE *file = fopen(path, "r");
	assert(file);
	size_t len = fread(buf, 1, sizeof buf, file);
	assert(!ferror(file) && len == strlen(data) && memcmp(buf, data, len) == 0);
	assert(fclose(file) == 0);
}

/*
 * Run by meson test (see meson.build), or build with:
 * cc -Wall -Wextra -Werror test-apn.c apn.c operations.c -o /tmp/test-apn
 * Run with: unshare -Ur /tmp/test-apn "$(mktemp -d)" (remove the scratch directory afterward).
 * The user namespace gives the fixture uid 0 without sudo or a control socket.
 */
int main(int argc, char **argv)
{
	assert(argc == 2 && chdir(argv[1]) == 0);
	assert(mkdir("etc", 0755) == 0);
	assert(mkdir("etc/default", 0755) == 0);

	const char *config = "etc/default/bananui-modem";
	const char *temporary = "etc/default/bananui-modem.tmp";
	const char *original = "BANANUI_DEFAULT_APN=old\n";
	put(config, original);
	put(temporary, "stale\n");

	assert(chmod("etc/default", 0775) == 0);
	assert(!apn_set("new"));
	expect(config, original);
	expect(temporary, "stale\n");

	assert(chmod("etc/default", 0757) == 0);
	assert(!apn_set("new"));
	expect(config, original);
	expect(temporary, "stale\n");

	struct stat st;
	assert(chmod("etc/default", 0755) == 0);
	assert(stat("etc/default", &st) == 0);
	if (st.st_uid != 0) {
		assert(!apn_set("new"));
		expect(temporary, "stale\n");
		puts("Skipped stale-file recovery: the fixture directory must be owned by uid 0");
		return 77;
	}
	assert(apn_set("new"));
	expect(config, "BANANUI_DEFAULT_APN=new\n");
	assert(lstat(temporary, &st) < 0 && errno == ENOENT);
	return 0;
}
