#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work="$root/work/package"
mkdir -p "$root/work" "$root/out"
for archive in feedbackd_0.8.2.orig.tar.xz feedbackd_0.8.2-1.debian.tar.xz; do
  if [ ! -f "$root/work/$archive" ]; then
    echo "source archive not found: $root/work/$archive" >&2
    echo "Put it there from Debian's feedbackd 0.8.2-1 source." >&2
    exit 1
  fi
done
rm -rf "$work"
mkdir -p "$work"
tar -xf "$root/work/feedbackd_0.8.2.orig.tar.xz" -C "$work"
cd "$work/feedbackd-0.8.2"
tar -xf "$root/work/feedbackd_0.8.2-1.debian.tar.xz"
mkdir -p debian/patches
cp "$root"/debian-patches/*.patch debian/patches/
for patch in "$root"/debian-patches/*.patch; do basename "$patch"; done >> debian/patches/series
# A distinct version keeps apt from replacing the patched daemon with Debian's.
DEBEMAIL=noreply@localhost DEBFULLNAME=kyf31 dch -v 0.8.2-1+kyf31 --distribution trixie \
  'KYF31: LED sharing with the charging trigger, LED priority, vibration wake lock, Haptic ownership.'
dpkg-buildpackage -us -uc -b -Pnodoc
rm -f "$root"/out/*.deb
cp ../*.deb "$root/out/"
