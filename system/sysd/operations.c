/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/rfkill.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "operations.h"

bool rooted_path(char *out, size_t size, const char *path)
{
	int n = snprintf(out, size, "%s%s", root, path);
	if (n >= 0 && (size_t)n < size) return true;
	errno = ENAMETOOLONG;
	return false;
}

static bool write_attr(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
	if (fd < 0) return false;
	size_t len = strlen(value);
	ssize_t n = write(fd, value, len);
	int saved = errno;
	close(fd);
	errno = n < 0 ? saved : EIO;
	return n == (ssize_t)len;
}

bool wake_write(const char *name, bool hold)
{
	char path[PATH_MAX];
	return rooted_path(path, sizeof path, hold ? "/sys/power/wake_lock" : "/sys/power/wake_unlock")
		&& write_attr(path, name);
}

static bool read_attr(int dir, const char *file, char *data, size_t size)
{
	int fd = openat(dir, file, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
	if (fd < 0) return false;
	ssize_t n = read(fd, data, size - 1);
	close(fd);
	if (n < 0 || memchr(data, '\0', n)) return false;
	data[n] = '\0';
	return true;
}

bool airplane_set(bool block)
{
	char path[PATH_MAX], attr[PATH_MAX];
	bool ok = rooted_path(path, sizeof path, "/dev/rfkill");
	int fd = ok ? open(path, O_WRONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW) : -1;
	const unsigned char types[] = { RFKILL_TYPE_WLAN, RFKILL_TYPE_BLUETOOTH };
	/* Set the default too, for radios that have yet to register. */
	if (fd >= 0) {
		for (size_t i = 0; i < sizeof types; i++) {
			struct rfkill_event ev = { .type = types[i], .op = RFKILL_OP_CHANGE_ALL,
			                           .soft = block };
			if (write(fd, &ev, sizeof ev) != sizeof ev) ok = false;
		}
		close(fd);
	} else ok = false;

	if (!rooted_path(path, sizeof path, "/sys/class/rfkill")) return false;
	DIR *dir = opendir(path);
	if (!dir) return ok && errno == ENOENT;
	struct dirent *entry;
	while ((entry = readdir(dir))) {
		if (strncmp(entry->d_name, "rfkill", 6)) continue;
		int radio = openat(dirfd(dir), entry->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (radio < 0) continue;
		char type[64];
		bool known = read_attr(radio, "type", type, sizeof type);
		close(radio);
		if (!known) continue;
		type[strcspn(type, "\r\n")] = '\0';
		if (strcmp(type, "wlan") && strcmp(type, "bluetooth")) continue;
		int n = snprintf(attr, sizeof attr, "%s/%s/soft", path, entry->d_name);
		if (n < 0 || (size_t)n >= sizeof attr || !write_attr(attr, block ? "1" : "0"))
			ok = false;
	}
	closedir(dir);
	return ok;
}

bool dhcp_renew(void)
{
	char path[PATH_MAX], comm[32], status[2048];
	if (!rooted_path(path, sizeof path, "/proc")) return false;
	DIR *dir = opendir(path);
	if (!dir) return false;
	bool found = false, ok = true;
	struct dirent *entry;
	while ((entry = readdir(dir))) {
		char *end;
		long pid = strtol(entry->d_name, &end, 10);
		if (*end || pid <= 0 || pid > INT_MAX) continue;
		int proc = openat(dirfd(dir), entry->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
		if (proc < 0) continue;
		bool matches = read_attr(proc, "comm", comm, sizeof comm) && !strcmp(comm, "udhcpc\n")
			&& read_attr(proc, "status", status, sizeof status);
		if (matches) {
			unsigned int real, effective;
			const char *uid = strstr(status, "\nUid:");
			if (uid && sscanf(uid + 5, "%u %u", &real, &effective) == 2
			        && real == 0 && effective == 0) {
				found = true;
				/* A test PID belongs to the fake tree, never to the host. */
				if (!*root && kill((pid_t)pid, SIGUSR1) < 0) ok = false;
			}
		}
		close(proc);
	}
	closedir(dir);
	return found && ok;
}

static bool touchpad_flag(bool off)
{
	char path[PATH_MAX];
	if (!rooted_path(path, sizeof path, "/etc/bananui")) return false;
	int dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	if (dir < 0) return false;
	struct stat st;
	bool exists = fstatat(dir, "touchpad-off", &st, AT_SYMLINK_NOFOLLOW) == 0;
	bool ok = false;
	/* O_EXCL also protects a flag planted between the lookup and creation. */
	if (exists && S_ISREG(st.st_mode))
		ok = off || unlinkat(dir, "touchpad-off", 0) == 0;
	else if (!exists && errno == ENOENT) {
		if (off) {
			int fd = openat(dir, "touchpad-off",
			               O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
			if (fd >= 0) {
				ok = fchmod(fd, 0644) == 0;
				if (close(fd) < 0) ok = false;
			}
		} else ok = true;
	}
	close(dir);
	return ok;
}

static bool is_touchpad(int input, const char *entry)
{
	char dev[64], file[PATH_MAX], db[4096];
	int event = openat(input, entry, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (event < 0) return false;
	bool read_dev = read_attr(event, "dev", dev, sizeof dev);
	close(event);
	if (!read_dev) return false;
	size_t len = strspn(dev, "0123456789:");
	if (!len || dev[len] != '\n' || dev[len + 1] != '\0') return false;
	dev[len] = '\0';
	int n = snprintf(file, sizeof file, "%s/run/udev/data/c%s", root, dev);
	if (n < 0 || (size_t)n >= sizeof file || !read_attr(AT_FDCWD, file, db, sizeof db))
		return false;
	return !strncmp(db, "E:ID_INPUT_TOUCHPAD=1\n", 22) ||
		strstr(db, "\nE:ID_INPUT_TOUCHPAD=1\n") != NULL;
}

const char *touchpad_set(bool off)
{
	char path[PATH_MAX], attr[PATH_MAX];
	if (!touchpad_flag(off)) return "error touchpad-flag";
	if (!rooted_path(path, sizeof path, "/sys/class/input")) return "error touchpad-flag";
	DIR *dir = opendir(path);
	if (!dir) return "error touchpad-device";
	bool found = false, ok = true;
	struct dirent *entry;
	while ((entry = readdir(dir))) {
		if (strncmp(entry->d_name, "event", 5) || !is_touchpad(dirfd(dir), entry->d_name))
			continue;
		found = true;
		int n = snprintf(attr, sizeof attr, "%s/%s/uevent", path, entry->d_name);
		if (n < 0 || (size_t)n >= sizeof attr ||
		    !write_attr(attr, "remove") || !write_attr(attr, "add"))
			ok = false;
	}
	closedir(dir);
	return found && ok ? "ok" : "error touchpad-device";
}

bool led_grant(void)
{
	char path[PATH_MAX];
	if (!rooted_path(path, sizeof path, "/sys/class/leds/rgb:indicator")) return false;
	int dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dir < 0) return false;
	const char *const names[] = { "delay_on", "delay_off", "pattern", "repeat" };
	bool found = false, ok = true;
	for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
		struct stat st;
		int fd = openat(dir, names[i], O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
		if (fd < 0) {
			if (errno != ENOENT) ok = false;
			continue;
		}
		found = true;
		if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ||
		    fchown(fd, (uid_t)-1, ui_gid) < 0 || fchmod(fd, (st.st_mode & 0777) | S_IWGRP) < 0)
			ok = false;
		close(fd);
	}
	close(dir);
	return found && ok;
}
