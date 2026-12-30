#!/sbin/sh
# SPDX-License-Identifier: MIT
# Runs on the KYF31 under TWRP (busybox sh), standing in for a launcher: it runs
# micromidp-linuxdev in the Debian chroot and, however micromidp ends, records how and
# hands the screen back to TWRP. kyf31_mm.sh pushes this file and starts it detached.
#
# Usage: [MM_DISPLAY=SPEC] kyf31_launcher.sh RECOVERY_PID [micromidp args...]
R=/data/local/linux
RP=$1
shift
DISPLAY_SPEC=${MM_DISPLAY:-fbdev:/dev/graphics/fb0,blank=0}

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

# A crashed micromidp leaves its last frame on the panel. TWRP repaints only when
# something changes, so resume it and change a variable: that redraws the whole screen.
kill -CONT $RP
twrp set tw_micromidp_status $rc >/dev/null 2>&1
