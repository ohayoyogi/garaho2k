#!/bin/sh
# SPDX-License-Identifier: MIT
# Build labwc for armhf in a temporary trixie chroot, like mk-feedbackd.sh.
# Usage: mk-labwc.sh [OUT] (default: rootfs/out/labwc)
# KEYRING=FILE: Debian archive keys, for a host whose debian-archive-keyring has no trixie keys.
set -eu
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
M=$(dirname -- "$R")
OUT=${1:-$R/out/labwc}
. "$R/mirror.sh"
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)

mmdebstrap --mode=root --architectures=armhf --variant=buildd \
	--include=devscripts,ca-certificates \
	--aptopt="$APTOPT" \
	${KEYRING:+--keyring="$KEYRING"} \
	--customize-hook="copy-in $M/patches/labwc /root" \
	--customize-hook='chroot "$1" sh -eu -c "
		apt-get update -qq
		apt-get build-dep -y -qq labwc=0.8.3-1
		/root/labwc/build.sh"' \
	--customize-hook="sync-out /root/labwc/out $OUT" \
	trixie /dev/null "deb $MIRROR_URL trixie main" "deb-src $MIRROR_URL trixie main"
ls -l "$OUT"
