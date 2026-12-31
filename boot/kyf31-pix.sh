#!/bin/sh
# SPDX-License-Identifier: MIT
# Capture processed NV12 frames from the KYF31's OV8858 through the VFE32 pixel path
# (hardware demosaic, colour conversion), with fixed exposure and gain (no 3A there yet).
#   kyf31-pix [frames [out.nv12 [exposure [again]]]]   (default 8 frames, /tmp/pix.nv12)
# Sensor 1632x1224 (or $SIZE, e.g. 3264x2448) SBGGR10 -> CSIPHY0 -> CSID0 -> ISPIF0 -> VFE0 PIX -> /dev/video3 (NV12).
# Rendering knobs: /sys/module/qcom_camss/parameters/pix_* (black, wb_r, wb_b, gamma).
n=${1:-8}
out=${2:-/tmp/pix.nv12}
exp=${3:-1200}
gain=${4:-1024}
R=/data/local/linux
C="chroot $R"
for d in proc sys dev; do grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d; done
MC="$C /usr/bin/media-ctl -d /dev/media0"
S=${SIZE:-1632x1224}
F=SBGGR10_1X10/$S
video=/dev/$(basename $(dirname $(grep -l msm_vfe0_video3 /sys/class/video4linux/video*/name)))
sensor=/dev/$(basename $(dirname $(grep -l ov8858 /sys/class/video4linux/v4l-subdev*/name)))
$MC -r
$MC -l '"msm_csiphy0":1->"msm_csid0":0[1],"msm_csid0":1->"msm_ispif0":0[1],"msm_ispif0":1->"msm_vfe0_pix":0[1]'
$MC -V "\"ov8858 1-0010\":0[fmt:$F],\"msm_csiphy0\":0[fmt:$F],\"msm_csid0\":0[fmt:$F],\"msm_ispif0\":0[fmt:$F],\"msm_vfe0_pix\":0[fmt:$F]"
$C /usr/bin/v4l2-ctl -d $sensor --set-ctrl=vertical_blanking=${VBLANK:-32}
$C /usr/bin/v4l2-ctl -d $sensor --set-ctrl=exposure=$exp,analogue_gain=$gain
$C /usr/bin/v4l2-ctl -d $video --set-fmt-video=width=${S%x*},height=${S#*x},pixelformat=NV12 \
	--stream-mmap=4 --stream-count=$n --stream-to=$out --verbose
