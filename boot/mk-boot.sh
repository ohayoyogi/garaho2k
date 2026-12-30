#!/bin/bash
# SPDX-License-Identifier: MIT
# Package the mainline kernel for `fastboot boot` through lk2nd.
#   mk-boot.sh [kyf31|kyf39]       (default kyf31; out/boot-mainline[-kyf39].img)
# zImage with the phone's DTB appended, the bring-up initramfs, the stock load addresses.
# KYF31_EXTRA= goes in front of the command line, DTB= replaces the built DTB.
# Runs inside the Debian build chroot (mm_chroot.sh), which has mkbootimg.
set -eu
M=$(cd "$(dirname "$0")" && pwd)
DEV=${1:-kyf31}
case $DEV in
	kyf31) sfx= fb=lk2nd.pass-simplefb ;;
	kyf39) sfx=-kyf39 fb=kyf31.nocell ;;	# as in its /cache payload
	*) echo "unknown device $DEV" >&2; exit 2 ;;
esac
B=$M/build$sfx/arch/arm/boot
DTB=${DTB:-$B/dts/qcom/qcom-msm8909-kyocera-$DEV.dtb}
OUT=$M/out
mkdir -p "$OUT"

cat "$B/zImage" "$DTB" > "$OUT/zImage-dtb$sfx"

# lk2nd.pass-simplefb: lk2nd adds its framebuffer to the DT as a simple-framebuffer.
# clk/pd_ignore_unused keep the display that lk2nd hands over (simple-framebuffer) alive.
# lk2nd.pass-ramoops: lk2nd reserves a ramoops region, read back with `fastboot oem ramoops console`
# or from pstore after the next boot (not =zap, which clears it before every boot).
CMDLINE="${KYF31_EXTRA:-} console=tty0 $fb clk_ignore_unused pd_ignore_unused loglevel=7 ignore_loglevel lk2nd.pass-ramoops panic=5"

# The decompressed kernel runs from 0x80008000 to past 0x81100000, so neither the stock
# ramdisk (0x81000000) nor tags (0x80000100, where the DTB goes) addresses are safe: the
# DTB grows past 0x80008000 once lk2nd adds its nodes. Put both above the kernel.
mkbootimg --kernel "$OUT/zImage-dtb$sfx" --ramdisk "$M/initramfs-kyf31.cpio.gz" \
	--base 0x80000000 --pagesize 2048 --kernel_offset 0x00008000 \
	--ramdisk_offset 0x02000000 --tags_offset 0x01e00000 \
	--cmdline "$CMDLINE" -o "$OUT/boot-mainline$sfx.img"
ls -l "$OUT/boot-mainline$sfx.img"
