#!/bin/sh
# SPDX-License-Identifier: MIT
# Install the parts that scripts/build-ui.sh does not install into the trixie rootfs
# ($G2K_WORKSPACE/rootfs-trixie-armhf), after they have been built:
#   ui/flashlite (make flashlite), system/wroomd (make wroomd) and its configuration,
#   boot/device-tools/kyf31-isdbt (built here, in the rootfs), kyf31-sleep-cycle,
#   kyf31-touchwd, the browser launcher and config (devices/common/browser), libcamera
#   (make libcamera), the Java shortcut's launcher, and from the kernel build
#   (KBUILD=DIR, default boot/build) snd-aloop with its ALSA config (sound in screen recordings) and spidev (the KYF31's 1seg).
# micromidp installs itself (scripts/build-micromidp.sh), as does the optional Mesa for the GPU
# (patches/mesa/build.sh).
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
R=$K/rootfs-trixie-armhf
[ -d "$R/usr/local" ] || { echo "no rootfs at $R" >&2; exit 1; }
I="sudo install -D"
# DEVICE=kyf39 leaves out what only the KYF31 has: the 1seg tuner and the keypad touch sensor
DEVICE=${DEVICE:-kyf31}
case $DEVICE in kyf31|kyf39) ;; *) echo "unknown device $DEVICE" >&2; exit 2 ;; esac

FL=$G2K/ui/flashlite
$I -m 755 "$FL/target/armv7-unknown-linux-gnueabihf/release/flashlite-player" "$R/usr/local/bin/flashlite-player"
$I -m 644 "$FL/data/settings.d/flash.ini" "$R/usr/local/share/bananui/settings.d/flash.ini"
$I -m 755 "$FL/flashlite-run" "$R/usr/local/bin/flashlite-run"
$I -m 644 "$FL/org.bananui.FlashLitePlayer.desktop" "$R/usr/local/share/applications/org.bananui.FlashLitePlayer.desktop"
$I -m 755 "$FL/mimeinfo-cache" "$R/usr/local/bin/mimeinfo-cache"

W=$G2K/system/wroomd
$I -m 755 "$W/target/release/wroomd" "$R/usr/local/bin/wroomd"
$I -m 644 "$W/dbus/de.abscue.obp.Wroomd.conf" "$R/etc/dbus-1/system.d/de.abscue.obp.Wroomd.conf"
$I -m 644 "$W/udev/77-wroomd-net-qcom.rules" "$R/etc/udev/rules.d/77-wroomd-net-qcom.rules"
$I -m 644 "$G2K/boot/device-tools/wroomd.default" "$R/etc/default/wroomd"
$I -m 755 "$G2K/boot/device-tools/kyf31-wroomd-net" "$R/usr/local/libexec/kyf31-wroomd-net"
MM=$G2K/system/login1-shim
if [ -x "$MM/_build-armhf/bananui-login1-shim" ] &&
   [ -x "$MM/_build-armhf/bananui-mm-net" ] &&
   [ -f "$MM/org.freedesktop.ModemManager1.service" ]; then
	$I -m 755 "$MM/_build-armhf/bananui-login1-shim" "$R/usr/local/sbin/bananui-login1-shim"
	$I -m 755 "$MM/_build-armhf/bananui-mm-net" "$R/usr/local/sbin/bananui-mm-net"
	$I -m 644 "$MM/org.freedesktop.ModemManager1.service" "$R/usr/local/share/dbus-1/system-services/org.freedesktop.ModemManager1.service"
else
	echo "Skipping ModemManager helpers and activation file: incomplete shim build" >&2
fi

$I -m 755 "$G2K/boot/device-tools/kyf31-sleep-cycle" "$R/usr/local/bin/kyf31-sleep-cycle"
[ $DEVICE != kyf31 ] || $I -m 755 "$G2K/boot/initramfs/kyf31-touchwd" "$R/usr/local/sbin/kyf31-touchwd"

$I -m 755 "$G2K/devices/common/session/bananui-session-user" "$R/usr/local/sbin/bananui-session-user"

B=$G2K/devices/common/browser
$I -m 755 "$B/keypad-browser-kyf31" "$R/usr/local/bin/keypad-browser-kyf31"
$I -m 644 "$B/config.ini" "$R/opt/keypad-browser/etc/xdg/keypad-browser/config.ini"
for f in keypad-browser-kyf31 io.github.keypad_browser.KeypadBrowser; do
	$I -m 644 "$B/$f.desktop" "$R/usr/local/share/applications/$f.desktop"
done
$I -m 644 "$G2K/ui/shell/data/micromidp/micromidp.desktop" "$R/usr/local/share/applications/micromidp.desktop"

# kyf31-bananui loads snd-aloop only with both files there, and only for this kernel release.
KB=${KBUILD:-$G2K/boot/build}
if [ -f "$KB/sound/drivers/snd-aloop.ko" ] && [ -f "$KB/include/config/kernel.release" ]; then
	$I -m 644 "$KB/sound/drivers/snd-aloop.ko" "$R/usr/local/lib/modules/$(cat "$KB/include/config/kernel.release")/snd-aloop.ko"
	$I -m 644 "$G2K/boot/device-tools/kyf31-audio-tee.conf" "$R/usr/local/share/kyf31/kyf31-audio-tee.conf"
else
	echo "no snd-aloop in $KB: screen recordings will have no sound (make kernel first)" >&2
fi
# kyf31-isdbt loads it from here when the TV starts.
if [ $DEVICE != kyf31 ]; then
	:
elif [ -f "$KB/drivers/spi/spidev.ko" ]; then
	$I -m 644 "$KB/drivers/spi/spidev.ko" "$R/usr/local/lib/kyf31-isdbt/spidev.ko"
else
	echo "no spidev in $KB: 1seg will not work (make kernel first)" >&2
fi

LC=$G2K/boot/src/libcamera-armhf.tgz
[ ! -f "$LC" ] || sudo tar -C "$R/usr/local" --no-same-owner -xzf "$LC"

isdbt=
[ $DEVICE != kyf31 ] || isdbt='make -C /work/garaho2k/boot/device-tools/kyf31-isdbt kyf31-isdbt
install -m 755 /work/garaho2k/boot/device-tools/kyf31-isdbt/kyf31-isdbt /usr/local/bin/kyf31-isdbt'
"$G2K/tools/scripts/trixie_chroot.sh" "set -e
$isdbt
/usr/local/bin/mimeinfo-cache /usr/local/share/applications
ldconfig"
echo "installed into $R"
