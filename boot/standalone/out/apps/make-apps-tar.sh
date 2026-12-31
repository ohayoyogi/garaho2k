#!/bin/bash
# SPDX-License-Identifier: MIT
# Bundle the UI rootfs files for the settings/camera/TV apps, the launch fallback and the
# micromidp end-key dialog (bananui-shell kyf31-device) and wroomd, as paths relative to /data/local/trixie.
# No phone access. Output: out/apps/apps.tar.gz + apps.sha256
set -euo pipefail
G2K=$(cd "$(dirname "$0")/../../../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
F=$K/rootfs-trixie-armhf
O=$G2K/boot/standalone/out/apps
S=$O/stage
rm -rf "$S"; mkdir -p "$S"
put() { install -D -m "$1" "$2" "$S/$3"; }
put 755 "$F/usr/local/libexec/bananui-shell" usr/local/libexec/bananui-shell
put 644 "$F/usr/local/share/bananui/scripts/themes/shell.ipt" usr/local/share/bananui/scripts/themes/shell.ipt
put 755 "$F/usr/local/lib/arm-linux-gnueabihf/libbananui2.so.0" usr/local/lib/arm-linux-gnueabihf/libbananui2.so.0
put 644 "$G2K/ui/shell/data/micromidp/micromidp.desktop" usr/local/share/applications/micromidp.desktop
put 755 "$G2K/ui/shell/data/micromidp/micromidp-launch" opt/micromidp/micromidp-launch
# wroomd: SIM, network state and SMS for the shell (started by the initramfs kyf31-bananui)
if [ -f "$G2K/system/wroomd/target/release/wroomd" ]; then
	put 755 "$G2K/system/wroomd/target/release/wroomd" usr/local/bin/wroomd
elif [ -f "$F/usr/local/bin/wroomd" ]; then
	put 755 "$F/usr/local/bin/wroomd" usr/local/bin/wroomd
fi
put 644 "$G2K/system/wroomd/dbus/de.abscue.obp.Wroomd.conf" etc/dbus-1/system.d/de.abscue.obp.Wroomd.conf
# Mobile data through wroomd: its settings, the hook that configures wwan0 and the udev
# rule that tells it which interface is the data channel
put 644 "$G2K/boot/device-tools/wroomd.default" etc/default/wroomd
put 755 "$G2K/boot/device-tools/kyf31-wroomd-net" usr/local/libexec/kyf31-wroomd-net
put 644 "$G2K/system/wroomd/udev/77-wroomd-net-qcom.rules" etc/udev/rules.d/77-wroomd-net-qcom.rules
# 1seg TV: the receiver (spidev on the FC8180 tuner; it loads spidev.ko itself) and the
# player.
if [ -f "$G2K/boot/device-tools/kyf31-isdbt/kyf31-isdbt" ]; then
	put 755 "$G2K/boot/device-tools/kyf31-isdbt/kyf31-isdbt" usr/local/bin/kyf31-isdbt
fi
if [ -f "$G2K/boot/build/drivers/spi/spidev.ko" ]; then
	put 644 "$G2K/boot/build/drivers/spi/spidev.ko" usr/local/lib/kyf31-isdbt/spidev.ko
fi
# micromidp dlopen()s libasound.so.2 for its sound (libasound2t64 + libasound2-data)
put 644 "$F/usr/lib/arm-linux-gnueabihf/libasound.so.2.0.0" usr/lib/arm-linux-gnueabihf/libasound.so.2
(cd "$F" && find usr/share/alsa -type f) | while read -r f; do put 644 "$F/$f" "$f"; done
(cd "$S" && find . -type f ! -name FILES ! -name SHA256SUMS | LC_ALL=C sort | sed 's|^\./||' > FILES && xargs sha256sum < FILES > SHA256SUMS)
tar -C "$S" -czf "$O/apps.tar.gz" .
sha256sum "$O/apps.tar.gz" | cut -d' ' -f1 > "$O/apps.sha256"
cat "$S/FILES"
