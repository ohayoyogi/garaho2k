// SPDX-License-Identifier: GPL-2.0-only
/*
 * kyf31-dtv-probe: power the KYF31's 1seg tuner and read its registers over SPI, to
 * identify the chip (an FCI FC8180, going by the stock userspace: chip ID 0x8180 at
 * 0x0026). After power on it sends FCI's SPI sync frame (a zero written to address 0,
 * as FCI's driver does); otherwise it only reads registers.
 *
 *   kyf31-dtv-probe [-d /dev/spidev0.0] [-s HZ] [-k MS] [ADDR[:LEN] ...]
 *
 * Without addresses it dumps 0x0000-0x00ff byte by byte and a few registers the stock
 * library polls. ADDR may be a BB register (0x0000-0xffff) or "rf:REG" for the RF part.
 * -k keeps the tuner powered for MS milliseconds after the reads (default: off at once).
 *
 * The frame (from the stock userspace): 5 header bytes, then the data, in one full-duplex
 * transfer: address low, address high, command | length bits 16-18, length bits 8-15,
 * length bits 0-7. Command 0x40 reads, 0x00 writes; 0x80 is added for an auto-incremented
 * access of more than one byte. The RF part's registers appear at 0x0f00 + REG.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/spi/spidev.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define TLMM_LABEL "1000000.pinctrl"
#define GPIO_LDO_EN 56
#define GPIO_INTB 90
#define PON_WAIT_MS 35
#define CMD_READ 0x40
#define CMD_AINC 0x80
#define RF_BASE 0x0f00

static int spi_fd = -1;

static void msleep(unsigned int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) && errno == EINTR)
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

/* Requests LDO_EN as an output (driven high) and INTB as an input; returns the line fd. */
static int power_on(int chip)
{
	struct gpio_v2_line_request req = { 0 };

	req.offsets[0] = GPIO_LDO_EN;
	req.offsets[1] = GPIO_INTB;
	req.num_lines = 2;
	strcpy(req.consumer, "kyf31-dtv-probe");
	req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
	req.config.num_attrs = 2;
	req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_FLAGS;
	req.config.attrs[0].attr.flags = GPIO_V2_LINE_FLAG_OUTPUT;
	req.config.attrs[0].mask = 1 << 0;
	req.config.attrs[1].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
	req.config.attrs[1].attr.values = 1 << 0;
	req.config.attrs[1].mask = 1 << 0;
	if (ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req)) {
		perror("requesting GPIO 56/90");
		return -1;
	}
	msleep(PON_WAIT_MS);
	return req.fd;
}

static void power_off(int lines)
{
	struct gpio_v2_line_values v = { .bits = 0, .mask = 1 << 0 };

	if (ioctl(lines, GPIO_V2_LINE_SET_VALUES_IOCTL, &v))
		perror("LDO off");
	close(lines);
}

static int intb(int lines)
{
	struct gpio_v2_line_values v = { .mask = 1 << 1 };

	if (ioctl(lines, GPIO_V2_LINE_GET_VALUES_IOCTL, &v))
		return -1;
	return !!(v.bits & (1 << 1));
}

static int spi_open(const char *dev, uint32_t hz)
{
	uint8_t mode = SPI_MODE_0, bits = 8;

	spi_fd = open(dev, O_RDWR | O_CLOEXEC);
	if (spi_fd < 0) {
		perror(dev);
		return -1;
	}
	if (ioctl(spi_fd, SPI_IOC_WR_MODE, &mode) || ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) ||
	    ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz)) {
		perror("configuring SPI");
		return -1;
	}
	return 0;
}

static int bb_read(uint16_t addr, uint8_t *data, uint32_t len)
{
	uint8_t tx[5 + 256] = { 0 }, rx[5 + 256];
	struct spi_ioc_transfer t = { 0 };
	uint8_t cmd = CMD_READ | (len > 1 ? CMD_AINC : 0);

	if (len < 1 || len > 256)
		return -1;
	tx[0] = addr & 0xff;
	tx[1] = addr >> 8;
	tx[2] = cmd | ((len >> 16) & 0x07);
	tx[3] = (len >> 8) & 0xff;
	tx[4] = len & 0xff;
	t.tx_buf = (uintptr_t)tx;
	t.rx_buf = (uintptr_t)rx;
	t.len = 5 + len;
	if (ioctl(spi_fd, SPI_IOC_MESSAGE(1), &t) < 0) {
		perror("SPI transfer");
		return -1;
	}
	memcpy(data, rx + 5, len);
	return 0;
}

static void show(const char *name, uint16_t addr, uint32_t len)
{
	uint8_t d[256];

	if (bb_read(addr, d, len))
		return;
	printf("%-8s 0x%04x:", name, addr);
	for (uint32_t i = 0; i < len; i++)
		printf(" %02x", d[i]);
	printf("\n");
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/spidev0.0";
	uint32_t hz = 12500000, keep = 0;
	int opt, chip, lines;

	while ((opt = getopt(argc, argv, "d:s:k:")) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 's': hz = strtoul(optarg, NULL, 0); break;
		case 'k': keep = strtoul(optarg, NULL, 0); break;
		default:
			fprintf(stderr, "usage: %s [-d DEV] [-s HZ] [-k MS] [ADDR[:LEN]|rf:REG ...]\n", argv[0]);
			return 2;
		}
	}
	if ((chip = open_tlmm()) < 0 || spi_open(dev, hz))
		return 1;
	if ((lines = power_on(chip)) < 0)
		return 1;
	printf("powered; INTB=%d, SPI %u Hz\n", intb(lines), hz);
	{
		/* FCI's sync frame after power on: address 0, write, one zero byte. */
		uint8_t tx[6] = { 0 }, rx[6];
		struct spi_ioc_transfer t = { .tx_buf = (uintptr_t)tx, .rx_buf = (uintptr_t)rx, .len = 6 };

		tx[4] = 1;
		if (ioctl(spi_fd, SPI_IOC_MESSAGE(1), &t) < 0)
			perror("SPI sync frame");
	}

	if (optind == argc) {
		uint8_t row[16];

		for (unsigned int base = 0; base < 0x100; base += 16) {
			printf("bb 0x%04x:", base);
			for (unsigned int i = 0; i < 16; i++) {
				if (bb_read(base + i, &row[i], 1))
					goto out;
				printf(" %02x", row[i]);
			}
			printf("\n");
		}
		/* FC8180 (the FCI GPL driver's probe): 0x8180, little endian. */
		show("chip id", 0x0026, 2);
		/* The registers the stock library reads in its status loop. */
		show("bb", 0x3025, 2);
		show("bb", 0x4113, 2);
		show("bb", 0x5053, 1);
		show("burst", 0x0000, 16);
	}
	for (int i = optind; i < argc; i++) {
		const char *a = argv[i];
		int rf = !strncmp(a, "rf:", 3);
		char *end;
		unsigned long addr = strtoul(rf ? a + 3 : a, &end, 0);
		unsigned long len = *end == ':' ? strtoul(end + 1, NULL, 0) : 1;

		show(rf ? "rf" : "bb", (rf ? RF_BASE : 0) + (addr & 0xffff), len);
	}
	printf("INTB=%d\n", intb(lines));
out:
	if (keep)
		msleep(keep);
	power_off(lines);
	close(spi_fd);
	close(chip);
	return 0;
}
