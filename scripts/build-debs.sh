#!/bin/sh
# SPDX-License-Identifier: MIT
# Build Debian binary packages (.deb) for Garaho2k components that carry debian/ packaging,
# plus the device configuration package (kyf31-config).
#
# Usage:
#   ./scripts/build-debs.sh [--trixie] [OUT_DIR]
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

if [ "${1:-}" = "--trixie" ]; then
	shift
	exec "$G2K/tools/scripts/trixie_chroot.sh" "cd /work/garaho2k && ./scripts/build-debs.sh $*"
fi

OUT=${1:-$G2K/out/debs}
LOG="$OUT/logs"
mkdir -p "$OUT" "$LOG"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
LOG=$(CDPATH= cd -- "$LOG" && pwd)

echo "=== Building kyf31-config package ==="
sh "$G2K/rootfs/mk-kyf31-config.sh" "$OUT"

# Build libbananui first, install it into the build environment so dependent packages link cleanly
for comp in ui/libbananui ui/shell ui/apps; do
	[ -d "$G2K/$comp/debian" ] || continue
	name=$(echo "$comp" | tr '/' '-')
	echo "=== Building Debian package: $comp ==="
	cd "$G2K/$comp"
	if [ "$comp" != "ui/libbananui" ]; then
		printf 'libbananui2 0 libbananui2-0 (>= 0.1.0~kyf31)\n' > debian/shlibs.local
	fi
	dpkg-buildpackage -us -uc -b -d > "$LOG/$name.log" 2>&1 || {
		rm -f debian/shlibs.local
		tail -n 30 "$LOG/$name.log" >&2
		exit 1
	}
	rm -f debian/shlibs.local
	mv ../*.deb ../*.buildinfo ../*.changes ../*.ddeb "$OUT/" 2>/dev/null || true
	dh_clean >/dev/null 2>&1 || true
done

ls -la "$OUT"/*.deb
