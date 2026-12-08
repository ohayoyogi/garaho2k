// SPDX-License-Identifier: GPL-2.0
/*
 * kyf31-af: one-shot contrast autofocus for the KYF31's main camera under mainline Linux.
 *
 * Streams the OV8858's raw 10-bit Bayer (pBAA) from the camss RDI path, moves the lens
 * (BU64243, V4L2_CID_FOCUS_ABSOLUTE on its subdev) through a coarse and then a fine sweep,
 * scores each position by the gradient energy of the green pixels in a centre window, and
 * leaves the focus control at the best position. The lens driver parks the lens when the
 * subdev is closed and restores the control value when it is opened again, so a following
 * libcamera capture (which opens the lens) shoots at that position.
 *
 * The media pipeline must already be set up for the raw path at the given size (as
 * kyf31-camera does): csiphy0 -> csid0 -> ispif0 -> vfe0_rdi0, SBGGR10_1X10.
 *
 *   kyf31-af [-v /dev/video0] [-l /dev/v4l-subdevN] [-s 1632x1224] [-w window%]
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define NBUF		4
#define SETTLE_FRAMES	2	/* frames dropped after each lens move */
#define POS_MAX		1023

struct buf {
	void *p;
	size_t len;
};

static int vfd, lfd;
static struct buf bufs[NBUF];
static unsigned int width = 1632, height = 1224, stride, win_pct = 30;

static int xioctl(int fd, unsigned long req, void *arg)
{
	int r;

	do
		r = ioctl(fd, req, arg);
	while (r < 0 && errno == EINTR);
	return r;
}

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static void set_focus(int pos)
{
	struct v4l2_control c = { .id = V4L2_CID_FOCUS_ABSOLUTE, .value = pos };

	if (xioctl(lfd, VIDIOC_S_CTRL, &c) < 0)
		die("VIDIOC_S_CTRL focus");
}

/* Green samples of a packed RAW10 BGGR line: G sits at odd x on even rows, even x on odd */
static inline unsigned int px(const uint8_t *line, unsigned int x)
{
	const uint8_t *g = line + (x / 4) * 5;

	return (g[x % 4] << 2) | ((g[4] >> ((x % 4) * 2)) & 3);
}

static uint64_t score(const uint8_t *img)
{
	unsigned int ww = width * win_pct / 100 & ~3u, wh = height * win_pct / 100 & ~1u;
	unsigned int x0 = (width - ww) / 2 & ~3u, y0 = (height - wh) / 2 & ~1u;
	uint64_t s = 0;

	for (unsigned int y = y0; y < y0 + wh; y++) {
		const uint8_t *l = img + (size_t)y * stride;
		/* step 2 keeps to one colour: green pixels on every row (BGGR) */
		unsigned int xs = x0 + ((y & 1) ? 0 : 1);

		for (unsigned int x = xs; x + 2 < x0 + ww; x += 2) {
			int d = (int)px(l, x + 2) - (int)px(l, x);

			s += (uint64_t)(d * d);
		}
	}
	return s;
}

/* Dequeue (and requeue) n frames; return the score of the last one */
static uint64_t frames(int n)
{
	uint64_t s = 0;

	for (int i = 0; i < n; i++) {
		struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
					 .memory = V4L2_MEMORY_MMAP };
		struct v4l2_plane pl[1] = {};

		b.m.planes = pl;
		b.length = 1;
		if (xioctl(vfd, VIDIOC_DQBUF, &b) < 0)
			die("VIDIOC_DQBUF");
		if (i == n - 1)
			s = score(bufs[b.index].p);
		if (xioctl(vfd, VIDIOC_QBUF, &b) < 0)
			die("VIDIOC_QBUF");
	}
	return s;
}

static uint64_t measure(int pos)
{
	uint64_t s;

	set_focus(pos);
	s = frames(SETTLE_FRAMES + 1);
	fprintf(stderr, "  %4d %llu\n", pos, (unsigned long long)s);
	return s;
}

static int sweep(int from, int to, int step, int best)
{
	uint64_t bs = 0;

	for (int p = from; p <= to; p += step) {
		uint64_t s = measure(p);

		if (s > bs) {
			bs = s;
			best = p;
		}
	}
	return best;
}

int main(int argc, char **argv)
{
	const char *vdev = "/dev/video0", *ldev = NULL;
	char found[64];
	int opt;

	while ((opt = getopt(argc, argv, "v:l:s:w:")) != -1) {
		switch (opt) {
		case 'v': vdev = optarg; break;
		case 'l': ldev = optarg; break;
		case 's':
			if (sscanf(optarg, "%ux%u", &width, &height) != 2)
				return 2;
			break;
		case 'w': win_pct = atoi(optarg); break;
		default:
			fprintf(stderr, "usage: %s [-v video] [-l lens-subdev] [-s WxH] [-w window%%]\n",
				argv[0]);
			return 2;
		}
	}

	if (!ldev) {
		/* the lens subdev is the one named bu64243 */
		for (int i = 0; i < 32 && !ldev; i++) {
			char path[96], name[64] = "";
			FILE *f;

			snprintf(path, sizeof(path), "/sys/class/video4linux/v4l-subdev%d/name", i);
			f = fopen(path, "r");
			if (!f)
				continue;
			if (fgets(name, sizeof(name), f) && strstr(name, "bu64243")) {
				snprintf(found, sizeof(found), "/dev/v4l-subdev%d", i);
				ldev = found;
			}
			fclose(f);
		}
		if (!ldev) {
			fprintf(stderr, "no bu64243 lens subdev\n");
			return 1;
		}
	}

	lfd = open(ldev, O_RDWR);
	if (lfd < 0)
		die(ldev);
	vfd = open(vdev, O_RDWR);
	if (vfd < 0)
		die(vdev);

	struct v4l2_format f = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE };

	f.fmt.pix_mp.width = width;
	f.fmt.pix_mp.height = height;
	f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_SBGGR10P;
	f.fmt.pix_mp.num_planes = 1;
	if (xioctl(vfd, VIDIOC_S_FMT, &f) < 0)
		die("VIDIOC_S_FMT");
	stride = f.fmt.pix_mp.plane_fmt[0].bytesperline;

	struct v4l2_requestbuffers rb = { .count = NBUF, .type = f.type,
					  .memory = V4L2_MEMORY_MMAP };

	if (xioctl(vfd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < NBUF)
		die("VIDIOC_REQBUFS");
	for (unsigned int i = 0; i < NBUF; i++) {
		struct v4l2_plane pl[1] = {};
		struct v4l2_buffer b = { .type = f.type, .memory = V4L2_MEMORY_MMAP,
					 .index = i, .m.planes = pl, .length = 1 };

		if (xioctl(vfd, VIDIOC_QUERYBUF, &b) < 0)
			die("VIDIOC_QUERYBUF");
		bufs[i].len = pl[0].length;
		bufs[i].p = mmap(NULL, pl[0].length, PROT_READ, MAP_SHARED, vfd,
				 pl[0].m.mem_offset);
		if (bufs[i].p == MAP_FAILED)
			die("mmap");
		if (xioctl(vfd, VIDIOC_QBUF, &b) < 0)
			die("VIDIOC_QBUF");
	}

	int type = f.type;

	if (xioctl(vfd, VIDIOC_STREAMON, &type) < 0)
		die("VIDIOC_STREAMON");
	frames(2);	/* let the sensor settle */

	int best = sweep(0, POS_MAX, 64, 0);
	int lo = best - 64 < 0 ? 0 : best - 64, hi = best + 64 > POS_MAX ? POS_MAX : best + 64;

	best = sweep(lo, hi, 16, best);
	set_focus(best);

	xioctl(vfd, VIDIOC_STREAMOFF, &type);
	printf("%d\n", best);
	return 0;
}
