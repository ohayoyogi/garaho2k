#!/bin/sh
# SPDX-License-Identifier: MIT
# Take a photo with the main camera through the VFE32 pixel path (hardware ISP):
# kyf31-pixcam converges exposure, white balance and focus on the NV12 preview in the
# preview's mode (CAM_PREVIEW), then one frame is taken in the photos' mode (CAM_STILL) with
# the same exposure, converted and turned upright. The modes and the sensor come from
# kyf31-camera-profile. Prints the 3A line, then "captured" once the sensor is
# done, then the JPEG's ls -l line.
#   kyf31-pixshot [out.jpg [WxH]]     (default /tmp/pixshot.jpg in the chroot, full size)
# NOAF=1 skips the focus sweep; PIXCAM="-t 110 -m 300" passes options to kyf31-pixcam.
# PIXINIT=us,gain,red,blue starts from a converged state (a running preview's) and only
# focuses, which takes a few seconds instead of up to a minute in a dark room.
# PIXINIT=us,gain,red,blue,focus (a focus >= 0 from the preview's continuous autofocus)
# skips that too and shoots at once; the lens must have been held open since.
. /bin/kyf31-camera-profile
[ -n "$CAM_SENSOR" ] || { echo "no camera on this model" >&2; exit 1; }
out=${1:-/tmp/pixshot.jpg}
size=${2:-$CAM_STILL}
R=$(kyf31-sysroot)
L=$R
C="chroot $R"
for d in proc sys dev; do grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d; done
video=$(cam_node video msm_vfe0_video3) || exit 1
lens=$(cam_node v4l-subdev "$CAM_LENS") || exit 1
pixcam="kyf31-pixcam $(cam_pixcam_opts)"
# The lens parks when its subdev is closed: hold it open until the shot is taken
exec 3<>$lens
case $PIXINIT in
*,*,*,*,[0-9]*)
	set -- $(echo "$PIXINIT" | tr , ' ')
	a="exposure_us=$1 gain=$2 red=$3 blue=$4 focus=$5" ;;
*)
	cam_route "$CAM_PREVIEW" || exit 1
	a=$($pixcam ${NOAF:+-n} ${PIXINIT:+-I $PIXINIT} $PIXCAM) || exit 1 ;;
esac
echo "$a"
eval "$a"
cam_route $size || exit 1
# the frame as the pixel path writes it (whole 16-pixel columns)
size=$(cam_output_size) || exit 1
$pixcam -e $exposure_us -g $gain >/dev/null
[ "$focus" -ge 0 ] 2>/dev/null && $C /usr/bin/v4l2-ctl -d $lens --set-ctrl=focus_absolute=$focus
# The exposure and the white balance are set before the stream starts, so its first frame has
# them already; one is dropped for the lens to settle.
# The frame and the conversion stay in the initramfs's tmpfs (the chroot's /tmp is on eMMC)
# A suspend in here stops the frames for good: give up then, and the camera is free again
t=$(mktemp -d)
$C /usr/bin/timeout 10 /usr/bin/v4l2-ctl -d $video --set-fmt-video=width=${size%x*},height=${size#*x},pixelformat=NV12 \
	--stream-mmap=3 --stream-skip=${SKIP:-1} --stream-count=1 --stream-to=- > $t/f.nv12 2>/dev/null
exec 3>&-
# the sensor is free again from here: a caller may restart its preview
echo captured
cam_jpeg $t/f.nv12 $size "$R$out.part" &&
	[ -s "$R$out.part" ] && mv "$R$out.part" "$R$out"
rm -rf $t "$R$out.part"
[ -s "$R$out" ] || exit 1
ls -l "$R$out"
