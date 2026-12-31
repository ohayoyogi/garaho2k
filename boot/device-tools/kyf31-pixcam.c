// SPDX-License-Identifier: GPL-2.0
/*
 * kyf31-pixcam: 3A for the KYF31's main camera on the VFE32 pixel path (hardware ISP).
 *
 *   kyf31-pixcam [-n] [-f frames] [-t target]   converge exposure, white balance and
 *                                                focus on the NV12 preview, print them
 *     [-I us,gain,red,blue[,focus]]              start from this (converged) state and
 *                                                only focus; the sweep runs on frames of
 *                                                at most -a ms (33) with more gain
 *   kyf31-pixcam -e us -g gain                   set an exposure on the sensor's mode
 *   kyf31-pixcam [-R] -c in.nv12 WxH out.ppm     convert the last NV12 frame of a file
 *                                                (-R: turned upright; out "-": stdout)
 *     [-k I/N]                                   with -R: only strip I (from 0) of N, cut
 *                                                between rows of 16 lines
 *   kyf31-pixcam -j strip.jpg...                 join the strips' JPEGs (cjpeg -restart 1)
 *                                                into one on stdout, without a loss
 *   kyf31-pixcam -p out.ppm [-s WxH] [-i ms]     preview: keep exposure and white balance
 *                                                converging and replace out.ppm (binary P6,
 *                                                turned upright, fitted into WxH) every ms
 *                                                until SIGTERM/SIGINT, or SIGUSR1 to
 *                                                finish a running focus sweep (or make
 *                                                the first one) before stopping; focusing
 *                                                continuously (not with -n); keep the
 *                                                lens subdev open elsewhere, or it parks
 *     [-o snap.nv12]                             at SIGUSR2, write a whole frame there (by
 *                                                renaming) without stopping: the first one
 *                                                exposed after the signal and in focus
 *
 *   -S sensor -L lens -T tuning                  the subdevs' names (ov8858, bu64243) and
 *                                                the colour tuning ("": none)
 *   -r 90|270                                    how far clockwise "upright" turns the
 *                                                frame, with -R and -p (90); before -c
 *   -B black                                     the sensor's black level (RAW10) for the
 *                                                PIX subdev (it stays set; default: kept)
 *
 * The media pipeline must already route the sensor to msm_vfe0_pix at the preview size
 * (kyf31-pix does). Exposure and analogue gain go to the sensor subdev, white balance to
 * the PIX subdev's red/blue balance controls (they stay set for the next stream), focus
 * to the lens subdev. The last line of output is
 *   exposure_us=N gain=N red=N blue=N focus=N
 * for the capture that follows (kyf31-pixshot).
 *
 * Statistics come from the processed frames themselves: mean luma (centre weighted) for
 * the exposure, the grey-world average of near-neutral pixels for the white balance,
 * luma gradient energy in the centre for the contrast autofocus.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NBUF		4
#define NBUF_BIG	3	/* full resolution: 12 MB each, from 128 MB of CMA */
#define BIG_WIDTH	2000	/* wider frames are the full-resolution mode's */
#define FOCUS_MAX	1023
/*
 * Autofocus: the coarse steps over the whole range, then the fine ones around the best.
 * A near object's contrast peak is about 100 wide, and in a dim room little higher than
 * the noise: steps of 128 can miss it. Stop early after 256 without an improvement.
 */
#define FOCUS_COARSE	64
#define FOCUS_FINE	32
#define FOCUS_DOWN	(256 / FOCUS_COARSE)

struct buf {
	uint8_t *p;
	size_t len;
};

static int vfd, sfd, pfd, lfd = -1;
static struct buf bufs[NBUF];
static int nbufs;
static volatile sig_atomic_t stop;	/* 1: now, 2: once focused */
static double frame_ms;		/* when the frame dq() returned was complete */
static unsigned int width, height, stride;
static int turn = 90;		/* clockwise from the sensor's picture to an upright one */
static unsigned int lines_active;	/* the sensor mode's height */
static int verbose;
/* white balance step: 1 for a still, smaller for the live preview (or the hue hunts) */
static double damp = 1;
static double last_y;		/* the mean luma step_3a saw last */

/* sensor timing of the current mode, from its controls */
static double line_us;
static int vblank_min, vblank_max, exp_margin = 8, gain_min = 128, gain_max = 1984;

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

static int open_node(const char *cls, const char *prefix, const char *name)
{
	char path[128], n[64];

	for (int i = 0; i < 32; i++) {
		FILE *f;

		snprintf(path, sizeof(path), "/sys/class/%s/%s%d/name", cls, prefix, i);
		f = fopen(path, "r");
		if (!f)
			continue;
		n[0] = 0;
		if (fgets(n, sizeof(n), f) && strstr(n, name)) {
			fclose(f);
			snprintf(path, sizeof(path), "/dev/%s%d", prefix, i);
			return open(path, O_RDWR);
		}
		fclose(f);
	}
	return -1;
}

static int get_ctrl(int fd, unsigned int id)
{
	struct v4l2_control c = { .id = id };

	if (xioctl(fd, VIDIOC_G_CTRL, &c) < 0)
		die("VIDIOC_G_CTRL");
	return c.value;
}

static void set_ctrl(int fd, unsigned int id, int v)
{
	struct v4l2_control c = { .id = id, .value = v };

	if (xioctl(fd, VIDIOC_S_CTRL, &c) < 0)
		die("VIDIOC_S_CTRL");
}

static void ctrl_range(int fd, unsigned int id, int *min, int *max)
{
	struct v4l2_queryctrl q = { .id = id };

	if (xioctl(fd, VIDIOC_QUERYCTRL, &q) < 0)
		die("VIDIOC_QUERYCTRL");
	*min = q.minimum;
	*max = q.maximum;
}

/* ------------------------------------------------------------------ exposure */

static int cur_exp, cur_gain, cur_vblank;

/* exposure time (us) and gain (Q7) to the sensor: lengthen frames only when needed */
static void set_exposure(double us, int gain)
{
	int lines = us / line_us + 0.5;
	int vblank = vblank_min;

	if (lines < 4)
		lines = 4;
	if (lines + exp_margin > (int)lines_active + vblank_min)
		vblank = lines + exp_margin - lines_active;
	if (vblank > vblank_max) {
		vblank = vblank_max;
		lines = lines_active + vblank - exp_margin;
	}
	if (gain < gain_min)
		gain = gain_min;
	if (gain > gain_max)
		gain = gain_max;

	/* longer frames first, so that the exposure fits */
	if (vblank > cur_vblank)
		set_ctrl(sfd, V4L2_CID_VBLANK, vblank);
	set_ctrl(sfd, V4L2_CID_EXPOSURE, lines);
	set_ctrl(sfd, V4L2_CID_ANALOGUE_GAIN, gain);
	if (vblank < cur_vblank)
		set_ctrl(sfd, V4L2_CID_VBLANK, vblank);
	cur_exp = lines;
	cur_gain = gain;
	cur_vblank = vblank;
}

/* ----------------------------------------------------------------- streaming */

static void q(int i)
{
	struct v4l2_plane pl[1] = {};
	struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
				 .memory = V4L2_MEMORY_MMAP, .index = i,
				 .m.planes = pl, .length = 1 };

	if (xioctl(vfd, VIDIOC_QBUF, &b) < 0)
		die("VIDIOC_QBUF");
}

/*
 * The next frame's index, or -1 when asked to stop (1) while there is none. No frame may be
 * held by the caller.
 *
 * A suspend powers the camera down under a running stream, and the driver does not start it
 * again: no frame would ever come. Starting the stream again powers the path up and sets the
 * sensor as at the first start.
 */
static int dq(void)
{
	struct v4l2_plane pl[1] = {};
	struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
				 .memory = V4L2_MEMORY_MMAP, .m.planes = pl, .length = 1 };
	struct pollfd p = { .fd = vfd, .events = POLLIN };
	int type = b.type;

	for (int tries = 0;; tries++) {
		/* the longest frames are a fraction of a second; the first one takes two */
		int r, limit = 1000 + 2 * (lines_active + cur_vblank) * line_us / 1e3;

		while ((r = poll(&p, 1, limit)) < 0 && errno == EINTR)
			if (stop == 1)
				return -1;
		if (r > 0 && (p.revents & POLLIN))
			break;
		if (stop == 1)
			return -1;
		if (tries == 3) {
			fprintf(stderr, "no frames from the camera\n");
			exit(1);
		}
		fprintf(stderr, "no frame within %d ms: starting the stream again\n", limit);
		xioctl(vfd, VIDIOC_STREAMOFF, &type);
		for (int i = 0; i < nbufs; i++)
			q(i);
		if (xioctl(vfd, VIDIOC_STREAMON, &type) < 0) {
			perror("VIDIOC_STREAMON");
			usleep(200000);
		}
	}
	if (xioctl(vfd, VIDIOC_DQBUF, &b) < 0)
		die("VIDIOC_DQBUF");
	frame_ms = b.timestamp.tv_sec * 1e3 + b.timestamp.tv_usec / 1e3;
	return b.index;
}

/* drop n frames, keep the next one dequeued: returns its index */
static int frame_after(int n)
{
	int i = dq();

	while (n-- > 0) {
		q(i);
		i = dq();
	}
	return i;
}

/* ---------------------------------------------------------------- statistics */

/*
 * The frames are mapped uncached, where every byte read costs a trip to the RAM: work on
 * copies of the lines that are needed. slot: which of the copies to replace.
 */
#define MAX_WIDTH 4096
static const uint8_t *line_copy(int slot, const uint8_t *line, unsigned int from, unsigned int len)
{
	static uint8_t copies[4][MAX_WIDTH];

	memcpy(copies[slot] + from, line + from, len);
	return copies[slot];
}

struct stats {
	double y;		/* centre-weighted mean luma */
	double r, g, b;		/* linear means of near-neutral pixels */
	int grey;		/* how many of them */
	double clipped;		/* fraction of luma at 250 and above */
};

static double lin(double v)
{
	v /= 255;
	if (v <= 0.04045)
		return v / 12.92;
	return pow((v + 0.055) / 1.055, 2.4);
}

static void get_stats(const uint8_t *img, struct stats *s)
{
	const uint8_t *uv = img + (size_t)stride * height;
	double wsum = 0, ysum = 0;
	unsigned int n = 0, clip = 0;

	memset(s, 0, sizeof(*s));
	/* as many samples in full resolution as in the binned mode */
	const unsigned int step = width > BIG_WIDTH ? 16 : 8;

	for (unsigned int y = 0; y < height; y += step) {
		const uint8_t *luma = line_copy(0, img + (size_t)y * stride, 0, width);
		const uint8_t *chroma = line_copy(1, uv + (size_t)(y / 2) * stride, 0, width);

		for (unsigned int x = 0; x < width; x += step) {
			int Y = luma[x];
			const uint8_t *c = chroma + (x & ~1u);
			double U = c[0] - 128.0, V = c[1] - 128.0;
			/* centre weighting: 3 in the middle third, 1 elsewhere */
			double w = (x > width / 3 && x < 2 * width / 3 &&
				    y > height / 3 && y < 2 * height / 3) ? 3 : 1;

			ysum += w * Y;
			wsum += w;
			n++;
			if (Y >= 250)
				clip++;
			if (Y < 30 || Y > 235)
				continue;
			/* near-neutral: chroma small relative to luma */
			if (fabs(U) + fabs(V) > 0.25 * Y + 8)
				continue;
			s->r += lin(Y + 1.402 * V);
			s->g += lin(Y - 0.344 * U - 0.714 * V);
			s->b += lin(Y + 1.772 * U);
			s->grey++;
		}
	}
	s->y = ysum / wsum;
	s->clipped = (double)clip / n;
}

/* luma gradient energy of the centre window, for the autofocus */
static double sharpness(const uint8_t *img)
{
	unsigned int x0 = width * 35 / 100, x1 = width * 65 / 100;
	unsigned int y0 = height * 35 / 100, y1 = height * 65 / 100;
	double e = 0;

	/*
	 * In full resolution, neighbouring pixels differ by noise more than by focus: compare
	 * means of 2x2 pixels, as the binned mode's are.
	 */
	if (width > BIG_WIDTH) {
		for (unsigned int y = y0; y + 3 < y1; y += 4) {
			const uint8_t *in = img + (size_t)y * stride, *l[4];

			for (int i = 0; i < 4; i++)
				l[i] = line_copy(i, in + (size_t)i * stride, x0 & ~1u,
						 x1 - (x0 & ~1u));
			for (unsigned int x = x0 & ~1u; x + 3 < x1; x += 2) {
				int a = l[0][x] + l[0][x + 1] + l[1][x] + l[1][x + 1];
				int b = l[0][x + 2] + l[0][x + 3] + l[1][x + 2] + l[1][x + 3];
				int c = l[2][x] + l[2][x + 1] + l[3][x] + l[3][x + 1];

				e += ((b - a) * (b - a) + (c - a) * (c - a)) / 16.0;
			}
		}
		return e;
	}
	for (unsigned int y = y0; y < y1; y += 2) {
		const uint8_t *l = line_copy(0, img + (size_t)y * stride, x0, x1 + 1 - x0);
		const uint8_t *m = line_copy(1, img + (size_t)(y + 1) * stride, x0, x1 - x0);

		for (unsigned int x = x0; x < x1; x++) {
			int d = l[x + 1] - l[x], d2 = m[x] - l[x];

			e += d * d + d2 * d2;
		}
	}
	return e;
}

/* ----------------------------------------------------------------------- 3A */

static double exposure_us(void)
{
	return cur_exp * line_us;
}

/*
 * One step of exposure and white balance from a frame. Returns 1 when both are within
 * tolerance. The sensor and the ISP take about two frames to show a change, so callers
 * drop frames between steps.
 */
static int step_3a(const uint8_t *img, double target, double max_us, int *red, int *blue)
{
	struct stats s;
	double total, want, ratio;
	int done = 1;

	get_stats(img, &s);
	last_y = s.y;

	/* exposure: total = time * gain; prefer time up to max_us, then gain */
	ratio = target / (s.y < 1 ? 1 : s.y);
	if (s.clipped > 0.02 && ratio > 0.8)
		ratio = 0.8;		/* pull highlights back */
	/* the curve is roughly gamma 2.2: luma ratio r needs about r^2.2 more light */
	ratio = pow(ratio, 2.2);
	if (ratio > 8)
		ratio = 8;
	if (ratio < 0.125)
		ratio = 0.125;
	if (fabs(s.y - target) > target * 0.08)
		done = 0;
	/* too dark at the longest exposure and the highest gain: nothing more to do */
	if (ratio > 1 && exposure_us() >= max_us * 0.95 && cur_gain >= gain_max)
		done = 1;
	total = exposure_us() * cur_gain / 128.0;
	want = total * (done ? 1 : ratio);
	if (!done) {
		double t = want, g = 128;

		if (t > max_us) {
			g = 128 * t / max_us;
			t = max_us;
		}
		set_exposure(t, g + 0.5);
	}

	/* white balance: make the neutral pixels grey in linear light */
	if (s.grey > 50) {
		double rr = s.g / s.r, bb = s.g / s.b;

		if (fabs(rr - 1) > 0.03 || fabs(bb - 1) > 0.03)
			done = 0;
		/* the preview leaves small errors alone, or the hue keeps hunting */
		if (damp < 1 && fabs(rr - 1) < 0.04)
			rr = 1;
		if (damp < 1 && fabs(bb - 1) < 0.04)
			bb = 1;
		*red = *red * pow(rr, 0.8 * damp) + 0.5;
		*blue = *blue * pow(bb, 0.8 * damp) + 0.5;
		if (*red < 32) *red = 32;
		if (*red > 511) *red = 511;
		if (*blue < 32) *blue = 32;
		if (*blue > 511) *blue = 511;
		set_ctrl(pfd, V4L2_CID_RED_BALANCE, *red);
		set_ctrl(pfd, V4L2_CID_BLUE_BALANCE, *blue);
	}

	if (verbose)
		fprintf(stderr, "  Y %.1f clip %.3f grey %d  exp %.0fus gain %d  r %d b %d%s\n",
			s.y, s.clipped, s.grey, exposure_us(), cur_gain, *red, *blue,
			done ? "  ok" : "");
	return done;
}

/*
 * Contrast at each lens position, keeping the sharpest. With early set, stop once the
 * contrast has fallen clearly for FOCUS_DOWN positions after a peak: most scenes are
 * far away, so the sweep from 0 (infinity) usually ends after a few positions.
 */
static int focus_sweep(int from, int to, int step, int best, int early)
{
	double bs = -1;
	int down = 0;

	for (int p = from; p <= to; p += step) {
		int i;
		double e;

		set_ctrl(lfd, V4L2_CID_FOCUS_ABSOLUTE, p);
		i = frame_after(2);
		e = sharpness(bufs[i].p);
		q(i);
		if (verbose)
			fprintf(stderr, "  focus %4d %.0f\n", p, e);
		if (e > bs) {
			bs = e;
			best = p;
			down = 0;
		} else if (early && e < bs * 0.85 && ++down >= FOCUS_DOWN) {
			break;
		}
	}
	return best;
}

/* ------------------------------------------------------------ colour matrix */

#define MAXT 16
static int nawb, nccm;
static double awb_ct[MAXT], awb_r[MAXT], awb_b[MAXT], ccm_ct[MAXT], ccm_m[MAXT][9];

static int load_tuning(const char *path)
{
	char line[512];
	FILE *f = fopen(path, "r");

	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f)) {
		double *m = ccm_m[nccm];

		if (nawb < MAXT && sscanf(line, "awb %lf %lf %lf", &awb_ct[nawb], &awb_r[nawb],
					  &awb_b[nawb]) == 3)
			nawb++;
		else if (nccm < MAXT &&
			 sscanf(line, "ccm %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &ccm_ct[nccm],
				&m[0], &m[1], &m[2], &m[3], &m[4], &m[5], &m[6], &m[7], &m[8]) == 10)
			nccm++;
	}
	fclose(f);
	return 0;
}

/* colour temperature of the white balance gains: nearest point on the reference curve */
static double estimate_ct(double r, double b)
{
	double best = 1e9, ct = 5000;

	for (int i = 0; i + 1 < nawb; i++) {
		for (int k = 0; k <= 20; k++) {
			double t = k / 20.0;
			double cr = awb_r[i] + t * (awb_r[i + 1] - awb_r[i]);
			double cb = awb_b[i] + t * (awb_b[i + 1] - awb_b[i]);
			double d = (cr - r) * (cr - r) + (cb - b) * (cb - b);

			if (d < best) {
				best = d;
				ct = awb_ct[i] + t * (awb_ct[i + 1] - awb_ct[i]);
			}
		}
	}
	return ct;
}

/*
 * The kernel reads the matrix when a white balance control changes, and V4L2 drops the
 * write of a value that is already set: write another one first.
 */
static void apply_ccm(int red)
{
	set_ctrl(pfd, V4L2_CID_RED_BALANCE, red ^ 1);
	set_ctrl(pfd, V4L2_CID_RED_BALANCE, red);
}

/*
 * Take the matrix off again: the last run's is still in the kernel, and step_3a's white
 * balance measures behind it. The matrix spreads red and blue apart two to three times,
 * so that a still's full step overshoots there, back and forth, and ends green or pink.
 */
static void clear_ccm(int red)
{
	FILE *f = fopen("/sys/module/qcom_camss/parameters/pix_ccm", "w");

	if (!f)
		return;
	fputs("128,0,0,0,128,0,0,0,128", f);
	fclose(f);
	apply_ccm(red);
}

/*
 * Interpolate the matrix for the colour temperature, ease it towards identity at high
 * gain (it amplifies noise), and hand it to the kernel. apply_ccm() hands it
 * to the running stream; the next stream picks it up too.
 */
static void set_ccm(double ct, int gain, int red)
{
	double m[9], k = 1;
	int i, j;
	FILE *f;

	if (!nccm)
		return;
	for (i = 0; i + 1 < nccm && ct > ccm_ct[i + 1]; i++)
		;
	if (ct <= ccm_ct[0] || nccm == 1) {
		memcpy(m, ccm_m[0], sizeof(m));
	} else if (i + 1 >= nccm) {
		memcpy(m, ccm_m[nccm - 1], sizeof(m));
	} else {
		double t = (ct - ccm_ct[i]) / (ccm_ct[i + 1] - ccm_ct[i]);

		for (j = 0; j < 9; j++)
			m[j] = ccm_m[i][j] + t * (ccm_m[i + 1][j] - ccm_m[i][j]);
	}
	if (gain > 512)		/* 4x: full matrix; 15.5x: half way to identity */
		k = 1 - 0.5 * (gain - 512) / (gain_max - 512.0);

	f = fopen("/sys/module/qcom_camss/parameters/pix_ccm", "w");
	if (!f)
		return;
	for (j = 0; j < 9; j++) {
		double v = (j % 4 == 0 ? 1 : 0) + k * (m[j] - (j % 4 == 0 ? 1 : 0));

		fprintf(f, "%s%d", j ? "," : "", (int)lround(v * 128));
	}
	fclose(f);
	apply_ccm(red);
	if (verbose)
		fprintf(stderr, "  ccm for %.0fK, strength %.2f\n", ct, k);
}

/* -------------------------------------------------------------- conversion */

/*
 * One NV12 pixel to RGB. Near the clip the chroma is not trustworthy: green clips first,
 * so red and blue (white balanced, then mixed by the matrix) run on and bright areas turn
 * pink. Fade the chroma out from luma 200 to 248.
 */
static inline void yuv_rgb(int Y, int u, int v, uint8_t *o)
{
	int yy = Y << 10, r, g, b;

	if (Y > 200) {
		int f = Y >= 248 ? 0 : (248 - Y) * 1024 / 48;

		u = u * f >> 10;
		v = v * f >> 10;
	}
	r = (yy + 1436 * v) >> 10;
	g = (yy - 352 * u - 731 * v) >> 10;
	b = (yy + 1815 * u) >> 10;
	o[0] = r < 0 ? 0 : r > 255 ? 255 : r;
	o[1] = g < 0 ? 0 : g > 255 ? 255 : g;
	o[2] = b < 0 ? 0 : b > 255 ? 255 : b;
}

/*
 * The rotated conversion runs on all CPUs, in bands of output rows. The caller writes the
 * bands in order as they are ready, so that the JPEG encoder works at the same time.
 */
#define BAND 64
static struct {
	const uint8_t *in;
	uint8_t *out;
	unsigned int w, h, top, rows, next, bands;
	unsigned char *ready;
	pthread_mutex_t lock;
	pthread_cond_t cond;
} rot = { .lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER };

static void *rotate_bands(void *arg)
{
	unsigned int w = rot.w, h = rot.h;
	int back = turn == 270, step = back ? -1 : 1;

	(void)arg;
	for (;;) {
		unsigned int b, x0, x1;

		pthread_mutex_lock(&rot.lock);
		b = rot.next < rot.bands ? rot.next++ : rot.bands;
		pthread_mutex_unlock(&rot.lock);
		if (b == rot.bands)
			return NULL;
		/* output row x is input column x, or for 270 degrees the xth from the end */
		x0 = rot.top + b * BAND;
		x1 = b + 1 < rot.bands ? x0 + BAND : rot.top + rot.rows;
		/* tiles, so that neither the reads nor the writes stride across the frame */
		for (unsigned int ty = 0; ty < h; ty += 32)
			for (unsigned int tx = x0; tx < x1; tx += 32)
				for (unsigned int y = ty; y < ty + 32 && y < h; y++) {
					const uint8_t *Y = rot.in + (size_t)y * w;
					const uint8_t *C = rot.in + (size_t)w * h +
							   (size_t)(y / 2) * w;

					unsigned int ix = back ? w - 1 - tx : tx;
					uint8_t *o = rot.out + ((size_t)(tx - rot.top) * h +
								(back ? y : h - 1 - y)) * 3;

					for (unsigned int x = tx; x < tx + 32 && x < x1; x++) {
						yuv_rgb(Y[ix], C[ix & ~1u] - 128,
							C[(ix & ~1u) + 1] - 128, o);
						ix += step;
						o += (size_t)h * 3;
					}
				}
		pthread_mutex_lock(&rot.lock);
		rot.ready[b] = 1;
		pthread_cond_signal(&rot.cond);
		pthread_mutex_unlock(&rot.lock);
	}
}

static int convert(const char *in, const char *size, const char *out, int rotate,
		   unsigned int strip, unsigned int strips)
{
	unsigned int w, h;
	size_t fs;
	const uint8_t *d;
	uint8_t *row;
	FILE *o;
	struct stat st;
	size_t skip, page = sysconf(_SC_PAGESIZE);
	int fd;

	if (sscanf(size, "%ux%u", &w, &h) != 2)
		return 2;
	fs = (size_t)w * h * 3 / 2;
	if (!fs)
		return 2;
	fd = open(in, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) < 0)
		die(in);
	if ((size_t)st.st_size < fs) {
		fprintf(stderr, "%s: short\n", in);
		return 1;
	}
	skip = st.st_size / fs * fs - fs;	/* the last whole frame */
	d = mmap(NULL, fs + skip % page, PROT_READ, MAP_PRIVATE, fd, skip - skip % page);
	row = malloc((size_t)w * 3);
	if (d == MAP_FAILED || !row)
		die("read");
	d += skip % page;
	close(fd);

	o = strcmp(out, "-") ? fopen(out, "wb") : stdout;
	if (!o)
		die(out);
	if (rotate) {
		/*
		 * Turned 90 degrees clockwise, out(x, y) is in(y, h - 1 - x); turned 270,
		 * in(w - 1 - y, x).
		 */
		unsigned int ow = h;
		/* the strip's output rows; each is an input column */
		unsigned int top = strip * (w / 16) / strips * 16;
		unsigned int end = strip + 1 == strips ? w : (strip + 1) * (w / 16) / strips * 16;
		unsigned int oh = end - top;
		long cpus = strips > 1 ? 0 : sysconf(_SC_NPROCESSORS_ONLN);
		pthread_t t[8];
		int n = 0;

		rot.in = d;
		rot.w = w;
		rot.h = h;
		rot.top = top;
		rot.rows = oh;
		rot.bands = (oh + BAND - 1) / BAND;
		rot.out = malloc((size_t)ow * oh * 3);
		rot.ready = calloc(rot.bands, 1);
		if (!rot.out || !rot.ready)
			die("malloc");
		while (n < cpus && n < 8 && !pthread_create(&t[n], NULL, rotate_bands, NULL))
			n++;
		if (!n)
			rotate_bands(NULL);
		fprintf(o, "P6\n%u %u\n255\n", ow, oh);
		for (unsigned int b = 0; b < rot.bands; b++) {
			unsigned int y0 = b * BAND, y1 = y0 + BAND < oh ? y0 + BAND : oh;
			size_t bytes = (size_t)(y1 - y0) * ow * 3;

			pthread_mutex_lock(&rot.lock);
			while (!rot.ready[b])
				pthread_cond_wait(&rot.cond, &rot.lock);
			pthread_mutex_unlock(&rot.lock);
			if (fwrite(rot.out + (size_t)y0 * ow * 3, 1, bytes, o) != bytes)
				die("write");
		}
		while (n > 0)
			pthread_join(t[--n], NULL);
		free(rot.out);
		free(rot.ready);
	} else {
		fprintf(o, "P6\n%u %u\n255\n", w, h);
		for (unsigned int y = 0; y < h; y++) {
			const uint8_t *Y = d + (size_t)y * w;
			const uint8_t *C = d + (size_t)w * h + (size_t)(y / 2) * w;

			for (unsigned int x = 0; x < w; x++)
				yuv_rgb(Y[x], C[x & ~1u] - 128, C[(x & ~1u) + 1] - 128, row + 3 * x);
			fwrite(row, 1, (size_t)w * 3, o);
		}
	}
	free(row);
	if (fclose(o) != 0)
		die("write");
	return 0;
}

/*
 * Join JPEGs of horizontal strips, made with the same tables and a restart marker after
 * every row of blocks. The coded data is independent between restarts, so it only needs the
 * markers counted through and the whole height in the header.
 */
static uint8_t *read_all(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	struct stat st;
	uint8_t *d;

	if (!f || fstat(fileno(f), &st) < 0)
		die(path);
	*len = st.st_size;
	d = malloc(*len + 1);
	if (!d || fread(d, 1, *len, f) != *len)
		die(path);
	fclose(f);
	return d;
}

/* the offset of the coded data, or 0; *sof: of the frame header's height */
static size_t jpeg_header(const uint8_t *d, size_t len, size_t *sof, int *restarts)
{
	size_t p = 2;

	*sof = 0;
	*restarts = 0;
	if (len < 4 || d[0] != 0xff || d[1] != 0xd8 || d[len - 2] != 0xff || d[len - 1] != 0xd9)
		return 0;
	while (p + 4 <= len && d[p] == 0xff) {
		size_t n = d[p + 2] << 8 | d[p + 3];

		if (n < 2 || p + 2 + n > len)
			return 0;
		if (d[p + 1] == 0xc0 && n >= 8)		/* baseline only */
			*sof = p + 5;
		if (d[p + 1] == 0xdd)
			*restarts = 1;
		if (d[p + 1] == 0xda)
			return *sof ? p + 2 + n : 0;
		p += 2 + n;
	}
	return 0;
}

static int join(int n, char **paths)
{
	unsigned int height = 0, marker = 0;
	size_t first = 0, sof = 0;
	uint8_t *head = NULL;

	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < n; i++) {
			size_t len, data, s;
			int restarts;
			uint8_t *d = read_all(paths[i], &len);

			data = jpeg_header(d, len, &s, &restarts);
			if (!data || !restarts) {
				fprintf(stderr, "%s: not a strip\n", paths[i]);
				return 1;
			}
			if (!pass) {
				unsigned int h = d[s] << 8 | d[s + 1];

				height += h;
				/* only the last may end within a row of blocks */
				if (i + 1 < n && h % 16) {
					fprintf(stderr, "%s: %u lines\n", paths[i], h);
					return 1;
				}
				d[s] = d[s + 1] = 0;
				if (!i) {
					head = d;
					first = data;
					sof = s;
					continue;
				}
				if (data != first || memcmp(d, head, first)) {
					fprintf(stderr, "%s: other settings\n", paths[i]);
					return 1;
				}
			} else {
				size_t end = len - 2, from = data;

				if (i) {
					putchar(0xff);
					putchar(0xd0 + marker++ % 8);
				}
				for (size_t p = data; p + 1 < end; p++) {
					if (d[p] != 0xff || d[p + 1] < 0xd0 || d[p + 1] > 0xd7)
						continue;
					d[p + 1] = 0xd0 + marker++ % 8;
				}
				fwrite(d + from, 1, end - from, stdout);
			}
			free(d);
		}
		if (!pass) {
			if (height > 65535)
				return 1;
			head[sof] = height >> 8;
			head[sof + 1] = height;
			fwrite(head, 1, first, stdout);
			free(head);
		}
	}
	putchar(0xff);
	putchar(0xd9);
	if (fflush(stdout) || ferror(stdout))
		die("write");
	return 0;
}

/* ------------------------------------------------------------------ preview */


static volatile sig_atomic_t snap;	/* a photo is wanted */
static double snap_ms;			/* since when; set before snap */

static double now_ms(void);

static void on_snap(int sig)
{
	(void)sig;
	if (!snap)
		snap_ms = now_ms();
	snap = 1;
}

static void on_signal(int sig)
{
	if (sig == SIGUSR1 && stop)
		return;
	stop = sig == SIGUSR1 ? 2 : 1;
}

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/*
 * Write one NV12 frame as a P6 turned upright (-r, as the photos), scaled to fit into maxw x maxh, and rename it
 * over out so that a reader never sees a partial file.
 */
static int write_preview(const uint8_t *img, const char *out, unsigned int maxw,
			 unsigned int maxh)
{
	/* rotated, the frame is height wide and width tall */
	double sc = fmin((double)maxw / height, (double)maxh / width);
	unsigned int ow = height * sc, oh = width * sc, x, y;
	char tmp[4096];
	uint8_t *rgb;
	FILE *o;

	if (!ow || !oh || snprintf(tmp, sizeof(tmp), "%s.tmp", out) >= (int)sizeof(tmp))
		return -1;
	rgb = malloc((size_t)ow * oh * 3);
	o = fopen(tmp, "wb");
	if (!rgb || !o) {
		free(rgb);
		if (o)
			fclose(o);
		return -1;
	}
	/* the input's lines are the output's columns */
	for (x = 0; x < ow; x++) {
		unsigned int ry = x / sc, sy;
		const uint8_t *l, *l2 = NULL, *c;

		if (ry >= height)
			ry = height - 1;
		sy = turn == 270 ? ry : height - 1 - ry;
		if (width > BIG_WIDTH) {
			/* the mean of the block that shares a chroma sample: less noise */
			l = line_copy(0, img + (size_t)(sy & ~1u) * stride, 0, width);
			l2 = line_copy(1, img + (size_t)(sy | 1) * stride, 0, width);
		} else {
			l = line_copy(0, img + (size_t)sy * stride, 0, width);
		}
		c = line_copy(2, img + (size_t)stride * height + (size_t)(sy / 2) * stride, 0, width);
		for (y = 0; y < oh; y++) {
			unsigned int sx = y / sc, sc2;

			if (sx >= width)
				sx = width - 1;
			if (turn == 270)
				sx = width - 1 - sx;
			sc2 = sx & ~1u;
			yuv_rgb(l2 ? (l[sc2] + l[sc2 + 1] + l2[sc2] + l2[sc2 + 1] + 2) >> 2 : l[sx],
				c[sc2] - 128, c[sc2 + 1] - 128, rgb + ((size_t)y * ow + x) * 3);
		}
	}
	fprintf(o, "P6\n%u %u\n255\n", ow, oh);
	fwrite(rgb, 3, (size_t)ow * oh, o);
	free(rgb);
	if (fclose(o) != 0 || rename(tmp, out) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

/* One frame as a file of its own, complete when it appears */
static int write_snap(const uint8_t *img, const char *out)
{
	char tmp[4096];
	unsigned int lines = height * 3 / 2;
	FILE *o;
	int bad = 0;

	if (snprintf(tmp, sizeof(tmp), "%s.tmp", out) >= (int)sizeof(tmp))
		return -1;
	o = fopen(tmp, "wb");
	if (!o)
		return -1;
	if (stride == width)
		bad = fwrite(img, width, lines, o) != lines;
	else
		for (unsigned int y = 0; !bad && y < lines; y++)
			bad = fwrite(img + (size_t)y * stride, width, 1, o) != 1;
	if (fclose(o) != 0 || bad || rename(tmp, out) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------ continuous autofocus */

/*
 * The preview's autofocus, one frame at a time so that the preview stays live. Idle, it
 * watches the contrast and the brightness of the frames; when the scene has changed and
 * then holds still for a moment, it sweeps the lens like the one-shot autofocus (coarse
 * from infinity with an early stop, then fine around the best), on short frames.
 */
static struct {
	int on, phase;		/* phase 0 idle, 1 coarse, 2 fine, 3 settle */
	int pos, end, step, best, down, wait, focus, stable, changed;
	double bs, peak, luma, prev_e, t0;
	int g0;
} caf;

static void caf_move(int p)
{
	caf.pos = p;
	set_ctrl(lfd, V4L2_CID_FOCUS_ABSOLUTE, p);
	caf.wait = 2;		/* the frame being exposed and the one after see the move */
}

static void caf_start(double af_us)
{
	caf.t0 = exposure_us();
	caf.g0 = cur_gain;
	if (af_us > 0 && caf.t0 > af_us * 1.1)
		set_exposure(af_us, caf.g0 * caf.t0 / af_us + 0.5);
	caf.phase = 1;
	caf.bs = -1;
	caf.down = 0;
	caf.best = 0;
	caf.step = FOCUS_COARSE;
	caf.end = FOCUS_MAX;
	caf_move(0);
	if (verbose)
		fprintf(stderr, "  caf: sweep\n");
}

/* one frame; returns 1 while sweeping (the caller then leaves the exposure alone) */
static int caf_frame(const uint8_t *img, double af_us)
{
	double e;

	if (!caf.on)
		return 0;
	if (caf.wait > 0) {
		caf.wait--;
		return caf.phase != 0;
	}
	e = sharpness(img);
	if (caf.phase == 0) {
		/* changed: much less contrast, or another brightness, than when focused */
		if (caf.peak <= 0 || e < caf.peak * 0.6 || e > caf.peak * 1.8 ||
		    fabs(last_y - caf.luma) > caf.luma * 0.25 + 4)
			caf.changed = 1;
		/* still: the contrast holds within 15% for a few measurements */
		if (caf.prev_e > 0 && fabs(e - caf.prev_e) < caf.prev_e * 0.15)
			caf.stable++;
		else
			caf.stable = 0;
		caf.prev_e = e;
		caf.wait = 2;
		if (caf.changed && caf.stable >= 3)
			caf_start(af_us);
		return caf.phase != 0;
	}
	if (caf.phase == 3) {
		struct stats s;

		/*
		 * Back on the best position after the sweep: remember how it looks. Measured
		 * here, because a preview that starts focused has not run step_3a yet: with
		 * no brightness to compare, the next frames would look like another scene
		 * and start a sweep for nothing.
		 */
		get_stats(img, &s);
		last_y = s.y;
		caf.peak = e;
		caf.luma = last_y;
		caf.focus = caf.best;
		caf.phase = 0;
		caf.changed = 0;
		caf.stable = 0;
		caf.prev_e = e;
		if (verbose)
			fprintf(stderr, "  caf: focus %d\n", caf.focus);
		return 0;
	}
	if (e > caf.bs) {
		caf.bs = e;
		caf.best = caf.pos;
		caf.down = 0;
	} else if (caf.phase == 1 && e < caf.bs * 0.85 && ++caf.down >= FOCUS_DOWN) {
		caf.pos = caf.end;	/* past the peak */
	}
	if (caf.pos + caf.step <= caf.end) {
		caf_move(caf.pos + caf.step);
	} else if (caf.phase == 1) {
		int from = caf.best < FOCUS_COARSE ? 0 : caf.best - FOCUS_COARSE;

		caf.phase = 2;
		caf.step = FOCUS_FINE;
		caf.end = caf.best + FOCUS_COARSE > FOCUS_MAX ? FOCUS_MAX :
							 caf.best + FOCUS_COARSE;
		caf_move(from);
	} else {
		if (caf.t0 > 0)
			set_exposure(caf.t0, caf.g0);
		caf.phase = 3;
		caf_move(caf.best);
	}
	return 1;
}

/* --------------------------------------------------------------------- main */

int main(int argc, char **argv)
{
	int opt, noaf = 0, maxframes = 60, red, blue, focus = -1, done = 0, i;
	double target = 105, max_us = 400000, set_us = 0, ct = 0;
	const char *tuning = "/data/local/linux/usr/local/share/kyf31/pix-tuning.txt";
	const char *sensor = "ov8858", *lens = "bu64243";
	int black = -1;
	int set_gain = 128, max_set = 0, rotate = 0, nflag = 0;
	const char *preview = NULL, *snap_path = NULL;
	unsigned int strip = 0, strips = 1, nbuf;
	unsigned int pw = 240, ph = 427;
	double interval = 200, af_us = 33000;
	double init_us = 0;
	int init_gain = 0, init_red = 0, init_blue = 0, init_focus = -1;

	while ((opt = getopt(argc, argv, "Rr:c:nf:t:m:ve:g:T:S:L:B:p:s:i:I:a:k:jo:")) != -1) {
		switch (opt) {
		case 'c':
			if (argc - optind != 2)
				return 2;
			return convert(optarg, argv[optind], argv[optind + 1], rotate, strip, strips);
		case 'k':
			if (sscanf(optarg, "%u/%u", &strip, &strips) != 2 || !strips ||
			    strips > 64 || strip >= strips)
				return 2;
			break;
		case 'j': return optind < argc ? join(argc - optind, argv + optind) : 2;
		case 'o': snap_path = optarg; break;
		case 'R': rotate = 1; break;
		case 'r':
			turn = atoi(optarg);
			if (turn != 90 && turn != 270)
				return 2;
			break;
		case 'n': noaf = 1; nflag = 1; break;
		case 'f': maxframes = atoi(optarg); break;
		case 't': target = atof(optarg); break;
		case 'm': max_us = atof(optarg) * 1000; max_set = 1; break;
		case 'p': preview = optarg; noaf = 1; break;
		case 's':
			if (sscanf(optarg, "%ux%u", &pw, &ph) != 2 || !pw || !ph ||
			    pw > 4096 || ph > 4096)
				return 2;
			break;
		case 'i': interval = atof(optarg); break;
		case 'v': verbose = 1; break;
		case 'e': set_us = atof(optarg); break;
		case 'g': set_gain = atoi(optarg); break;
		case 'T': tuning = optarg; break;
		case 'S': sensor = optarg; break;
		case 'L': lens = optarg; break;
		case 'B': black = atoi(optarg); break;
		case 'I':
			/* start from a known state (the preview's): skip the convergence */
			if (sscanf(optarg, "%lf,%d,%d,%d,%d", &init_us, &init_gain, &init_red,
				   &init_blue, &init_focus) < 4 || init_us <= 0 || init_gain <= 0 ||
			    init_red <= 0 || init_blue <= 0)
				return 2;
			break;
		case 'a': af_us = atof(optarg) * 1000; break;
		default:
			fprintf(stderr, "usage: %s [-n] [-v] [-f frames] [-t target-luma] [-m max-exposure-ms]\n"
				"          [-I us,gain,red,blue] [-a af-exposure-ms]\n"
				"       %s [-R [-r 90|270] [-k strip/strips]] -c in.nv12 WxH out.ppm|-\n"
				"       %s -j strip.jpg...\n"
				"       %s -p out.ppm [-r 90|270] [-s WxH] [-i ms] [-t target] [-m max-exposure-ms]\n"
				"          [-o snap.nv12] (SIGUSR1: focus, then stop; SIGUSR2: snap)\n"
				"       (all but -c: [-S sensor] [-L lens] [-T tuning] [-B black])\n",
				argv[0], argv[0], argv[0], argv[0]);
			return 2;
		}
	}

	sfd = open_node("video4linux", "v4l-subdev", sensor);
	if (set_us > 0)
		noaf = 1;
	vfd = open_node("video4linux", "video", "msm_vfe0_video3");
	pfd = open_node("video4linux", "v4l-subdev", "msm_vfe0_pix");
	if (!noaf)
		lfd = open_node("video4linux", "v4l-subdev", lens);
	/* the preview focuses continuously when the lens is there (and -n is not given) */
	if (preview && !nflag) {
		lfd = open_node("video4linux", "v4l-subdev", lens);
		caf.on = lfd >= 0;
	}
	if (vfd < 0 || sfd < 0 || pfd < 0 || (!noaf && lfd < 0)) {
		fprintf(stderr, "camera nodes not found\n");
		return 1;
	}
	if (black >= 0)
		set_ctrl(pfd, V4L2_CID_BLACK_LEVEL, black);

	/* the sensor mode's line time, from its pixel rate and line length */
	{
		struct v4l2_subdev_format sf = { .which = V4L2_SUBDEV_FORMAT_ACTIVE, .pad = 0 };
		struct v4l2_ext_control xc = { .id = V4L2_CID_PIXEL_RATE };
		struct v4l2_ext_controls xcs = { .count = 1, .controls = &xc };
		int hblank = get_ctrl(sfd, V4L2_CID_HBLANK), d;

		if (xioctl(sfd, VIDIOC_SUBDEV_G_FMT, &sf) < 0)
			die("VIDIOC_SUBDEV_G_FMT");
		if (xioctl(sfd, VIDIOC_G_EXT_CTRLS, &xcs) < 0)
			die("PIXEL_RATE");
		width = sf.format.width;
		height = lines_active = sf.format.height;
		line_us = (width + hblank) * 1e6 / xc.value64;
		/*
		 * The frames are the pixel path's output, which keeps whole 16-pixel columns
		 * (1640 wide from the OV8856 makes 1632); the sensor's lines set the timing.
		 */
		sf.pad = 1;
		if (xioctl(pfd, VIDIOC_SUBDEV_G_FMT, &sf) == 0 && sf.format.width &&
		    sf.format.height) {
			width = sf.format.width;
			height = sf.format.height;
		}
		ctrl_range(sfd, V4L2_CID_VBLANK, &vblank_min, &vblank_max);
		ctrl_range(sfd, V4L2_CID_ANALOGUE_GAIN, &gain_min, &gain_max);
		ctrl_range(sfd, V4L2_CID_EXPOSURE, &d, &d);
		cur_exp = get_ctrl(sfd, V4L2_CID_EXPOSURE);
		cur_gain = get_ctrl(sfd, V4L2_CID_ANALOGUE_GAIN);
		cur_vblank = get_ctrl(sfd, V4L2_CID_VBLANK);
	}
	if (set_us > 0) {
		set_exposure(set_us, set_gain);
		printf("lines=%d vblank=%d gain=%d\n", cur_exp, cur_vblank, cur_gain);
		return 0;
	}

	if (init_us > 0) {
		set_ctrl(pfd, V4L2_CID_RED_BALANCE, init_red);
		set_ctrl(pfd, V4L2_CID_BLUE_BALANCE, init_blue);
	}
	red = get_ctrl(pfd, V4L2_CID_RED_BALANCE);
	blue = get_ctrl(pfd, V4L2_CID_BLUE_BALANCE);

	struct v4l2_format f = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE };

	f.fmt.pix_mp.width = width;
	f.fmt.pix_mp.height = height;
	f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
	f.fmt.pix_mp.num_planes = 1;
	if (width > MAX_WIDTH || (width | height) & 1) {
		fprintf(stderr, "%ux%u: unexpected size\n", width, height);
		return 1;
	}
	if (xioctl(vfd, VIDIOC_S_FMT, &f) < 0)
		die("VIDIOC_S_FMT");
	stride = f.fmt.pix_mp.plane_fmt[0].bytesperline;

	nbuf = width > BIG_WIDTH ? NBUF_BIG : NBUF;
	struct v4l2_requestbuffers rb = { .count = nbuf, .type = f.type,
					  .memory = V4L2_MEMORY_MMAP };

	if (xioctl(vfd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < nbuf || rb.count > NBUF)
		die("VIDIOC_REQBUFS");
	nbufs = rb.count;
	for (i = 0; i < nbufs; i++) {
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
		q(i);
	}

	int type = f.type;

	/* start from the given state, or from a sane exposure: 30 ms, 4x */
	if (init_us > 0)
		set_exposure(init_us, init_gain);
	else
		set_exposure(30000, 512);
	if (xioctl(vfd, VIDIOC_STREAMON, &type) < 0)
		die("VIDIOC_STREAMON");

	if (preview) {
		struct sigaction sa = { .sa_handler = on_signal };
		double last = 0, ccm_at = -1;
		int n = 0, swept = 0, ccm_gain = 0, have_tuning = !load_tuning(tuning) && nawb > 1;

		/* a preview must stay live: cap the exposure unless told otherwise */
		if (!max_set)
			max_us = 100000;
		damp = 0.5;
		if (have_tuning && init_us > 0) {
			ct = ccm_at = estimate_ct(red / 128.0, blue / 128.0);
			ccm_gain = cur_gain;
			set_ccm(ct, cur_gain, red);
		}
		/* a known focus (the last preview's): start there instead of sweeping */
		if (caf.on && init_focus >= 0 && init_focus <= FOCUS_MAX) {
			caf.best = init_focus;
			caf.phase = 3;
			caf_move(init_focus);
		}
		sigaction(SIGTERM, &sa, NULL);
		sigaction(SIGINT, &sa, NULL);
		sigaction(SIGHUP, &sa, NULL);
		sigaction(SIGUSR1, &sa, NULL);
		sa.sa_handler = on_snap;
		sigaction(SIGUSR2, &sa, NULL);
		signal(SIGPIPE, SIG_IGN);
		while (stop != 1) {
			if (stop == 2) {
				/* one sweep at most: a featureless scene has no peak */
				if (!caf.on || (caf.phase == 0 && (caf.peak > 0 || swept)))
					break;
				if (caf.phase == 0) {
					caf_start(af_us);
					swept = 1;
				}
			}
			i = dq();
			if (i < 0)
				break;
			/* a photo of the exposure that is set, before the next step changes it */
			if (snap && snap_path && caf.on && caf.phase == 0 && caf.peak <= 0 && !swept) {
				caf_start(af_us);
				swept = 1;
			} else if (snap && snap_path && caf.phase == 0) {
				double start = frame_ms - (lines_active * line_us + exposure_us()) / 1e3;

				if (start >= snap_ms) {
					int bad = write_snap(bufs[i].p, snap_path);

					fprintf(stderr, "snap%s: exposed from %.0f ms after the request for %.0f ms, read at %.0f, written at %.0f\n",
						bad ? " failed" : "", start - snap_ms, exposure_us() / 1e3,
						frame_ms - snap_ms, now_ms() - snap_ms);
					snap = 0;
				}
			}
			if (!caf_frame(bufs[i].p, af_us) && n % 3 == 2)
				step_3a(bufs[i].p, target, max_us, &red, &blue);
			/* a new matrix shifts every hue: change it only for a real change */
			if (have_tuning && n % 30 == 29) {
				ct = estimate_ct(red / 128.0, blue / 128.0);
				if (ccm_at < 0 || fabs(ct - ccm_at) > 300 ||
				    cur_gain > ccm_gain * 1.5 || cur_gain * 1.5 < ccm_gain) {
					set_ccm(ct, cur_gain, red);
					ccm_at = ct;
					ccm_gain = cur_gain;
				} else {
					ct = ccm_at;
				}
			}
			if (now_ms() - last >= interval) {
				last = now_ms();
				if (write_preview(bufs[i].p, preview, pw, ph) && verbose)
					fprintf(stderr, "cannot write %s\n", preview);
			}
			q(i);
			n++;
		}
		xioctl(vfd, VIDIOC_STREAMOFF, &type);
		/* stopped in a sweep: the exposure was lowered and the lens is anywhere */
		if (caf.phase != 0 && caf.t0 > 0)
			set_exposure(caf.t0, caf.g0);
		printf("exposure_us=%.0f gain=%d red=%d blue=%d focus=%d ct=%.0f\n",
		       exposure_us(), cur_gain, red, blue,
		       caf.on && caf.phase == 0 && caf.peak > 0 ? caf.focus : -1, ct);
		return 0;
	}

	if (init_us > 0)
		maxframes = 0;		/* already converged */
	int have_tuning = !load_tuning(tuning) && nawb > 1;

	if (have_tuning && nccm && init_us <= 0)
		clear_ccm(red);
	for (int n = 0; n < maxframes && done < 2; n += 3) {
		i = frame_after(2);
		done = step_3a(bufs[i].p, target, max_us, &red, &blue) ? done + 1 : 0;
		q(i);
	}

	if (have_tuning) {
		ct = estimate_ct(red / 128.0, blue / 128.0);
		set_ccm(ct, cur_gain, red);
		if (nccm)
			damp = 0;	/* from here on only the exposure settles */
	}

	if (!noaf) {
		/*
		 * Sweep on short frames: a long exposure makes every lens position cost
		 * three long frames. Same total exposure, more gain; only the contrast
		 * between positions matters here.
		 */
		double t0 = exposure_us();
		int g0 = cur_gain, fast = af_us > 0 && t0 > af_us * 1.1;

		if (fast) {
			set_exposure(af_us, g0 * t0 / af_us + 0.5);
			q(frame_after(2));
		}
		focus = focus_sweep(0, FOCUS_MAX, FOCUS_COARSE, 0, 1);
		focus = focus_sweep(focus < FOCUS_COARSE ? 0 : focus - FOCUS_COARSE,
				    focus + FOCUS_COARSE > FOCUS_MAX ? FOCUS_MAX :
								       focus + FOCUS_COARSE,
				    FOCUS_FINE, focus, 0);
		set_ctrl(lfd, V4L2_CID_FOCUS_ABSOLUTE, focus);
		if (fast)
			set_exposure(t0, g0);
		/* settle once more at the focused position (not needed from a known state) */
		for (int n = 0; init_us <= 0 && n < 4; n++) {
			i = frame_after(2);
			step_3a(bufs[i].p, target, max_us, &red, &blue);
			q(i);
		}
	}

	xioctl(vfd, VIDIOC_STREAMOFF, &type);
	printf("exposure_us=%.0f gain=%d red=%d blue=%d focus=%d ct=%.0f\n",
	       exposure_us(), cur_gain, red, blue, focus, ct);
	return 0;
}
