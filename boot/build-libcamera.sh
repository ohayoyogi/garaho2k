#!/bin/bash
# SPDX-License-Identifier: MIT
# Cross-build libcamera (simple pipeline + software ISP, for qcom-camss) for the device's
# Debian 12 armhf chroot. Runs inside the build chroot (tools/scripts/mm_chroot.sh); needs
# meson, ninja-build, python3-{yaml,ply,jinja2}, pkg-config and the armhf -dev packages of
# libyaml, libevent, libjpeg, libdw and libssl (install with mm_chroot.sh --root).
# Output: src/libcamera-armhf.tgz, unpacked into /usr/local of the device chroot.
# udev is off: nothing runs udevd in the chroot, and libcamera then finds no camera.
set -eu
M=$(cd "$(dirname "$0")" && pwd)
S=$M/src
mkdir -p "$S"
[ -d "$S/libcamera" ] || sh "$M/../patches/libcamera/apply.sh" "$S/libcamera"
[ -d "$S/lc-build" ] || meson setup "$S/lc-build" "$S/libcamera" --cross-file "$M/device-tools/armhf-cross.txt" \
	--prefix=/usr/local --buildtype=release -Dpipelines=simple -Dipas=softisp \
	-Dcam=enabled -Dgstreamer=disabled -Dqcam=disabled -Dv4l2=enabled -Dtest=false \
	-Ddocumentation=disabled -Dlc-compliance=disabled -Dpycamera=disabled \
	-Dtracing=disabled -Dsoftisp-gpu=disabled -Dudev=disabled
ninja -C $S/lc-build
rm -rf $S/lc-install
DESTDIR=$S/lc-install ninja -C $S/lc-build install >/dev/null
tar -C $S/lc-install/usr/local --exclude=include -czf $S/libcamera-armhf.tgz .
ls -l $S/libcamera-armhf.tgz
