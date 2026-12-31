#!/bin/sh
# SPDX-License-Identifier: MIT
# Each model's camera settings, and the media pipeline and pixcam options built from them.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
top=$here/../..
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# The profiles as mk-initramfs.sh installs them
mkdir -p "$tmp/etc"
for d in "$top"/devices/kyocera-*/camera.conf; do
	m=${d%/camera.conf}
	cp "$d" "$tmp/etc/${m##*/kyocera-}.conf"
done
export KYF31_CAMERA_DIR="$tmp/etc"
# A video4linux class with the camera's nodes (names as the drivers give them). Its own
# name matches video[0-9]*, as /sys/class/video4linux does.
sys=$tmp/video4linux
node() { mkdir -p "$sys/$1"; echo "$2" > "$sys/$1/name"; }
node v4l-subdev0 msm_csiphy0
node v4l-subdev1 msm_csid0
node v4l-subdev12 "bu64243 0-000c"
node v4l-subdev13 "ov8856 0-0010"
node v4l-subdev2 "ov8856x 9-0010"
node video1 msm_vfe0_video0
node video4 msm_vfe0_video3
export CAM_SYSFS="$sys"
export CAM_MEDIA_CTL="echo media-ctl"

profile() {	# MODEL: source the profile for MODEL's DT
	printf 'kyocera,%s\0qcom,msm8909\0' "$1" > "$tmp/compatible"
	shift
	KYF31_DT_COMPATIBLE="$tmp/compatible" sh -c '. "$1"; shift; "$@"' sh \
		"$top/boot/initramfs/kyf31-camera-profile" "$@"
}

test "$(profile kyf31 eval 'echo "$CAM_SENSOR $CAM_FMT $CAM_PREVIEW $CAM_STILL $CAM_LENS"')" = \
	"ov8858 SBGGR10_1X10 3264x2448 3264x2448 bu64243"
test "$(profile kyf39 eval 'echo "$CAM_SENSOR $CAM_FMT $CAM_PREVIEW $CAM_STILL $CAM_LENS"')" = \
	"ov8856 SGRBG10_1X10 3280x2464 3280x2464 bu64243"
# The KYF31 keeps its tuning; the KYF39 has none (pixcam then reads nothing)
profile kyf31 cam_pixcam_opts | grep -qx -- '-S ov8858 -L bu64243 -T /data/local/linux/usr/local/share/kyf31/pix-tuning.txt -r 90'
profile kyf39 cam_pixcam_opts | grep -qx -- '-S ov8856 -L bu64243 -T /dev/null -B 64 -r 270'
echo "Camera profiles passed"

# Nodes by exact name (or name and bus address), without shell globs
test "$(profile kyf39 eval 'set -f; cam_node v4l-subdev "$CAM_LENS"')" = /dev/v4l-subdev12
test "$(profile kyf39 eval 'set -f; cam_node v4l-subdev "$CAM_SENSOR"')" = /dev/v4l-subdev13
test "$(profile kyf39 cam_node video msm_vfe0_video3 2> "$tmp/err")" = /dev/video4
test ! -s "$tmp/err"
test "$(profile kyf39 cam_entity)" = "ov8856 0-0010"
if profile kyf31 cam_entity >/dev/null; then exit 1; fi
echo "Camera nodes passed"

profile kyf39 cam_route 1640x1232 > "$tmp/route"
test "$(sed -n 1p "$tmp/route")" = "media-ctl -d /dev/media0 -r"
grep -qF '"ov8856 0-0010":0[fmt:SGRBG10_1X10/1640x1232],"msm_csiphy0":0[fmt:SGRBG10_1X10/1640x1232]' "$tmp/route"
grep -qF '"msm_vfe0_pix":0[fmt:SGRBG10_1X10/1640x1232]' "$tmp/route"
# No sensor of that name: no route
if profile kyf31 cam_route 1632x1224 >/dev/null; then exit 1; fi
# A model without a profile has no camera
test -z "$(profile kyf99 eval 'echo "$CAM_SENSOR"')"
if profile kyf99 cam_route 1632x1224 >/dev/null; then exit 1; fi
echo "Camera routes passed"
