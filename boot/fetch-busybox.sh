#!/bin/sh
# SPDX-License-Identifier: MIT
# Download the busybox-static package pinned in versions.lock to boot/dl/ and check it.
# Runs on the host (the build chroot has no curl/wget). boot/mk-rootfs-init.sh uses it.
set -eu
M=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$M/../versions.lock"
D=$M/dl
F=$D/$BUSYBOX_DEB
mkdir -p "$D"
if [ ! -f "$F" ]; then
	curl -fL --retry 3 -o "$F.part" "$BUSYBOX_DEB_URL"
	mv "$F.part" "$F"
fi
echo "$BUSYBOX_DEB_SHA256  $F" | sha256sum -c -
