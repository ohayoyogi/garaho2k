#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
out=${1:-$root/out}
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
apt-get source labwc=0.8.3-1
cd labwc-0.8.3

mkdir -p debian/patches
for patch in "$root"/debian-patches/*.patch; do
	cp "$patch" debian/patches/
	basename "$patch" >> debian/patches/series
done
DEBEMAIL=noreply@localhost DEBFULLNAME=KYF31 dch -v 0.8.3-1+kyf31.1 --distribution trixie \
	'KYF31: allow root with matching IDs and optionally hide the startup cursor.'
dpkg-buildpackage -b -uc -us
cp ../*.deb "$out/"
