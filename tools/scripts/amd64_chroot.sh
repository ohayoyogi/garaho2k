#!/bin/bash
# SPDX-License-Identifier: MIT
# Run a command in the Debian 13 amd64 rootfs used to build and try the bananui emulator
# on the host. Like trixie_chroot.sh, but native, and with the host's runtime directory so
# that a nested compositor can open a window on the host desktop.
#   amd64_chroot.sh [--user] '<command>'
# AMD64_ROOTFS: another amd64 tree (scripts/build-emulator-deb.sh uses an Ubuntu one).
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
C=${AMD64_ROOTFS:-$K/rootfs-trixie-amd64}
USERSPEC=0:0
if [ "${1:-}" = --user ]; then USERSPEC=$(id -u):$(id -g); shift; fi
RUN=/run/user/$(id -u)
exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; G2K="$3"; U="$4"; RUN="$5"; CMD="$6"
mount --make-rprivate /
for d in proc sys dev dev/pts dev/shm; do mount --bind "/$d" "$C/$d"; done
mount -t tmpfs tmpfs "$C/tmp"
mkdir -p "$C/work" "$C$RUN"
mount --bind "$K" "$C/work"
if [ ! -e "$C/work/garaho2k" ]; then
    mkdir -p "$C/work/garaho2k"
    mount --bind "$G2K" "$C/work/garaho2k"
fi
# Without a login session (a server, a build machine) there is none, and only building works.
[ ! -d "$RUN" ] || mount --bind "$RUN" "$C$RUN"
chroot --userspec="$U" "$C" env -i HOME=/tmp PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    G2K_ROOT=/work/garaho2k LC_ALL=C.UTF-8 XDG_RUNTIME_DIR="$RUN" bash -c "$CMD"
' _ "$C" "$K" "$G2K" "$USERSPEC" "$RUN" "$1"
