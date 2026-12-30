/* SPDX-License-Identifier: MIT
 *
 * bananui-emu-confine [-w PATH]... [-r PATH]... -- COMMAND [ARGS...]
 *
 * Run COMMAND, and everything it starts, with files limited to what is named: -w to read and
 * write below PATH, -r only to read (and run). Everything else, such as the user's home, can
 * be neither opened, written, moved nor deleted. A PATH that does not exist is left out.
 *
 * Only the contents and names are protected. Landlock does not cover permissions, times,
 * owner and extended attributes: COMMAND can still change those of any file of the user.
 *
 * It keeps the emulated phone from changing the PC's files by an ordinary operation (its
 * file manager, a link, a mounted disk). It is not a sandbox against hostile programs: the
 * sockets of the desktop stay reachable, and what listens there, such as the sound server, is
 * not limited: it can be asked to record, or to make a file.
 *
 * Uses Landlock (Linux 5.13 or later), which needs no privilege and no namespaces. Exit 3:
 * not available here, COMMAND was not run. With --check only that is tested.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/landlock.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif
#ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#endif

#define READ (LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | \
	LANDLOCK_ACCESS_FS_READ_DIR)
/* What applies to a file that is not a directory */
#define ON_FILE (LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | \
	LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_TRUNCATE)

static int add(int ruleset, const char *path, uint64_t access)
{
	struct landlock_path_beneath_attr rule = { .allowed_access = access };
	struct stat st;
	int rc;

	rule.parent_fd = open(path, O_PATH | O_CLOEXEC);
	if (rule.parent_fd < 0)
		return errno == ENOENT || errno == ENOTDIR || errno == EACCES ? 0 : -1;
	if (fstat(rule.parent_fd, &st) == 0 && !S_ISDIR(st.st_mode))
		rule.allowed_access &= ON_FILE;
	rc = syscall(SYS_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &rule, 0);
	close(rule.parent_fd);
	return rc;
}

int main(int argc, char **argv)
{
	struct landlock_ruleset_attr attr = { 0 };
	int abi = syscall(SYS_landlock_create_ruleset, NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
	int ruleset, i = 1;

	if (abi < 1) {
		fprintf(stderr, "bananui-emu-confine: this system has no Landlock\n");
		return 3;
	}
	if (argc == 2 && !strcmp(argv[1], "--check"))
		return 0;

	/* All rights of the first version (bits 0 to 12), and the later ones that are there. */
	attr.handled_access_fs = (1ULL << 13) - 1;
	if (abi >= 2)
		attr.handled_access_fs |= LANDLOCK_ACCESS_FS_REFER;
	if (abi >= 3)
		attr.handled_access_fs |= LANDLOCK_ACCESS_FS_TRUNCATE;
	ruleset = syscall(SYS_landlock_create_ruleset, &attr, sizeof attr.handled_access_fs, 0);
	if (ruleset < 0) {
		perror("bananui-emu-confine: landlock_create_ruleset");
		return 3;
	}
	for (; i + 1 < argc && (!strcmp(argv[i], "-w") || !strcmp(argv[i], "-r")); i += 2) {
		uint64_t access = argv[i][1] == 'w' ? attr.handled_access_fs : READ;
		if (add(ruleset, argv[i + 1], access) < 0) {
			fprintf(stderr, "bananui-emu-confine: %s: %s\n", argv[i + 1], strerror(errno));
			return 1;
		}
	}
	if (i + 1 >= argc || strcmp(argv[i], "--")) {
		fprintf(stderr, "usage: bananui-emu-confine [-w PATH]... [-r PATH]... -- COMMAND [ARGS...]\n");
		return 2;
	}
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0 ||
	    syscall(SYS_landlock_restrict_self, ruleset, 0) < 0) {
		perror("bananui-emu-confine: landlock_restrict_self");
		return 1;
	}
	close(ruleset);
	execvp(argv[i + 1], argv + i + 1);
	fprintf(stderr, "bananui-emu-confine: %s: %s\n", argv[i + 1], strerror(errno));
	return 127;
}
