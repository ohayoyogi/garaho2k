#!/bin/sh
# Build and install the Garaho2k Meson UI & daemon components in dependency order.
# Run inside trixie_chroot.sh (for armhf target) or amd64_chroot.sh (for desktop emulator),
# or pass --trixie / --amd64 from the host to enter the chroot automatically.
#
# Usage:
#   ./scripts/build-ui.sh [--trixie | --amd64] [--test]
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

case "${1:-}" in
	--trixie)
		shift
		exec "$G2K/tools/scripts/trixie_chroot.sh" "cd /work/garaho2k && ./scripts/build-ui.sh $*"
		;;
	--amd64)
		shift
		exec "$G2K/tools/scripts/amd64_chroot.sh" "cd /work/garaho2k && ./scripts/build-ui.sh $*"
		;;
esac

RUN_TESTS=0
if [ "${1:-}" = "--test" ]; then
	RUN_TESTS=1
fi

PREFIX=${PREFIX:-/usr/local}
BUILD_SUFFIX=${BUILD_SUFFIX:-$(dpkg --print-architecture 2>/dev/null || uname -m)}

COMPONENTS="
ui/libbananui
ui/shell
ui/apps
ui/clock
ui/browser
system/callaudio
system/subdisplay
"

for comp in $COMPONENTS; do
	[ -f "$G2K/$comp/meson.build" ] || continue
	bdir="$G2K/$comp/_build-$BUILD_SUFFIX"
	echo "=== Building $comp ($bdir) ==="
	if [ ! -f "$bdir/build.ninja" ]; then
		meson setup "$bdir" "$G2K/$comp" --prefix="$PREFIX"
	else
		meson setup --reconfigure "$bdir" "$G2K/$comp" --prefix="$PREFIX"
	fi
	ninja -C "$bdir"
	if [ "$RUN_TESTS" -eq 1 ]; then
		meson test -C "$bdir" --print-errorlogs
	fi
	ninja -C "$bdir" install
done
ldconfig 2>/dev/null || true
echo "=== Garaho2k Meson components built and installed to $PREFIX ==="
