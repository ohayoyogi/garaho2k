#!/bin/bash
# SPDX-License-Identifier: MIT
# Run a command inside the Ubuntu 14.04 build chroot as uid 1000.
# The bind mounts live in a private mount namespace (unshare -m), so they never
# propagate to the host and disappear when the command exits.
#
# Usage: twrp_chroot.sh 'cd /src && source build/envsetup.sh && lunch omni_KYF31-eng && make -j4 recoveryimage'
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
W=$K/twrp
C=$W/chroot

exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; W="$2"; CMD="$3"; H="$4"
mount --make-rprivate /
for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
mount --bind "$W/src" "$C/src"
mount --bind "$W/dist" "$C/dist"
chroot --userspec=1000:1000 "$C" env -i HOME="$H" PATH=/usr/bin:/bin LC_ALL=C bash -c "$CMD"
' _ "$C" "$W" "$1" "$HOME"
