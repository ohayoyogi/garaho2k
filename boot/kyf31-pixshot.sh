#!/bin/sh
# SPDX-License-Identifier: MIT
# Take a photo with the KYF31's main camera through the VFE32 pixel path (hardware ISP):
# kyf31-pixcam converges exposure, white balance and focus on the 1632x1224 NV12 preview,
# then one frame is taken in the 3264x2448 mode with the same exposure, converted and
# turned upright. Prints the 3A line, then "captured" once the sensor is done, then the
# JPEG's ls -l line.
#   kyf31-pixshot [out.jpg [WxH]]     (default /tmp/pixshot.jpg in the chroot, 3264x2448)
# NOAF=1 skips the focus sweep; PIXCAM="-t 110 -m 300" passes options to kyf31-pixcam.
# PIXINIT=us,gain,red,blue starts from a converged state (a running preview's) and only
# focuses, which takes a few seconds instead of up to a minute in a dark room.
# PIXINIT=us,gain,red,blue,focus (a focus >= 0 from the preview's continuous autofocus)
# skips that too and shoots at once; the lens must have been held open since.
out=${1:-/tmp/pixshot.jpg}
size=${2:-3264x2448}
R=$(kyf31-sysroot)
C="chroot $R"
for d in proc sys dev; do grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d; done
node() { echo /dev/$(basename $(dirname $(grep -l "$1" /sys/class/video4linux/$2*/name | head -1))); }
video=$(node msm_vfe0_video3 video)
lens=$(node bu64243 v4l-subdev)
MC="$C /usr/bin/media-ctl -d /dev/media0"
route() {
	F=SBGGR10_1X10/$1
	$MC -r
	$MC -l '"msm_csiphy0":1->"msm_csid0":0[1],"msm_csid0":1->"msm_ispif0":0[1],"msm_ispif0":1->"msm_vfe0_pix":0[1]'
	$MC -V "\"ov8858 1-0010\":0[fmt:$F],\"msm_csiphy0\":0[fmt:$F],\"msm_csid0\":0[fmt:$F],\"msm_ispif0\":0[fmt:$F],\"msm_vfe0_pix\":0[fmt:$F]"
}
# The lens parks when its subdev is closed: hold it open until the shot is taken
exec 3<>$lens
route 1632x1224
case $PIXINIT in
*,*,*,*,[0-9]*)
	set -- $(echo "$PIXINIT" | tr , ' ')
	a="exposure_us=$1 gain=$2 red=$3 blue=$4 focus=$5" ;;
*)
	a=$(kyf31-pixcam ${NOAF:+-n} ${PIXINIT:+-I $PIXINIT} $PIXCAM) || exit 1 ;;
esac
echo "$a"
eval "$a"
route $size
kyf31-pixcam -e $exposure_us -g $gain >/dev/null
[ "$focus" -ge 0 ] 2>/dev/null && $C /usr/bin/v4l2-ctl -d $lens --set-ctrl=focus_absolute=$focus
# The frame and the conversion stay in the initramfs's tmpfs (the chroot's /tmp is on eMMC)
t=$(mktemp -d)
$C /usr/bin/v4l2-ctl -d $video --set-fmt-video=width=${size%x*},height=${size#*x},pixelformat=NV12 \
	--stream-mmap=3 --stream-skip=${SKIP:-3} --stream-count=1 --stream-to=- > $t/f.nv12 2>/dev/null
exec 3>&-
# the sensor is free again from here: a caller may restart its preview
echo captured
kyf31-pixcam -R -c $t/f.nv12 $size - | $C cjpeg -quality 92 > "$R$out.part" &&
	[ -s "$R$out.part" ] && mv "$R$out.part" "$R$out"
rm -rf $t "$R$out.part"
[ -s "$R$out" ] || exit 1
ls -l "$R$out"
