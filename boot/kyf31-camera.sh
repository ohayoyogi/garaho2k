#!/bin/sh
# SPDX-License-Identifier: MIT
# Capture raw frames from the KYF31's OV8858 under mainline Linux (CAMSS, RDI0 path).
#   kyf31-camera [frames [out.raw]]     (default 3 frames, /tmp/frame.raw in the chroot)
# Sensor 1632x1224 SBGGR10 -> CSIPHY0 -> CSID0 -> ISPIF0 -> VFE0 RDI0 -> /dev/video0, written
# as packed 10-bit Bayer (pBAA).
n=${1:-3}
out=${2:-/tmp/frame.raw}
R=/data/local/linux
C="chroot $R"
for d in proc sys dev; do grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d; done
MC="$C /usr/bin/media-ctl -d /dev/media0"
F=SBGGR10_1X10/1632x1224
$MC -r
$MC -l '"msm_csiphy0":1->"msm_csid0":0[1],"msm_csid0":1->"msm_ispif0":0[1],"msm_ispif0":1->"msm_vfe0_rdi0":0[1]'
$MC -V "\"ov8858 1-0010\":0[fmt:$F],\"msm_csiphy0\":0[fmt:$F],\"msm_csid0\":0[fmt:$F],\"msm_ispif0\":0[fmt:$F],\"msm_vfe0_rdi0\":0[fmt:$F]"
$C /usr/bin/v4l2-ctl -d /dev/video0 --set-fmt-video=width=1632,height=1224,pixelformat=pBAA \
	--stream-mmap --stream-count=$n --stream-to=$out --verbose
