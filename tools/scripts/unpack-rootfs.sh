#!/bin/sh
# SPDX-License-Identifier: MIT
# Unpack the rootfs tarball made by `make rootfs` as $G2K_WORKSPACE/rootfs-trixie-armhf,
# the tree trixie_chroot.sh and rust_cross.sh use (and the image of the phone's
# /data/local/trixie). An existing tree is moved aside to rootfs-trixie-armhf.old.
#   unpack-rootfs.sh [TAR]     (default out/rootfs-trixie-armhf.tar)
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
T=${1:-$G2K/out/rootfs-trixie-armhf.tar}
R=$K/rootfs-trixie-armhf
[ -f "$T" ] || { echo "missing $T (make rootfs)" >&2; exit 1; }
if [ -e "$R" ]; then sudo rm -rf "$R.old"; sudo mv "$R" "$R.old"; fi
sudo mkdir -p "$R"
sudo tar -C "$R" --numeric-owner -xpf "$T"
echo "rootfs: $R"
