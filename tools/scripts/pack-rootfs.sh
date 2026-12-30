#!/bin/sh
# SPDX-License-Identifier: MIT
# Pack $G2K_WORKSPACE/rootfs-trixie-armhf, with everything installed in it, as the root file
# system for the phone (/data/local/trixie): out/phone-rootfs-DEVICE.tar and its .sha256.
# `make rootfs` makes a tarball too, but before the UI, the apps and the rest are installed.
# Left out: what the build put there (caches, mount points, the host's resolv.conf; the phone
# writes its own). Stops if a file names this PC's home directory.
#   [DEVICE=kyf39] pack-rootfs.sh [TAR]
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
R=$K/rootfs-trixie-armhf
DEVICE=${DEVICE:-kyf31}
T=${1:-$G2K/out/phone-rootfs-$DEVICE.tar}
[ -x "$R/usr/local/libexec/bananui-shell" ] || { echo "$R has no UI: build and install it first" >&2; exit 1; }
[ "$(sudo cat "$R/etc/hostname")" = "$DEVICE" ] || { echo "$R was not made for $DEVICE" >&2; exit 1; }
found=$(sudo grep -rlaF --exclude-dir=.cargo --exclude-dir=proc --exclude-dir=sys --exclude-dir=dev \
	--exclude-dir=work -e "$HOME/" "$R" || true)
[ -z "$found" ] || { echo "these files name $HOME:" >&2; echo "$found" >&2; exit 1; }
mkdir -p "$(dirname "$T")"
sudo tar -C "$R" --one-file-system --numeric-owner --xattrs --sort=name \
	--exclude=./root/.cargo --exclude='./var/lib/apt/lists/*' --exclude='./var/cache/apt/*' \
	--exclude='./work' --exclude='./tmp/*' --exclude=./etc/resolv.conf -cf "$T.part" .
sudo chown "$(id -u):$(id -g)" "$T.part"
mv "$T.part" "$T"
(cd "$(dirname "$T")" && sha256sum "${T##*/}" > "${T##*/}.sha256")
ls -l "$T"
