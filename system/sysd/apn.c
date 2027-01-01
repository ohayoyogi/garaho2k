/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "operations.h"

#define APN_KEY "BANANUI_DEFAULT_APN"

static const char *skip_space(const char *p)
{
	while (*p == ' ' || *p == '\t') p++;
	return p;
}

/* Match the settings reader's literal assignment, preserving comments and whitespace. */
static bool assignment(const char *line, const char **start, const char **end)
{
	const char *p = skip_space(line);
	if (!strncmp(p, "export", 6) && (p[6] == ' ' || p[6] == '\t'))
		p = skip_space(p + 6);
	if (strncmp(p, APN_KEY, sizeof APN_KEY - 1)) return false;
	p = skip_space(p + sizeof APN_KEY - 1);
	if (*p++ != '=') return false;
	const char *after_equal = p;
	p = skip_space(p);
	if (p > after_equal && *p == '#') {
		*start = *end = after_equal;
		return true;
	}
	*start = p;
	char quote = 0;
	while (*p && *p != '\r') {
		if (!quote && (*p == ' ' || *p == '\t')) break;
		if (*p == '\'' || *p == '"') {
			if (!quote) quote = *p;
			else if (*p == quote) quote = 0;
		}
		p++;
	}
	*end = p;
	return true;
}

static bool rewrite(FILE *in, FILE *out, const char *value)
{
	/* Bound the work in the request loop even if the defaults file is damaged. */
	char data[65536];
	size_t len = in ? fread(data, 1, sizeof data, in) : 0;
	if (len == sizeof data || (in && ferror(in)) || memchr(data, '\0', len))
		return false;
	data[len] = '\0';
	bool found = false, newline = !len || data[len - 1] == '\n';
	for (char *line = data; *line;) {
		char *next = strchr(line, '\n');
		const char *start, *end;
		if (next) *next = '\0';
		if (assignment(line, &start, &end)) {
			if (fwrite(line, 1, start - line, out) != (size_t)(start - line) ||
			    fputs(value, out) == EOF || fputs(end, out) == EOF) return false;
			found = true;
		} else if (fputs(line, out) == EOF) return false;
		if (!next) break;
		if (fputc('\n', out) == EOF) return false;
		line = next + 1;
	}
	return found || ((!newline ? fputc('\n', out) != EOF : true) &&
		fprintf(out, APN_KEY "=%s\n", value) >= 0);
}

static bool save_apn(int dir, const char *value)
{
	struct stat st = { .st_uid = geteuid(), .st_gid = getegid(), .st_mode = 0644 };
	int fd = openat(dir, "bananui-modem", O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
	if (fd < 0 && errno != ENOENT) return false;
	FILE *in = NULL;
	if (fd >= 0) {
		if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
			in = fdopen(fd, "r");
		if (!in) {
			close(fd);
			return false;
		}
	}

	/* Recover from an interrupted save only where other users cannot change the name. */
	struct stat directory;
	if (fstat(dir, &directory) == 0 && directory.st_uid == 0 &&
	    !(directory.st_mode & (S_IWGRP | S_IWOTH)))
		unlinkat(dir, "bananui-modem.tmp", 0);
	fd = openat(dir, "bananui-modem.tmp", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	bool ok = false;
	if (fd >= 0) {
		FILE *out = fdopen(fd, "w");
		if (out) {
			ok = rewrite(in, out, value) && fflush(out) == 0 &&
				fchown(fd, st.st_uid, st.st_gid) == 0 &&
				fchmod(fd, st.st_mode & 07777) == 0 && fsync(fd) == 0;
			if (fclose(out) != 0) ok = false;
		} else close(fd);
		if (!ok || renameat(dir, "bananui-modem.tmp", dir, "bananui-modem") < 0) {
			unlinkat(dir, "bananui-modem.tmp", 0);
			ok = false;
		} else ok = fsync(dir) == 0;
	}
	if (in) fclose(in);
	return ok;
}

bool apn_set(const char *value)
{
	char path[PATH_MAX];
	if (!rooted_path(path, sizeof path, "/etc/default")) return false;
	int dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	if (dir < 0) return false;
	/* Coordinate with the direct settings writer without waiting on it in poll. */
	int lock = openat(dir, "bananui-modem.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW, 0600);
	struct stat st;
	bool ok = lock >= 0 && fstat(lock, &st) == 0 && S_ISREG(st.st_mode) &&
		flock(lock, LOCK_EX | LOCK_NB) == 0 && save_apn(dir, value);
	if (lock >= 0) close(lock);
	close(dir);
	return ok;
}
