#!/bin/sh
# SPDX-License-Identifier: MIT
# Build ModemManager 1.24.2-2+kyf31.3 (patches/modemmanager) for armhf in a throwaway trixie
# chroot made by mmdebstrap, and copy the .deb files to OUT. The source package comes from
# Debian's unstable (deb-src only; everything else, build dependencies included, is trixie's).
# Runs as root on a host with mmdebstrap >= 1.3 and qemu-user binfmt for armhf. Takes over an
# hour under qemu.
#
# Usage: mk-modemmanager.sh [OUT]          (default: rootfs/out/modemmanager)
# Env:   MIRROR, SNAPSHOT as for mk-feedbackd.sh (SNAPSHOT also serves the unstable source
#        once unstable has moved past 1.24.2-2).
# KEYRING=FILE: Debian archive keys, for a host whose debian-archive-keyring has no trixie keys.
set -eu
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
M=$(dirname -- "$R")
OUT=${1:-$R/out/modemmanager}
. "$R/mirror.sh"
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)

mmdebstrap --mode=root --architectures=armhf --variant=buildd \
	--include=devscripts,ca-certificates \
	--aptopt="$APTOPT" \
	${KEYRING:+--keyring="$KEYRING"} \
	--customize-hook="copy-in $M/patches/modemmanager /root" \
	--customize-hook='chroot "$1" sh -eu -c "
		apt-get update -qq
		mkdir -p /root/modemmanager/work && cd /root/modemmanager/work
		apt-get source --download-only modemmanager=1.24.2-2
		dpkg-source -x modemmanager_1.24.2-2.dsc deps
		apt-get build-dep -y -qq --arch-only -P nocheck,nodoc ./deps
		rm -rf deps
		sh /root/modemmanager/build.sh /root/modemmanager/out
		ls -l /root/modemmanager/out"' \
	--customize-hook="sync-out /root/modemmanager/out $OUT" \
	trixie /dev/null "deb $MIRROR_URL trixie main" "deb-src $MIRROR_URL trixie main" \
	"deb-src $MIRROR_URL sid main"
ls -l "$OUT"
