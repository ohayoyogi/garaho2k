#!/bin/bash
# Package the mainline kernel for `fastboot boot` through lk2nd on the KYF31.
# zImage with the KYF31 DTB appended, the bring-up initramfs, the stock load addresses.
# Runs inside the Debian build chroot (mm_chroot.sh), which has mkbootimg.
set -eu
M=$(cd "$(dirname "$0")" && pwd)
B=$M/build/arch/arm/boot
OUT=$M/out
mkdir -p "$OUT"

cat "$B/zImage" "$B/dts/qcom/qcom-msm8909-kyocera-kyf31.dtb" > "$OUT/zImage-dtb"

# lk2nd.pass-simplefb: lk2nd adds its framebuffer to the DT as a simple-framebuffer.
# clk/pd_ignore_unused keep the display that lk2nd hands over (simple-framebuffer) alive.
# lk2nd.pass-ramoops: lk2nd reserves a ramoops region, read back with `fastboot oem ramoops console`
# or from pstore after the next boot (not =zap, which clears it before every boot).
CMDLINE="${KYF31_EXTRA:-} console=tty0 lk2nd.pass-simplefb clk_ignore_unused pd_ignore_unused loglevel=7 ignore_loglevel lk2nd.pass-ramoops panic=5"

# The decompressed kernel runs from 0x80008000 to past 0x81100000, so neither the stock
# ramdisk (0x81000000) nor tags (0x80000100, where the DTB goes) addresses are safe: the
# DTB grows past 0x80008000 once lk2nd adds its nodes. Put both above the kernel.
mkbootimg --kernel "$OUT/zImage-dtb" --ramdisk "$M/initramfs-kyf31.cpio.gz" \
	--base 0x80000000 --pagesize 2048 --kernel_offset 0x00008000 \
	--ramdisk_offset 0x02000000 --tags_offset 0x01e00000 \
	--cmdline "$CMDLINE" -o "$OUT/boot-mainline.img"
ls -l "$OUT/boot-mainline.img"
