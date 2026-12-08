// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * kyf31-isdbt: receive 1seg (ISDB-T one segment) on the KYF31's FCI FC8180 and write the
 * transport stream to stdout (or a file), using FCI's GPL FC8180 driver code in userspace.
 *
 *   kyf31-isdbt -c CH | -f KHZ [-t SECONDS] [-o FILE] [-s] [-n] [-v] [-d SPIDEV]
 *   kyf31-isdbt -S [-n] [-v] [-d SPIDEV]       scan channels 13-62
 *
 * The tuner sits on spidev (BLSP1 QUP6, chip select 0, mode 0, 12.5 MHz as the stock
 * userspace runs it). Its LDO is enabled by GPIO 56 and it signals data on GPIO 90
 * (INTB, active low). The crystal is 32 MHz (the stock library's clock setup is FCI's
 * 32 MHz, 6 MHz band setup).
 *
 * Without -d it finds the tuner's SPI device by its DT compatible and binds spidev to it,
 * loading spidev.ko from KYF31_SPIDEV_KO (default /usr/local/lib/kyf31-isdbt/spidev.ko)
 * when spidev is not loaded yet.
 *
 * -s only tunes and reports; -t stops after SECONDS (default: until interrupted).
 * -n reads the 1seg service name from the SDT (up to 5 s of TS). Status goes to stderr;
 * with -s or -S, one line per channel goes to stdout: "CH KHZ lock|none RSSI [NAME]".
 * UHF channel CH is 473.143 MHz + 6 MHz * (CH - 13): the centre segment.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "vendor/fci_types.h"
#include "vendor/fci_tun.h"
#include "vendor/bbm.h"
#include "vendor/fc8180_regs.h"
#include "hal_spidev.h"
#include "sdt.h"

#define TLMM_LABEL "1000000.pinctrl"
#define GPIO_LDO_EN 56
#define GPIO_INTB 90
#define PON_WAIT_MS 35
#define POFF_WAIT_MS 10
#define TS_PACKET 188
#define NAME_WAIT_S 5
#define SPIDEV_KO "/usr/local/lib/kyf31-isdbt/spidev.ko"

static const char *const tuner_compatibles[] = { "fci,fc8180", "kyocera,kyf31-dtv-tuner" };

/* fc8180_bb.c and fc8180_tun.c read the crystal frequency from here (kHz). */
unsigned int bbm_xtal_freq = 32000;

static volatile sig_atomic_t stop;
static int ldo_fd = -1, intb_fd = -1;
static FILE *out;
static unsigned long long ts_bytes, ts_packets, ts_sync_errors, ts_tei;
static struct sdt sdt;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void sleep_ms(unsigned int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) && errno == EINTR && !stop)
		;
}

static int open_tlmm(void)
{
	char path[32];

	for (int i = 0; i < 8; i++) {
		struct gpiochip_info info;
		int fd;

		snprintf(path, sizeof(path), "/dev/gpiochip%d", i);
		fd = open(path, O_RDWR | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (!ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) && !strcmp(info.label, TLMM_LABEL))
			return fd;
		close(fd);
	}
	fprintf(stderr, "no GPIO chip labelled %s\n", TLMM_LABEL);
	return -1;
}

/* LDO_EN as an output, driven high; INTB as an input with falling-edge events. */
static int power_on(void)
{
	struct gpio_v2_line_request ldo = { 0 }, intb = { 0 };
	int chip = open_tlmm();

	if (chip < 0)
		return -1;
	ldo.offsets[0] = GPIO_LDO_EN;
	ldo.num_lines = 1;
	strcpy(ldo.consumer, "kyf31-isdbt");
	ldo.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
	ldo.config.num_attrs = 1;
	ldo.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
	ldo.config.attrs[0].attr.values = 1;
	ldo.config.attrs[0].mask = 1;
	intb.offsets[0] = GPIO_INTB;
	intb.num_lines = 1;
	strcpy(intb.consumer, "kyf31-isdbt");
	intb.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_FALLING;
	if (ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &ldo)) {
		perror("requesting GPIO 56 (LDO_EN)");
		close(chip);
		return -1;
	}
	ldo_fd = ldo.fd;
	if (ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &intb))
		perror("requesting GPIO 90 (INTB); polling instead");
	else
		intb_fd = intb.fd;
	close(chip);
	sleep_ms(PON_WAIT_MS);
	return 0;
}

static void power_off(void)
{
	struct gpio_v2_line_values v = { .bits = 0, .mask = 1 };

	if (intb_fd >= 0)
		close(intb_fd);
	if (ldo_fd >= 0) {
		ioctl(ldo_fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v);
		close(ldo_fd);
	}
	ldo_fd = intb_fd = -1;
}

/* Waits up to timeout_ms for INTB to fall; returns 1 on an edge, 0 on a timeout. */
static int wait_intb(int timeout_ms)
{
	struct pollfd p = { .fd = intb_fd, .events = POLLIN };
	struct gpio_v2_line_event ev[16];

	if (intb_fd < 0) {
		sleep_ms(timeout_ms);
		return 0;
	}
	if (poll(&p, 1, timeout_ms) <= 0)
		return 0;
	if (read(intb_fd, ev, sizeof(ev)) < 0)
		return 0;
	return 1;
}

static s32 on_ts(ulong user, u8 *data, s32 length)
{
	(void)user;
	for (s32 i = 0; i + TS_PACKET <= length; i += TS_PACKET) {
		ts_packets++;
		sdt_feed(&sdt, data + i);
		if (data[i] != 0x47)
			ts_sync_errors++;
		else if (data[i + 1] & 0x80)
			ts_tei++;
	}
	ts_bytes += length;
	if (out && fwrite(data, 1, length, out) != (size_t)length) {
		perror("writing TS");
		stop = 1;
	}
	return 0;
}

static int write_file(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC), ok;

	if (fd < 0)
		return -1;
	ok = write(fd, value, strlen(value)) == (ssize_t)strlen(value);
	close(fd);
	return ok ? 0 : -1;
}

static int is_tuner(const char *dir)
{
	char path[600], buf[256];
	int fd;
	ssize_t n;

	snprintf(path, sizeof(path), "%s/of_node/compatible", dir);
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	for (ssize_t i = 0; i < n; i += strlen(buf + i) + 1) {
		buf[n] = 0;
		for (size_t j = 0; j < sizeof(tuner_compatibles) / sizeof(*tuner_compatibles); j++)
			if (!strcmp(buf + i, tuner_compatibles[j]))
				return 1;
	}
	return 0;
}

static int load_spidev(void)
{
	const char *ko = getenv("KYF31_SPIDEV_KO");
	int fd, ret;

	if (!access("/sys/bus/spi/drivers/spidev", F_OK))
		return 0;
	fd = open(ko && *ko ? ko : SPIDEV_KO, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "spidev is not loaded and %s is missing\n", ko && *ko ? ko : SPIDEV_KO);
		return -1;
	}
	ret = syscall(SYS_finit_module, fd, "", 0);
	close(fd);
	if (ret && errno != EEXIST) {
		perror("loading spidev");
		return -1;
	}
	return 0;
}

/* Finds the tuner's SPI device, binds spidev to it if needed, and names its node. */
static int find_spidev(char *node, size_t len)
{
	DIR *d = opendir("/sys/bus/spi/devices");
	struct dirent *e;
	char dir[512], path[600];
	int seen = 0;

	if (!d) {
		perror("/sys/bus/spi/devices");
		return -1;
	}
	while ((e = readdir(d))) {
		DIR *sd;

		if (e->d_name[0] == '.')
			continue;
		snprintf(dir, sizeof(dir), "/sys/bus/spi/devices/%s", e->d_name);
		if (!is_tuner(dir))
			continue;
		seen = 1;
		snprintf(path, sizeof(path), "%s/driver", dir);
		if (access(path, F_OK)) {
			snprintf(path, sizeof(path), "%s/driver_override", dir);
			if (load_spidev() || write_file(path, "spidev") ||
			    write_file("/sys/bus/spi/drivers/spidev/bind", e->d_name)) {
				fprintf(stderr, "cannot bind spidev to %s\n", e->d_name);
				break;
			}
		}
		snprintf(path, sizeof(path), "%s/spidev", dir);
		sd = opendir(path);
		while (sd && (e = readdir(sd))) {
			if (e->d_name[0] == '.')
				continue;
			snprintf(node, len, "/dev/%s", e->d_name);
			closedir(sd);
			closedir(d);
			return 0;
		}
		if (sd)
			closedir(sd);
		fprintf(stderr, "%s has no spidev node (another driver is bound?)\n", dir);
		break;
	}
	closedir(d);
	if (!seen)
		fprintf(stderr, "no 1seg tuner in the device tree\n");
	return -1;
}

/* Reads TS until the SDT names the 1seg service, for up to NAME_WAIT_S seconds. */
static const char *service_name(void)
{
	double start = now();

	sdt_init(&sdt);
	bbm_com_ts_callback_register(0, on_ts);
	while (!stop && !sdt.done && now() - start < NAME_WAIT_S) {
		wait_intb(50);
		bbm_com_isr(NULL);
	}
	bbm_com_ts_callback_deregister();
	return sdt.done ? sdt.name : NULL;
}

static u32 channel_khz(int ch)
{
	return 473143 + (ch - 13) * 6000;
}

static int chip_up(void)
{
	u16 id = 0;

	/* FCI's power-on: the SPI sync frame, the tuner bridge, then the chip ID. */
	bbm_com_byte_write(NULL, BBM_DM_DATA, 0x00);
	if (bbm_com_i2c_init(NULL, FCI_HPI_TYPE)) {
		fprintf(stderr, "tuner interface init failed\n");
		return -1;
	}
	bbm_com_word_read(NULL, BBM_CHIP_ID_L, &id);
	fprintf(stderr, "chip id 0x%04x\n", id);
	if (bbm_com_probe(NULL)) {
		fprintf(stderr, "not an FC8180 (expected 0x8180)\n");
		return -1;
	}
	if (bbm_com_init(NULL) || bbm_com_tuner_select(NULL, FC8180_TUNER, ISDBT_1_SEG_TYPE)) {
		fprintf(stderr, "FC8180 init failed\n");
		return -1;
	}
	return 0;
}

/* Tunes and reports (to stdout as well with report); returns 1 when it locks. */
static int tune(int ch, u32 khz, int report, int names)
{
	const char *name = NULL;
	s32 rssi = 0;
	int locked;

	if (bbm_com_tuner_set_freq(NULL, khz)) {
		fprintf(stderr, "%u kHz: tuning failed\n", khz);
		return 0;
	}
	locked = bbm_com_scan_status(NULL) == BBM_OK;
	bbm_com_tuner_get_rssi(NULL, &rssi);
	if (locked && names)
		name = service_name();
	fprintf(stderr, "%u kHz: %s, RSSI %d dBm%s%s\n", khz, locked ? "locked" : "no lock", rssi,
		name ? ", " : "", name ? name : "");
	if (report) {
		printf("%d %u %s %d%s%s\n", ch, khz, locked ? "lock" : "none", rssi, name ? " " : "",
		       name ? name : "");
		fflush(stdout);
	}
	return locked;
}

static int usage(const char *argv0)
{
	fprintf(stderr, "usage: %s -c CH | -f KHZ [-t SECONDS] [-o FILE] [-s] [-n] [-v] [-d SPIDEV]\n"
		"       %s -S [-n] [-v] [-d SPIDEV]\n", argv0, argv0);
	return 2;
}

int main(int argc, char **argv)
{
	const char *dev = NULL, *path = NULL;
	char node[300];
	u32 khz = 0, hz = 12500000;
	int opt, status_only = 0, scan = 0, names = 0, ch = 0, ret = 1;
	double seconds = 0, start, last;

	while ((opt = getopt(argc, argv, "c:f:t:o:sSnvd:")) != -1) {
		switch (opt) {
		case 'c': ch = atoi(optarg); khz = channel_khz(ch); break;
		case 'n': names = 1; break;
		case 'f': khz = strtoul(optarg, NULL, 0); break;
		case 't': seconds = atof(optarg); break;
		case 'o': path = optarg; break;
		case 's': status_only = 1; break;
		case 'S': scan = 1; break;
		case 'v': fci_verbose = 1; break;
		case 'd': dev = optarg; break;
		default: return usage(argv[0]);
		}
	}
	if (!scan && !khz)
		return usage(argv[0]);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, on_signal);

	if (!dev) {
		if (find_spidev(node, sizeof(node)))
			return 1;
		dev = node;
	}
	if (hal_spidev_open(dev, hz) || power_on())
		goto out;
	if (chip_up())
		goto off;

	if (scan) {
		for (int c = 13; c <= 62 && !stop; c++) {
			fprintf(stderr, "ch %d: ", c);
			tune(c, channel_khz(c), 1, names);
		}
		ret = 0;
		goto off;
	}
	if (status_only) {
		tune(ch, khz, 1, names);
		ret = 0;
		goto off;
	}
	tune(ch, khz, 0, 0);

	out = path ? fopen(path, "wb") : stdout;
	if (!out) {
		perror(path);
		goto off;
	}
	sdt_init(&sdt);
	bbm_com_ts_callback_register(0, on_ts);
	start = last = now();
	while (!stop && (!seconds || now() - start < seconds)) {
		wait_intb(50);
		bbm_com_isr(NULL);
		if (now() - last >= 5) {
			fprintf(stderr, "%.0f s: %llu packets (%.1f kbit/s), %llu sync errors, %llu with errors\n",
				now() - start, ts_packets, ts_bytes * 8 / (now() - start) / 1000,
				ts_sync_errors, ts_tei);
			last = now();
		}
	}
	bbm_com_ts_callback_deregister();
	if (out != stdout)
		fclose(out);
	ret = 0;
off:
	bbm_com_tuner_deselect(NULL);
	power_off();
	sleep_ms(POFF_WAIT_MS);
out:
	hal_spidev_close();
	return ret;
}
