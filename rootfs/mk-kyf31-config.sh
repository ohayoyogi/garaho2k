#!/bin/sh
# Build kyf31-config_VERSION_all.deb into OUT from rootfs/kyf31-config and the files that
# already live elsewhere in this repository (they are taken from there, not copied twice).
# Needs only dpkg-deb; runs on any host.
#
# Usage: [DEVICE=kyf39] mk-kyf31-config.sh [OUT]       (default: kyf31, rootfs/out)
# A file in devices/kyocera-DEVICE/config-pkg replaces the KYF31's file of the same path;
# the feedbackd theme is installed under the device's compatible.
set -eu
umask 022
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
M=$(dirname -- "$R")
OUT=${1:-$R/out}
VERSION=${VERSION:-1.0}
DEVICE=${DEVICE:-kyf31}
case $DEVICE in
	kyf31|kyf39) ;;
	*) echo "unknown device $DEVICE" >&2; exit 2 ;;
esac
C=$M/devices/kyocera-kyf31/config-pkg
D=$M/devices/kyocera-$DEVICE
# The device's own copy of a config-pkg file if it has one, else the KYF31's
cfg() {
	if [ -e "$D/config-pkg/$1" ]; then echo "$D/config-pkg/$1"; else echo "$C/$1"; fi
}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
P=$T/kyf31-config

put() { # MODE SOURCE DEST
	install -D -m "$1" "$2" "$P/$3"
}
put 644 "$(cfg etc/bananui/shell.ini)" etc/bananui/shell.ini
put 644 "$(cfg etc/bananui/input-method.ini)" etc/bananui/input-method.ini
put 644 "$(cfg etc/bananui/home.ini)" etc/bananui/home.ini
put 644 "$(cfg gai.conf)" etc/gai.conf.kyf31
put 644 "$(cfg 80-bananui-touchpad-off.rules)" etc/udev/rules.d/80-bananui-touchpad-off.rules
put 644 "$M/boot/initramfs/umtprd.conf" etc/umtprd/umtprd.conf.kyf31
put 644 "$M/boot/initramfs/local-overrides.quirks" etc/libinput/local-overrides.quirks
put 644 "$M/patches/feedbackd/sound/asound.conf" etc/asound.conf
put 644 "$M/devices/kyocera-kyf31/udev/90-feedbackd.rules" etc/udev/rules.d/90-feedbackd.rules
# feedbackd picks the theme by the DT compatible; the KYF39 has the same vibrator and LEDs.
theme=$D/feedbackd/kyocera,$DEVICE.json
[ -e "$theme" ] || theme=$M/devices/kyocera-kyf31/feedbackd/kyocera,kyf31.json
put 644 "$theme" "usr/share/feedbackd/themes/kyocera,$DEVICE.json"
put 644 "$M/patches/feedbackd/sound/org.sigxcpu.Feedback.service" \
	usr/local/share/dbus-1/services/org.sigxcpu.Feedback.service
# (The fontconfig links in /etc/fonts/conf.d come from fontconfig-config's debconf defaults.)

mkdir -p "$P/DEBIAN"
sed "s/@VERSION@/$VERSION/" "$C/DEBIAN/control.in" > "$P/DEBIAN/control"
install -m 755 "$C/DEBIAN/postinst" "$C/DEBIAN/prerm" "$P/DEBIAN/"
(cd "$P" && find etc -type f | sed 's|^|/|' | LC_ALL=C sort) > "$P/DEBIAN/conffiles"
mkdir -p "$OUT"
dpkg-deb --root-owner-group -Zxz --build "$P" "$OUT/kyf31-config_${VERSION}_all.deb"
