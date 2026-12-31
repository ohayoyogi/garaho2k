#!/bin/sh
# SPDX-License-Identifier: MIT
# Take a photo with the KYF31's main camera under mainline Linux: libcamera (software ISP)
# in the Debian chroot debayers, cjpeg encodes, jpegtran turns it upright.
#   kyf31-shot [out.jpg [WxH]]     (default /tmp/shot.jpg in the chroot, 3264x2448)
# The first frames are thrown away while the exposure and white balance settle.
# Dim scenes get long frames from libcamera itself (our soft ISP patch lets the AGC
# lengthen VBLANK, up to ~440 ms exposures).
out=${1:-/tmp/shot.jpg}
size=${2:-3264x2448}
R=/data/local/linux
for d in proc sys dev; do grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d; done
sensor=$(grep -l ov8858 /sys/class/video4linux/v4l-subdev*/name | head -1)
sensor=/dev/$(basename $(dirname $sensor))
# Focus first (kyf31-af, contrast sweep on the raw path; NOAF=1 skips it). The lens keeps
# the position for libcamera, which opens it again.
if [ -z "$NOAF" ]; then
	kyf31-camera 1 /dev/null >/dev/null 2>&1
	chroot $R /usr/bin/v4l2-ctl -d $sensor \
		--set-ctrl=vertical_blanking=24,exposure=1200,analogue_gain=1024,digital_gain=512
	echo "focus: $(chroot $R /usr/local/bin/kyf31-af 2>/dev/null)"
fi
chroot $R /usr/bin/env -i PATH=/usr/local/bin:/usr/bin:/bin LIBCAMERA_LOG_LEVELS=*:ERROR sh -c "
set -e
d=\$(mktemp -d)
cd \$d
cam -c1 --capture=${FRAMES:-20} -s width=${size%x*},height=${size#*x},pixelformat=BGR888 --file=f-#.ppm >/dev/null
f=\$(ls f-*.ppm | tail -1)
cjpeg -quality 92 \$f > raw.jpg
# The sensor is mounted at 90 degrees (Android's qcom,mount-angle)
jpegtran -rotate 90 -trim -copy none -outfile '$out' raw.jpg
cd /; rm -rf \$d
ls -l '$out'
"
