#!/bin/bash
# SPDX-License-Identifier: MIT
# Build FunctionFS (usb_f_fs.ko) as an out-of-tree module against build/, for kernels
# configured without CONFIG_USB_CONFIGFS_F_FS. MTP (umtprd, kyf31-mtp) needs it; init
# loads it from /lib/modules only when the kernel has no functionfs built in.
# Runs inside the Debian build chroot (mm_chroot.sh), like mk-boot.sh.
#   KSRC=DIR kernel source (default boot/linux), KBUILD=DIR kernel build (default boot/build)
set -eu
M=$(cd "$(dirname "$0")" && pwd)
KB=${KBUILD:-$M/build}
SRC=${KSRC:-$M/linux}
S=$SRC/drivers/usb/gadget
D=$KB/usb_f_fs
mkdir -p "$D"
cp "$S/function/f_fs.c" "$S/function/u_fs.h" "$S/u_os_desc.h" "$S/configfs.h" "$D/"
printf 'obj-m := usb_f_fs.o\nusb_f_fs-y := f_fs.o\n' > "$D/Kbuild"
# File names in the module are relative to the kernel source, as in the kernel's own modules
make -C "$KB" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- M="$D" \
	KCFLAGS="-fmacro-prefix-map=$SRC/= -fmacro-prefix-map=$D/=usb_f_fs/" modules
ls -l "$D/usb_f_fs.ko"
