#!/bin/sh
# SPDX-License-Identifier: MIT
# Make the /cache/extlinux payload that lk2nd boots from (install with
# boot/standalone/out/install-cache.sh): extlinux/{extlinux.conf,zImage-dtb,DEV.dtb,
# initramfs.cpio.gz} plus SHA256SUMS, as boot/out/extlinux-DEV.tar.gz.
#   mk-cache-payload.sh [kyf31|kyf39]   KBUILD= kernel build dir (default boot/build[-kyf39])
#   INITRAMFS= initramfs (default boot/initramfs-kyf31.cpio.gz; KYF39 boots the same one)
set -eu
M=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
DEV=${1:-kyf31}
case $DEV in
	# The command lines of the /cache payloads that run on the phones.
	kyf31) sfx=; append='console=tty0 pd_ignore_unused loglevel=7 ignore_loglevel lk2nd.pass-ramoops panic=5' ;;
	kyf39) sfx=-kyf39; append='console=tty0 clk_ignore_unused pd_ignore_unused loglevel=7 ignore_loglevel lk2nd.pass-ramoops panic=5 kyf31.nocell' ;;
	*) echo "unknown device $DEV" >&2; exit 2 ;;
esac
KB=${KBUILD:-$M/build$sfx}
B=$KB/arch/arm/boot
DTB=$B/dts/qcom/qcom-msm8909-kyocera-$DEV.dtb
IR=${INITRAMFS:-$M/initramfs-kyf31.cpio.gz}
for f in "$B/zImage" "$DTB" "$IR"; do [ -f "$f" ] || { echo "missing $f" >&2; exit 1; }; done
S=$M/out/extlinux-$DEV
rm -rf "$S"; mkdir -p "$S/extlinux"
cat "$B/zImage" "$DTB" > "$S/extlinux/zImage-dtb"
cp "$DTB" "$S/extlinux/$DEV.dtb"
cp "$IR" "$S/extlinux/initramfs.cpio.gz"
printf 'default mainline\nlabel mainline\n linux zImage-dtb\n initrd initramfs.cpio.gz\n fdt %s.dtb\n append %s\n' \
	"$DEV" "$append" > "$S/extlinux/extlinux.conf"
(cd "$S" && sha256sum extlinux/* > SHA256SUMS)
tar -C "$S" --owner=0 --group=0 -czf "$M/out/extlinux-$DEV.tar.gz" extlinux SHA256SUMS
cat "$S/SHA256SUMS"
ls -l "$M/out/extlinux-$DEV.tar.gz"
