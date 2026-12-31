#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs on the KYF31 under mainline Linux (the bring-up initramfs, busybox sh) and stands
# in for a launcher: it runs micromidp-linuxdev in the Debian chroot on /data and gives
# the screen back to the console however micromidp ends. kyf31_ml_mm.sh pushes this file
# and starts it detached.
#
# Usage: [MM_DISPLAY=SPEC] kyf31_ml_launcher.sh [micromidp args...]
R=/data/local/linux
DISPLAY_SPEC=${MM_DISPLAY:-fbdev:/dev/fb0,blank=0}

# The console (fbcon) draws on the same framebuffer, so take it off while micromidp runs.
fbcon=
for v in /sys/class/vtconsole/vtcon*; do
	grep -q 'frame buffer' $v/name && fbcon=$v
done
[ -n "$fbcon" ] && echo 0 > $fbcon/bind

chroot $R /usr/bin/env -i PATH=/usr/bin:/bin HOME=/root /bin/sh -c '
d=$1; shift
cd /opt/micromidp && exec ./micromidp-linuxdev --display "$d" \
  --keymap keymaps/kyf31.keymap --data /data/micromidp --cache /tmp/micromidp "$@" \
  > /tmp/micromidp.out 2>&1' sh "$DISPLAY_SPEC" "$@"
rc=$?

if [ $rc -gt 128 ]; then
	echo "[launcher] micromidp crashed: signal $((rc - 128))" >> $R/tmp/micromidp.out
else
	echo "[launcher] micromidp exited: status $rc" >> $R/tmp/micromidp.out
fi

# Rebinding fbcon repaints the console over micromidp's last frame.
[ -n "$fbcon" ] && echo 1 > $fbcon/bind
