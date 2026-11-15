// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The FCI driver's host interface (fci_hal.h) and OS layer (fci_oal.h) for userspace:
 * the FC8180's SPI protocol over spidev, as in FCI's fc8180_spi.c (which is a kernel
 * driver), and libc for logging and delays.
 *
 * A frame is 5 header bytes and the data, in one full-duplex transfer: address low,
 * address high, command | length bits 16-18, length bits 8-15, length bits 0-7.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "vendor/fci_types.h"
#include "vendor/fci_hal.h"
#include "vendor/fci_oal.h"
#include "vendor/fc8180_regs.h"
#include "hal_spidev.h"

#define SPI_READ 0x40
#define SPI_WRITE 0x00
#define SPI_AINC 0x80
#define CHIPID (0 << 3)
/* Two halves of the TS buffer is the largest transfer (fc8180_isr.c reads one half). */
#define MAX_DATA (TS_BUF_SIZE)
/* FIFO reads go in frames of whole TS packets that fit spidev's default 4096 bytes. */
#define DATA_CHUNK (188 * 16)

static int spi_fd = -1;
static uint8_t txbuf[5 + MAX_DATA], rxbuf[5 + MAX_DATA];
int fci_verbose;

int hal_spidev_open(const char *dev, uint32_t hz)
{
	uint8_t mode = SPI_MODE_0, bits = 8;

	spi_fd = open(dev, O_RDWR | O_CLOEXEC);
	if (spi_fd < 0) {
		fprintf(stderr, "%s: %s\n", dev, strerror(errno));
		return -1;
	}
	if (ioctl(spi_fd, SPI_IOC_WR_MODE, &mode) || ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) ||
	    ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz)) {
		fprintf(stderr, "configuring %s: %s\n", dev, strerror(errno));
		return -1;
	}
	return 0;
}

void hal_spidev_close(void)
{
	if (spi_fd >= 0)
		close(spi_fd);
	spi_fd = -1;
}

static s32 transfer(u16 addr, u8 command, const u8 *wdata, u8 *rdata, u32 length)
{
	struct spi_ioc_transfer t = { 0 };

	if (spi_fd < 0 || length > MAX_DATA)
		return BBM_NOK;
	txbuf[0] = addr & 0xff;
	txbuf[1] = (addr >> 8) & 0xff;
	txbuf[2] = (command & 0xf0) | CHIPID | ((length >> 16) & 0x07);
	txbuf[3] = (length >> 8) & 0xff;
	txbuf[4] = length & 0xff;
	if (wdata)
		memcpy(txbuf + 5, wdata, length);
	else
		memset(txbuf + 5, 0, length);
	t.tx_buf = (uintptr_t)txbuf;
	t.rx_buf = (uintptr_t)rxbuf;
	t.len = 5 + length;
	t.bits_per_word = 8;
	if (ioctl(spi_fd, SPI_IOC_MESSAGE(1), &t) < 0) {
		fprintf(stderr, "SPI transfer (0x%04x, %u bytes): %s\n", addr, length, strerror(errno));
		return BBM_NOK;
	}
	if (rdata)
		memcpy(rdata, rxbuf + 5, length);
	return BBM_OK;
}

s32 bbm_hostif_select(HANDLE handle, u32 hostif)
{
	(void)handle;
	return hostif == BBM_SPI && spi_fd >= 0 ? BBM_OK : BBM_E_HOSTIF_SELECT;
}

s32 bbm_hostif_deselect(HANDLE handle)
{
	(void)handle;
	return BBM_OK;
}

s32 bbm_read(HANDLE handle, u16 addr, u8 *data)
{
	return bbm_byte_read(handle, addr, data);
}

s32 bbm_byte_read(HANDLE handle, u16 addr, u8 *data)
{
	(void)handle;
	return transfer(addr, SPI_READ, NULL, data, 1) ? BBM_E_BB_READ : BBM_OK;
}

s32 bbm_word_read(HANDLE handle, u16 addr, u16 *data)
{
	u8 b[2];

	(void)handle;
	if (transfer(addr, SPI_READ | SPI_AINC, NULL, b, 2))
		return BBM_E_BB_READ;
	*data = b[0] | b[1] << 8;
	return BBM_OK;
}

s32 bbm_long_read(HANDLE handle, u16 addr, u32 *data)
{
	u8 b[4];

	(void)handle;
	if (transfer(addr, SPI_READ | SPI_AINC, NULL, b, 4))
		return BBM_E_BB_READ;
	*data = b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24;
	return BBM_OK;
}

s32 bbm_bulk_read(HANDLE handle, u16 addr, u8 *data, u16 length)
{
	(void)handle;
	return transfer(addr, SPI_READ | SPI_AINC, NULL, data, length) ? BBM_E_BB_READ : BBM_OK;
}

s32 bbm_write(HANDLE handle, u16 addr, u8 data)
{
	return bbm_byte_write(handle, addr, data);
}

s32 bbm_byte_write(HANDLE handle, u16 addr, u8 data)
{
	(void)handle;
	/* A write to BBM_DM_DATA is FCI's dummy frame (all zeros) that syncs the SPI
	 * interface after power on. */
	if (addr == BBM_DM_DATA) {
		u8 zero = 0;

		return transfer(0x0000, 0x00, &zero, NULL, 1) ? BBM_E_BB_WRITE : BBM_OK;
	}
	return transfer(addr, SPI_WRITE, &data, NULL, 1) ? BBM_E_BB_WRITE : BBM_OK;
}

s32 bbm_word_write(HANDLE handle, u16 addr, u16 data)
{
	u8 b[2] = { data & 0xff, data >> 8 };

	(void)handle;
	return transfer(addr, SPI_WRITE | SPI_AINC, b, NULL, 2) ? BBM_E_BB_WRITE : BBM_OK;
}

s32 bbm_long_write(HANDLE handle, u16 addr, u32 data)
{
	u8 b[4] = { data & 0xff, (data >> 8) & 0xff, (data >> 16) & 0xff, data >> 24 };

	(void)handle;
	return transfer(addr, SPI_WRITE | SPI_AINC, b, NULL, 4) ? BBM_E_BB_WRITE : BBM_OK;
}

s32 bbm_bulk_write(HANDLE handle, u16 addr, u8 *data, u16 length)
{
	(void)handle;
	return transfer(addr, SPI_WRITE | SPI_AINC, data, NULL, length) ? BBM_E_BB_WRITE : BBM_OK;
}

/* A FIFO (TS or AC data): read without auto-increment, in frames that fit spidev's
 * default buffer (4096 bytes for the whole transfer, header included). */
s32 bbm_data(HANDLE handle, u16 addr, u8 *data, u32 length)
{
	(void)handle;
	while (length) {
		u32 n = length > DATA_CHUNK ? DATA_CHUNK : length;

		if (transfer(addr, SPI_READ, NULL, data, n))
			return BBM_E_BB_READ;
		data += n;
		length -= n;
	}
	return BBM_OK;
}

void print_log(HANDLE handle, s8 *fmt, ...)
{
	va_list ap;

	(void)handle;
	if (!fci_verbose)
		return;
	va_start(ap, fmt);
	vfprintf(stderr, (const char *)fmt, ap);
	va_end(ap);
}

void ms_wait(s32 ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

/* One thread drives the chip: nothing to lock. */
void OAL_CREATE_SEMAPHORE(void) {}
void OAL_DELETE_SEMAPHORE(void) {}
void OAL_OBTAIN_SEMAPHORE(void) {}
void OAL_RELEASE_SEMAPHORE(void) {}
