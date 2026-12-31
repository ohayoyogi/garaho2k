// SPDX-License-Identifier: GPL-2.0
/*
 * kyf31-pixcam on a pretended camera, for test-pixcam.sh: the real program, with the
 * device nodes, the ioctls and the frames made up here.
 * FAKE_STALL=N    no more frames after the Nth, until the stream is started again (what a
 *                 suspend does to it)
 * FAKE_STALLS=N   how many times that happens (default 1; -1: each stream gives no frame)
 * At its exit it prints on stderr how many frames and stream starts there were.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define W 1632
#define H 1224
#define PERIOD_MS 33
#define FD_VIDEO 1000
#define FD_SENSOR 1001
#define FD_PIX 1002
#define FD_LENS 1003

static int ctrls[4][8], frames, starts, streaming, stalled, queued[8], nqueued, bad;
static int stall_at = -1, stalls = 1;
static double next_ms;
static uint8_t *image;

static double fake_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int ctrl_slot(unsigned int id)
{
	switch (id) {
	case V4L2_CID_EXPOSURE: return 0;
	case V4L2_CID_ANALOGUE_GAIN: return 1;
	case V4L2_CID_VBLANK: return 2;
	case V4L2_CID_HBLANK: return 3;
	case V4L2_CID_RED_BALANCE: return 4;
	case V4L2_CID_BLUE_BALANCE: return 5;
	case V4L2_CID_FOCUS_ABSOLUTE: return 6;
	}
	return 7;
}

/* ms until the next frame, or -1 when none will come */
static double fake_due(void)
{
	double d;

	if (!streaming || stalled || !nqueued)
		return -1;
	d = next_ms - fake_now();
	return d > 0 ? d : 0;
}

static void fake_sleep(double ms, int *intr)
{
	struct timespec t = { ms / 1e3, fmod(ms, 1e3) * 1e6 };

	*intr = nanosleep(&t, NULL) < 0;
}

static int fake_poll(struct pollfd *p, nfds_t n, int timeout)
{
	double d = fake_due();
	int intr;

	(void)n;
	p->revents = 0;
	if (d < 0 || (timeout >= 0 && d > timeout)) {
		fake_sleep(timeout < 0 ? 1e6 : timeout, &intr);
		if (intr) {
			errno = EINTR;
			return -1;
		}
		return 0;
	}
	fake_sleep(d, &intr);
	if (intr) {
		errno = EINTR;
		return -1;
	}
	p->revents = POLLIN;
	return 1;
}

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
	struct v4l2_control *c = arg;
	struct v4l2_queryctrl *qc = arg;
	struct v4l2_buffer *b = arg;
	int unit = fd - FD_VIDEO, intr;
	double d;

	switch (req) {
	case VIDIOC_G_CTRL:
		c->value = ctrls[unit][ctrl_slot(c->id)];
		return 0;
	case VIDIOC_S_CTRL:
		ctrls[unit][ctrl_slot(c->id)] = c->value;
		return 0;
	case VIDIOC_QUERYCTRL:
		qc->minimum = qc->id == V4L2_CID_VBLANK ? 40 : qc->id == V4L2_CID_ANALOGUE_GAIN ? 128 : 4;
		qc->maximum = qc->id == V4L2_CID_VBLANK ? 30000 : qc->id == V4L2_CID_ANALOGUE_GAIN ? 2047 : 30000;
		return 0;
	case VIDIOC_G_EXT_CTRLS:
		((struct v4l2_ext_controls *)arg)->controls->value64 = 72000000;
		return 0;
	case VIDIOC_SUBDEV_G_FMT:
		((struct v4l2_subdev_format *)arg)->format.width = W;
		((struct v4l2_subdev_format *)arg)->format.height = H;
		return 0;
	case VIDIOC_S_FMT:
		((struct v4l2_format *)arg)->fmt.pix_mp.plane_fmt[0].bytesperline = W;
		return 0;
	case VIDIOC_REQBUFS:
		return 0;
	case VIDIOC_QUERYBUF:
		b->m.planes[0].length = W * H * 3 / 2;
		return 0;
	case VIDIOC_QBUF:
		for (int i = 0; i < nqueued; i++)
			if (queued[i] == (int)b->index)
				bad++;		/* queued twice */
		queued[nqueued++] = b->index;
		return 0;
	case VIDIOC_STREAMON:
		if (streaming || !nqueued)
			bad++;
		streaming = 1;
		starts++;
		stalled = stalls < 0;
		next_ms = fake_now() + 2 * PERIOD_MS;
		return 0;
	case VIDIOC_STREAMOFF:
		streaming = nqueued = 0;	/* the driver gives every buffer back */
		return 0;
	case VIDIOC_DQBUF:
		d = fake_due();
		fake_sleep(d < 0 ? 1e6 : d, &intr);
		if (intr) {
			errno = EINTR;
			return -1;
		}
		b->index = queued[0];
		memmove(queued, queued + 1, --nqueued * sizeof(*queued));
		b->timestamp.tv_sec = next_ms / 1e3;
		b->timestamp.tv_usec = fmod(next_ms, 1e3) * 1e3;
		next_ms += PERIOD_MS;
		if (next_ms < fake_now())
			next_ms = fake_now();
		if (++frames == stall_at && stalls > 0) {
			stalled = 1;
			stall_at += frames;
			stalls--;
		}
		return 0;
	}
	errno = ENOTTY;
	return -1;
}

static void fake_report(void)
{
	fprintf(stderr, "fake: frames=%d starts=%d bad=%d\n", frames, starts, bad);
}

static FILE *fake_fopen(const char *path, const char *mode)
{
	static const char *const names[] = { "msm_vfe0_video3", "ov8858", "msm_vfe0_pix", "bu64243" };
	unsigned int i;

	if (strncmp(path, "/sys/class/video4linux/", 23))
		return fopen(path, mode);
	if (sscanf(path, "/sys/class/video4linux/video%u/", &i) == 1)
		i = i ? 9 : 0;
	else if (sscanf(path, "/sys/class/video4linux/v4l-subdev%u/", &i) == 1)
		i++;
	else
		i = 9;
	return i < 4 ? fmemopen((void *)names[i], strlen(names[i]), "r") : NULL;
}

static int fake_open(const char *path, int flags)
{
	unsigned int i;

	(void)flags;
	if (!strcmp(path, "/dev/video0"))
		return FD_VIDEO;
	return sscanf(path, "/dev/v4l-subdev%u", &i) == 1 ? (int)(FD_SENSOR + i) : -1;
}

static void *fake_mmap(void *a, size_t len, int prot, int flags, int fd, off_t off)
{
	(void)a, (void)prot, (void)flags, (void)fd, (void)off;
	if (!image) {
		image = malloc(len);
		for (size_t i = 0; i < len; i++)
			image[i] = i < W * H ? 90 + i % W / 60 + (i / 8 % 2) * 8 : 128;
	}
	return image;
}

#define ioctl fake_ioctl
#define poll fake_poll
#define fopen fake_fopen
#define open fake_open
#define mmap fake_mmap
#define main pixcam_main
#include "../device-tools/kyf31-pixcam.c"
#undef main

int main(int argc, char **argv)
{
	const char *s = getenv("FAKE_STALL"), *n = getenv("FAKE_STALLS");

	ctrls[1][0] = 1000;
	ctrls[1][1] = 128;
	ctrls[1][2] = 40;
	ctrls[1][3] = 300;
	ctrls[2][4] = ctrls[2][5] = 200;
	if (s)
		stall_at = atoi(s);
	if (n)
		stalls = atoi(n);
	atexit(fake_report);
	return pixcam_main(argc, argv);
}
