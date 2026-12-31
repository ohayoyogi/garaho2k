#!/bin/sh
# SPDX-License-Identifier: MIT
# Build kyf31-config_VERSION_all.deb into OUT from devices/ and the files that
# already live elsewhere in this repository (they are taken from there, not copied twice).
# Needs only dpkg-deb; runs on any host.
#
# Usage: [DEVICE=kyf39] mk-kyf31-config.sh [OUT]       (default: kyf31, rootfs/out)
# The common files are in devices/common. A file of the same path in
# devices/kyocera-DEVICE replaces the common one; shell.ini exists only per device, and
# the touch sensor's udev rule only for a phone that has one.
# The feedbackd theme is installed under the device's compatible.
set -eu
umask 022
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
M=$(dirname -- "$R")
OUT=${1:-$R/out}
VERSION=${VERSION:-$(cat "$M/VERSION")}
DEVICE=${DEVICE:-kyf31}
case $DEVICE in
	kyf31|kyf39) ;;
	*) echo "unknown device $DEVICE" >&2; exit 2 ;;
esac
C=$M/devices/common
D=$M/devices/kyocera-$DEVICE
# The device's own copy of a file if it has one, else the common one
cfg() {
	if [ -e "$D/$1" ]; then echo "$D/$1"; else echo "$C/$1"; fi
}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
P=$T/kyf31-config

put() { # MODE SOURCE DEST
	install -D -m "$1" "$2" "$P/$3"
}
put 644 "$(cfg config-pkg/etc/bananui/shell.ini)" etc/bananui/shell.ini
put 644 "$(cfg config-pkg/etc/bananui/input-method.ini)" etc/bananui/input-method.ini
put 644 "$(cfg config-pkg/etc/bananui/home.ini)" etc/bananui/home.ini
put 644 "$(cfg config-pkg/gai.conf)" etc/gai.conf.kyf31
# Only for a phone with a touch sensor under the keypad
f=config-pkg/80-bananui-touchpad-off.rules
[ ! -e "$D/$f" ] || put 644 "$D/$f" etc/udev/rules.d/80-bananui-touchpad-off.rules
put 644 "$M/boot/initramfs/umtprd.conf" etc/umtprd/umtprd.conf.kyf31
put 644 "$M/boot/initramfs/local-overrides.quirks" etc/libinput/local-overrides.quirks
put 644 "$M/patches/feedbackd/sound/asound.conf" etc/asound.conf
put 644 "$(cfg udev/90-feedbackd.rules)" etc/udev/rules.d/90-feedbackd.rules
# feedbackd picks the theme by the DT compatible; both phones have the same vibrator and LEDs.
put 644 "$(cfg feedbackd/theme.json)" "usr/share/feedbackd/themes/kyocera,$DEVICE.json"
put 644 "$M/patches/feedbackd/sound/org.sigxcpu.Feedback.service" \
	usr/local/share/dbus-1/services/org.sigxcpu.Feedback.service
# Programs from Debian that stay out of the app menu
for f in "$C"/applications/*.desktop; do
	put 644 "$f" "usr/local/share/applications/${f##*/}"
done
# Which release the phone's system is
mkdir -p "$P/usr/share/garaho2k"
echo "$VERSION" > "$P/usr/share/garaho2k/version"
# (The fontconfig links in /etc/fonts/conf.d come from fontconfig-config's debconf defaults.)

mkdir -p "$P/DEBIAN"
sed "s/@VERSION@/$VERSION/" "$C/config-pkg/DEBIAN/control.in" > "$P/DEBIAN/control"
install -m 755 "$C/config-pkg/DEBIAN/postinst" "$C/config-pkg/DEBIAN/prerm" "$P/DEBIAN/"
(cd "$P" && find etc -type f | sed 's|^|/|' | LC_ALL=C sort) > "$P/DEBIAN/conffiles"
mkdir -p "$OUT"
dpkg-deb --root-owner-group -Zxz --build "$P" "$OUT/kyf31-config_${VERSION}_all.deb"
