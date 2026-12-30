#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the A304 Mesa (apply.sh series) natively in the trixie armhf rootfs
# (tools/scripts/trixie_chroot.sh) with the options of the phone's /usr/local/mesa-a304,
# and install it there. The UI's GL users (ui/flashlite's flashlite-run) load it with
# LD_LIBRARY_PATH; the system Mesa from Debian stays as it is.
#   build.sh [--no-install]     source: patches/mesa/src/mesa, build: .../build-a304
# Under qemu this takes a while (about an hour on a 4-core host).
set -eu
P=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
G2K=$(cd "$P/../.." && pwd)
INSTALL=1
[ "${1:-}" != --no-install ] || INSTALL=0
SRC=$P/src/mesa
if [ ! -e "$SRC/.git" ] || [ "$(git -C "$SRC" log -1 --format=%s 2>/dev/null)" != "freedreno/a3xx: wait for idle before indirect constant loads on A304" ]; then
	rm -rf "$SRC"
	sh "$P/apply.sh" "$SRC"
fi
rel=${SRC#"$G2K"/}
OPTS="-Dgallium-drivers=freedreno -Dvulkan-drivers= -Dplatforms=wayland -Dglx=disabled \
-Degl=enabled -Dgbm=enabled -Dgles2=enabled -Dopengl=true -Dllvm=disabled -Dvalgrind=disabled \
-Dbuildtype=release -Dgles1=disabled -Dfreedreno-kmds=msm -Dbuild-tests=false -Dtools= \
-Dprefix=/usr/local/mesa-a304 -Dlibdir=lib -Dglvnd=disabled -Dgallium-xa=disabled \
-Dgallium-va=disabled -Dgallium-vdpau=disabled -Dvideo-codecs= -Dwrap_mode=nofallback"
"$G2K/tools/scripts/trixie_chroot.sh" "set -e; cd /work/garaho2k/$rel
[ -f build-a304/build.ninja ] || meson setup build-a304 $OPTS
ninja -C build-a304
if [ $INSTALL = 1 ]; then meson install -C build-a304 --no-rebuild >/dev/null; ls -l /usr/local/mesa-a304/lib/libEGL.so.1; fi"
