#!/bin/sh
# SPDX-License-Identifier: MIT
# mmdebstrap customize hook for mk-rootfs.sh: runs on the host with the rootfs at $1.
set -eu
T=$1
name=${DEVICE:-kyf31}
echo "$name" > "$T/etc/hostname"
grep -q " $name\$" "$T/etc/hosts" || printf '127.0.1.1\t%s\n' "$name" >> "$T/etc/hosts"
# The phone runs on JST; kyf31-sntp in the initramfs sets the clock.
ln -sf /usr/share/zoneinfo/Asia/Tokyo "$T/etc/localtime"
echo Asia/Tokyo > "$T/etc/timezone"
# Every phone needs its own machine id: install-rootfs.sh makes one on the device.
rm -f "$T/var/lib/dbus/machine-id"
: > "$T/etc/machine-id"
# apt on the phone uses the normal mirror, also when the image came from a snapshot.
echo 'deb http://deb.debian.org/debian trixie main' > "$T/etc/apt/sources.list"
rm -f "$T/etc/apt/sources.list.d/"*.list
