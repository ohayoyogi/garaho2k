#!/bin/bash
# SPDX-License-Identifier: MIT
# Run a command in the Debian 12 build chroot that mirrors docker/linux-sbc-build.
# Mounts live in a private mount namespace (unshare -m) and vanish on exit.
# The micromidp checkout and the JDK are bind-mounted at their host paths.
#
# Usage: mm_chroot.sh [--root] '<command>'
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
C=$K/mm-build/chroot
USERSPEC=1000:1000
if [ "${1:-}" = --root ]; then USERSPEC=0:0; shift; fi

exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; G2K="$3"; U="$4"; CMD="$5"
mount --make-rprivate /
for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
for d in "$G2K" "$K/repo/micromidp" "$K/tools/jdk8" "$K/mm-build/work" "$K/mainline"; do
    [ -d "$d" ] || continue
    mkdir -p "$C$d"
    mount --bind "$d" "$C$d"
done
mkdir -p "$C/work/garaho2k"
mount --bind "$G2K" "$C/work/garaho2k"
cp /etc/resolv.conf "$C/etc/resolv.conf"
chroot --userspec="$U" "$C" env -i HOME=/tmp PATH=/usr/sbin:/usr/bin:/sbin:/bin LC_ALL=C.UTF-8 \
    G2K_ROOT="$G2K" JDK8="$K/tools/jdk8" bash -c "$CMD"
' _ "$C" "$K" "$G2K" "$USERSPEC" "$1"
