#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the patched feedbackd packages (0.8.2-1+kyf31, feedback/debian-patches) for armhf in a
# throwaway trixie chroot made by mmdebstrap, and copy the .deb files to OUT.
# Runs as root on a Debian host with mmdebstrap >= 1.3 and qemu-user binfmt for armhf
# (kyf31-tools mm_chroot.sh --root has both). Takes about 20 minutes under qemu.
#
# Usage: mk-feedbackd.sh [OUT]          (default: rootfs/out/feedbackd)
# Env:   MIRROR (default http://deb.debian.org/debian), SNAPSHOT (e.g. 20261121T000000Z: use
#        snapshot.debian.org, for when trixie no longer carries feedbackd 0.8.2-1)
set -eu
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
M=$(dirname -- "$R")
OUT=${1:-$R/out/feedbackd}
. "$R/mirror.sh"
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)

# The source package: feedback/build.sh expects the two archives in feedback/work. It is run
# on a copy of feedback/, so the tracked tree is not written to.
mmdebstrap --mode=root --architectures=armhf --variant=buildd \
	--include=devscripts,ca-certificates \
	--aptopt="$APTOPT" \
	--customize-hook="copy-in $M/patches/feedbackd /root" \
	--customize-hook='chroot "$1" sh -eu -c "
		apt-get update -qq
		apt-get build-dep -y -qq -P nodoc feedbackd=0.8.2-1
		mkdir -p /root/feedbackd/work && cd /root/feedbackd/work
		apt-get source --download-only feedbackd=0.8.2-1
		sh /root/feedbackd/build.sh
		ls -l /root/feedbackd/out"' \
	--customize-hook="sync-out /root/feedbackd/out $OUT" \
	trixie /dev/null "deb $MIRROR_URL trixie main" "deb-src $MIRROR_URL trixie main"
ls -l "$OUT"
