#!/bin/bash
# Run a command in the Debian 13 (trixie) armhf rootfs that is meant for the KYF31's
# /data (bananui). Runs through the host's qemu-arm binfmt (flag F, so nothing is copied
# into the rootfs). Mounts live in a private mount namespace (unshare -m) and vanish on
# exit, like mm_chroot.sh. The kyf31 workspace is bind-mounted at /work.
#
# Usage: trixie_chroot.sh [--user] '<command>'     (root by default: it is our own rootfs)
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
C=$K/rootfs-trixie-armhf
USERSPEC=0:0
if [ "${1:-}" = --user ]; then USERSPEC=1000:1000; shift; fi

exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; G2K="$3"; U="$4"; CMD="$5"
mount --make-rprivate /
for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
mount -t tmpfs tmpfs "$C/tmp"
mkdir -p "$C/work" "$C$G2K"
mount --bind "$K" "$C/work"
if [ ! -e "$C/work/garaho2k" ]; then
    mkdir -p "$C/work/garaho2k"
    mount --bind "$G2K" "$C/work/garaho2k"
fi
cp /etc/resolv.conf "$C/etc/resolv.conf"
chroot --userspec="$U" "$C" env -i HOME=/root PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    G2K_ROOT=/work/garaho2k LC_ALL=C.UTF-8 bash -c "$CMD"
' _ "$C" "$K" "$G2K" "$USERSPEC" "$1"
