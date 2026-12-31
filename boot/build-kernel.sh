#!/bin/bash
# SPDX-License-Identifier: MIT
# Fetch the pinned kernel (versions.lock) and build zImage, the DTBs and the modules with
# devices/msm8909/kernel.config, in the Debian build chroot. Also builds usb_f_fs.ko.
#   build-kernel.sh [kyf31|kyf39]      (default kyf31)
# Source: boot/linux (kyf39: boot/linux-kyf39), build: boot/build (kyf39: boot/build-kyf39).
# Override with KSRC= / KBUILD=.
set -eu
M=$(cd "$(dirname "$0")" && pwd)
G2K=$(cd "$M/.." && pwd)
DEV=${1:-kyf31}
case $DEV in
	kyf31) sfx= ;;
	kyf39) sfx=-kyf39 ;;
	*) echo "unknown device $DEV" >&2; exit 2 ;;
esac
KSRC=${KSRC:-$M/linux$sfx}
KBUILD=${KBUILD:-$M/build$sfx}
"$G2K/scripts/fetch-pinned.sh" "linux-$DEV" "$KSRC"
mkdir -p "$KBUILD"
cp "$G2K/devices/msm8909/kernel.config" "$KBUILD/.config"
# The kernel's version text names who built it and where: not this PC's name.
MK="make -C '$KSRC' O='$KBUILD' ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j$(nproc) \
	KBUILD_BUILD_USER=garaho2k KBUILD_BUILD_HOST=garaho2k"
"$G2K/tools/scripts/mm_chroot.sh" "set -e; $MK olddefconfig; $MK zImage dtbs modules; \
	KSRC='$KSRC' KBUILD='$KBUILD' '$M/mk-usb-f-fs.sh'"
ls -l "$KBUILD/arch/arm/boot/zImage" "$KBUILD/arch/arm/boot/dts/qcom/qcom-msm8909-kyocera-$DEV.dtb"
