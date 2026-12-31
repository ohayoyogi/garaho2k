#!/bin/bash
# SPDX-License-Identifier: MIT
# Run a command in the Debian 13 (trixie) armhf rootfs that is meant for the KYF31's
# /data (bananui). Runs through the host's qemu-arm binfmt (flag F, so nothing is copied
# into the rootfs). Mounts live in a private mount namespace (unshare -m) and vanish on
# exit, like mm_chroot.sh. The workspace entries are visible at /work.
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
mkdir -p "$C/work"
# Give the calling clone its own mount point without changing the workspace symlink.
mount -t tmpfs -o mode=0755 tmpfs "$C/work"
shopt -s dotglob nullglob
for path in "$K"/*; do
    name=${path##*/}
    [ "$name" != garaho2k ] || continue
    target=$C/work/$name
    if [ -L "$path" ]; then
        cp -P -- "$path" "$target"
        continue
    elif [ -d "$path" ]; then
        mkdir -- "$target"
    else
        touch -- "$target"
    fi
    # Plain binds also expose the rootfs entry without cloning the mounts inside it.
    mount --bind "$path" "$target"
done
mkdir "$C/work/garaho2k"
mount --bind "$G2K" "$C/work/garaho2k"
cp /etc/resolv.conf "$C/etc/resolv.conf"
chroot --userspec="$U" "$C" env -i HOME=/root PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    G2K_ROOT=/work/garaho2k LC_ALL=C.UTF-8 bash -c "$CMD"
' _ "$C" "$K" "$G2K" "$USERSPEC" "$1"
