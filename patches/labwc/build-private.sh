#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the phone's labwc (Debian's 0.8.3 with ./debian-patches) for a private directory, for
# systems whose own labwc is too old. Used by scripts/build-emulator-deb.sh in Ubuntu 24.04.
#   build-private.sh SOURCES PREFIX DESTDIR WORKDIR
# SOURCES has the archives named in versions.lock (LABWC_*, WLROOTS_*, WAYLAND_*), which the
# caller has checked; WORKDIR is an empty directory. Only bin/labwc is installed: wlroots and
# wayland, too old there as well, are inside it, and none of labwc's desktop files (login
# session, portals, icons).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
src=$1; prefix=$2; dest=$3; work=$4
. "$here/../../versions.lock"
cd "$work"
unpack() {
	mkdir -p "$1"
	tar xf "$src/${2##*/}" -C "$1" --strip-components=1
}
unpack wayland "$WAYLAND_ORIG"
unpack wlroots "$WLROOTS_ORIG"
unpack labwc "$LABWC_ORIG"
# The patches of the Debian packages that the phone's build has too, then ours.
tar xf "$src/${WLROOTS_DEBIAN##*/}" -C wlroots
grep -v '^#' wlroots/debian/patches/series | while read -r p; do
	patch -s -d wlroots -p1 < "wlroots/debian/patches/$p"
done
for p in "$here"/debian-patches/*.patch; do patch -s -d labwc -p1 < "$p"; done

export PKG_CONFIG_PATH=$work/libs/lib/pkgconfig PATH=$work/libs/bin:$PATH
unset LDFLAGS
build() {
	name=$1; shift
	meson setup "build-$name" "$name" --libdir=lib --buildtype=release -Dwerror=false "$@"
	ninja -C "build-$name"
}
build wayland --prefix="$work/libs" --default-library=static \
	-Dtests=false -Ddocumentation=false -Ddtd_validation=false
ninja -C build-wayland install
# labwc includes the headers of the drm and libinput backends; the emulator never uses them.
build wlroots --prefix="$work/libs" --default-library=static -Dc_std=c11 \
	-Dbackends=drm,libinput,x11 -Drenderers= -Dallocators= -Dsession=enabled \
	-Dxwayland=disabled -Dexamples=false -Dxcb-errors=disabled
ninja -C build-wlroots install
build labwc --prefix="$prefix" -Dxwayland=disabled -Dicon=disabled -Dsvg=disabled \
	-Dman-pages=disabled -Dnls=disabled
mkdir -p "$dest$prefix/bin"
install -s -m 755 build-labwc/labwc "$dest$prefix/bin/labwc"
