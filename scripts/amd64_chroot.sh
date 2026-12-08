#!/bin/bash
# Run a command in the Debian 13 amd64 rootfs used to build and try the bananui emulator
# on the host. Like trixie_chroot.sh, but native, and with the host's runtime directory so
# that a nested compositor can open a window on the host desktop.
#   amd64_chroot.sh [--user] '<command>'
set -eu
K=$(cd "$(dirname "$0")/../.." && pwd)
C=$K/rootfs-trixie-amd64
USERSPEC=0:0
if [ "${1:-}" = --user ]; then USERSPEC=$(id -u):$(id -g); shift; fi
RUN=/run/user/$(id -u)
exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; U="$3"; RUN="$4"; CMD="$5"
mount --make-rprivate /
for d in proc sys dev dev/pts dev/shm; do mount --bind "/$d" "$C/$d"; done
mount -t tmpfs tmpfs "$C/tmp"
mkdir -p "$C/work" "$C$RUN"
mount --bind "$K" "$C/work"
mount --bind "$RUN" "$C$RUN"
chroot --userspec="$U" "$C" env -i HOME=/tmp PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    LC_ALL=C.UTF-8 XDG_RUNTIME_DIR="$RUN" bash -c "$CMD"
' _ "$C" "$K" "$USERSPEC" "$RUN" "$1"
