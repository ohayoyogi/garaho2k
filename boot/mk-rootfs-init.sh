#!/bin/bash
# SPDX-License-Identifier: MIT
# Build boot/rootfs-init/, the base tree that mk-initramfs.sh adds the init scripts to:
#   - static busybox from the pinned Debian package (boot/fetch-busybox.sh) and a symlink
#     for each of its applets
#   - the static device tools kyf31-pixcam, kyf31-sntp and kyf31-usbtelnet, built from boot/device-tools/
#   - kinj and kyf31-camera (shell scripts)
#   - the LD7032 sub-display module from the kernel build (the other modules and
#     usb_f_fs.ko are added by mk-initramfs.sh)
# Runs inside the Debian build chroot (mm_chroot.sh), like mk-boot.sh.
#   KBUILD=DIR  kernel build (O=) directory, default boot/build
set -eu
M=$(cd "$(dirname "$0")" && pwd)
. "$M/../versions.lock"
KB=${KBUILD:-$M/build}
RF=$M/rootfs-init
CC=${CROSS_COMPILE:-arm-linux-gnueabihf-}gcc
DEB=$M/dl/$BUSYBOX_DEB

[ -f "$DEB" ] || { echo "missing $DEB: run boot/fetch-busybox.sh on the host first" >&2; exit 1; }
echo "$BUSYBOX_DEB_SHA256  $DEB" | sha256sum -c --quiet -
[ -f "$KB/drivers/gpu/drm/tiny/ld7032.ko" ] || { echo "no ld7032.ko in $KB (KBUILD=)" >&2; exit 1; }

rm -rf "$RF"
mkdir -p "$RF"/{bin,config,dev,lib/modules,proc,sbin,sys,tmp}

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
dpkg-deb -x "$DEB" "$t"
install -m 755 "$t/bin/busybox" "$RF/bin/busybox"
# The applet list comes from the binary itself (armhf: binfmt or qemu-arm-static).
if ! applets=$("$RF/bin/busybox" --list 2>/dev/null); then
	applets=$(qemu-arm-static "$RF/bin/busybox" --list)
fi
for a in $applets; do
	[ "$a" = busybox ] || ln -s busybox "$RF/bin/$a"
done

"$CC" -O2 -Wall -static -o "$RF/bin/kyf31-pixcam" "$M/device-tools/kyf31-pixcam.c" -lm -pthread
"$CC" -O2 -Wall -static -o "$RF/bin/kyf31-sntp" "$M/device-tools/kyf31-sntp.c" 2>&1 |
	grep -vE 'getaddrinfo.*statically linked|in function .query.:' >&2 || true
[ -x "$RF/bin/kyf31-sntp" ]
"$CC" -O2 -Wall -static -o "$RF/bin/kyf31-usbtelnet" "$M/device-tools/kyf31-usbtelnet.c"

install -m 755 "$M/device-tools/kinj.sh" "$RF/bin/kinj"
install -m 755 "$M/kyf31-camera.sh" "$RF/bin/kyf31-camera"
install -m 644 "$KB/drivers/gpu/drm/tiny/ld7032.ko" "$RF/lib/modules/"

echo "rootfs-init: $(find "$RF" -type f | wc -l) files, $(find "$RF" -type l | wc -l) busybox links"
