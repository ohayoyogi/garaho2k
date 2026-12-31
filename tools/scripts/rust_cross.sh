#!/bin/bash
# SPDX-License-Identifier: MIT
# Cross-build Rust for the KYF31 (armv7 hard-float) in the Debian 12 build chroot.
# Like mm_chroot.sh, plus: bananui-src bind-mounted at its host path, and the trixie armhf
# rootfs at /sysroot (link-time sysroot, so binaries match the phone's glibc and libs).
# rustup/cargo live in mm-build/work/rust (RUSTUP_HOME, CARGO_HOME).
#
# Usage: rust_cross.sh '<command>'
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
C=$K/mm-build/chroot
R=$K/mm-build/work/rust

exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; G2K="$3"; R="$4"; CMD="$5"
mount --make-rprivate /
for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
for d in "$G2K" "$K/mm-build/work" "$K/bananui-src" "$K/tools/jdk8"; do
    [ -d "$d" ] || continue
    mkdir -p "$C$d"
    mount --bind "$d" "$C$d"
done
mkdir -p "$C/work/garaho2k"
mount --bind "$G2K" "$C/work/garaho2k"
if [ -d "$K/bananui-src" ]; then
    mkdir -p "$C/work/bananui-src"
    mount --bind "$K/bananui-src" "$C/work/bananui-src"
fi
mkdir -p "$C/sysroot"
mount --bind -o ro "$K/rootfs-trixie-armhf" "$C/sysroot"
cp /etc/resolv.conf "$C/etc/resolv.conf"
chroot --userspec=1000:1000 "$C" env -i HOME=/tmp LC_ALL=C.UTF-8 \
    G2K_ROOT="$G2K" \
    RUSTUP_HOME="$R/rustup" CARGO_HOME="$R/cargo" \
    PATH="$R/cargo/bin:$K/tools/jdk8/bin:/usr/sbin:/usr/bin:/sbin:/bin" \
    CARGO_TARGET_ARMV7_UNKNOWN_LINUX_GNUEABIHF_LINKER=arm-linux-gnueabihf-gcc \
    CARGO_TARGET_ARMV7_UNKNOWN_LINUX_GNUEABIHF_RUSTFLAGS="-C link-arg=--sysroot=/sysroot --remap-path-prefix=$R=/rust --remap-path-prefix=$G2K=/garaho2k" \
    CC_armv7_unknown_linux_gnueabihf="arm-linux-gnueabihf-gcc --sysroot=/sysroot" \
    PKG_CONFIG_SYSROOT_DIR=/sysroot \
    PKG_CONFIG_LIBDIR=/sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig:/sysroot/usr/share/pkgconfig \
    PKG_CONFIG_ALLOW_CROSS=1 \
    G2K_ALSA_TIME64=1 \
    bash -c "$CMD"
' _ "$C" "$K" "$G2K" "$R" "$1"
