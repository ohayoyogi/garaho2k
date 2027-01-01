#!/bin/bash
# SPDX-License-Identifier: MIT
# Assemble initramfs-kyf31.cpio.gz from rootfs-init/ (busybox-static, modules, tools)
# with the scripts from initramfs/ and the micromidp launcher from tools/scripts.
# rootfs-init/ comes from mk-rootfs-init.sh.  KBUILD=DIR: kernel build dir (default build/).
set -eu
M=$(cd "$(dirname "$0")" && pwd)
RF=$M/rootfs-init
KB=${KBUILD:-$M/build}
[ -x "$RF/bin/busybox" ] || { echo "no $RF: run boot/mk-rootfs-init.sh first" >&2; exit 1; }
[ -x "$RF/bin/kyf31-usbtelnet" ] || { echo "$RF is older than kyf31-usbtelnet: run boot/mk-rootfs-init.sh again" >&2; exit 1; }
# The camera scripts need this kyf31-pixcam: -S names the sensor, and SIGUSR1 focuses before
# a shot; -r says which way the sensor is mounted. An older build refuses the options and ends
# at the signal; look in its usage text.
for u in '[-S sensor]' 'SIGUSR1: focus' '[-r 90|270]'; do
	grep -aqF -e "$u" "$RF/bin/kyf31-pixcam" || { echo "$RF has a kyf31-pixcam without $u: run boot/mk-rootfs-init.sh again" >&2; exit 1; }
done
install -m 755 "$M/initramfs/init" "$RF/init"
for f in kyf31-net kyf31-udhcpc kyf31-services kyf31-ui kyf31-bananui kyf31-session kyf31-uins kyf31-status kyf31-appbridge kyf31-camera-profile kyf31-sysroot kyf31-wwan kyf31-mtp kyf31-hangwatch kyf31-kmsglog kyf31-logs kyf31-data-users; do
	install -m 755 "$M/initramfs/$f" "$RF/bin/$f"
done
# Audio routing/volume and the camera tools the app bridge calls
install -m 755 "$M/kyf31-audio.sh" "$RF/bin/kyf31-audio"
install -m 755 "$M/kyf31-modem.sh" "$RF/bin/kyf31-modem"
# Cellular: the modem's QMI/data ports (modules) and the data-call holder kyf31-wwan runs
install -m 644 "$KB/drivers/net/wwan/qcom_bam_dmux.ko" "$KB/drivers/net/wwan/rpmsg_wwan_ctrl.ko" "$RF/lib/modules/"
# Venus video decoding (kyf31-modem loads them once the firmware is in place)
install -m 644 "$KB/drivers/media/v4l2-core/v4l2-mem2mem.ko" \
	"$KB/drivers/media/platform/qcom/venus/venus-core.ko" \
	"$KB/drivers/media/platform/qcom/venus/venus-dec.ko" "$RF/lib/modules/"
# MTP: FunctionFS as a module while the kernel lacks CONFIG_USB_CONFIGFS_F_FS (mk-usb-f-fs.sh)
if [ -f "$KB/usb_f_fs/usb_f_fs.ko" ]; then
	install -m 644 "$KB/usb_f_fs/usb_f_fs.ko" "$RF/lib/modules/"
fi
install -m 644 "$M/device-tools/kyf31-mm-start" "$RF/bin/kyf31-mm-start"
rm -f "$RF/bin/kyf31-wms-routes" # from a build of 0.1.1 or earlier
install -m 644 "$M/device-tools/kyf31-wds.py" "$RF/bin/kyf31-wds.py"
install -m 755 "$M/kyf31-pixshot.sh" "$RF/bin/kyf31-pixshot"
# Each model's camera (kyf31-camera-profile picks one by the DT's compatible)
install -d "$RF/etc/kyf31-camera"
for d in "$M"/../devices/kyocera-*/camera.conf; do
	m=${d%/camera.conf}
	install -m 644 "$d" "$RF/etc/kyf31-camera/${m##*/kyocera-}.conf"
done
# Which release this is, for the kernel log and "cat /etc/garaho2k-version"
mkdir -p "$RF/etc"
cp "$M/../VERSION" "$RF/etc/garaho2k-version"
# The micromidp launcher from tools/scripts; without it, keep the one already staged.
if [ -f "$M/../tools/scripts/kyf31_ml_launcher.sh" ]; then
	install -m 755 "$M/../tools/scripts/kyf31_ml_launcher.sh" "$RF/bin/kyf31-launcher"
else
	[ -x "$RF/bin/kyf31-launcher" ] || { echo "Stage kyf31-launcher first" >&2; exit 1; }
fi
(cd "$RF" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) | gzip -9 > "$M/initramfs-kyf31.cpio.gz"
ls -l "$M/initramfs-kyf31.cpio.gz"
