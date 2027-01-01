#!/bin/sh
# SPDX-License-Identifier: MIT
# Make the KYF31's Debian trixie armhf rootfs (the tree that goes to /data/local/trixie) as a
# tarball, from Debian and this repository only:
#   1. mmdebstrap, variant "minbase" (as the phone's debootstrap), plus packages.txt;
#   2. the patched feedbackd (mk-feedbackd.sh), labwc (mk-labwc.sh) and ModemManager
#      (mk-modemmanager.sh), and kyf31-config (mk-kyf31-config.sh);
#   3. customize.sh: host name, time zone, no machine id, sources.list.
# Our own programs (/usr/local, /opt) are not part of it: they are built in their
# repositories and installed on top (docs/development/build-and-deploy.md).
#
# Runs as root on a Debian host with mmdebstrap >= 1.3 and qemu-user binfmt for armhf; the
# kyf31-tools build chroot has both:
#   kyf31-tools/scripts/mm_chroot.sh --root '<this repo>/rootfs/mk-rootfs.sh OUT.tar'
#
# Usage: [DEVICE=kyf39] mk-rootfs.sh OUT.tar       (default kyf31; picks the config package)
# Env:   SNAPSHOT=YYYYMMDDTHHMMSSZ  take trixie as it was then (see mirror.sh). Not needed:
#                                   the tested versions are a record, not a requirement.
#        MIRROR=URL                 another Debian mirror.
#        FEEDBACKD_DEBS=DIR         prebuilt feedbackd packages (else built into out/feedbackd).
#        LABWC_DEBS=DIR             prebuilt labwc package (else built into out/labwc).
#        MODEMMANAGER_DEBS=DIR      prebuilt ModemManager packages (else built into
#                                   out/modemmanager, over an hour under qemu).
#        BUILD_TREE=1               keep headers and compiler internals: a tree to build our
#                                   programs in (scripts/build-all.sh), not the phone's copy.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUT.tar" >&2; exit 2; }
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=$1
export DEVICE="${DEVICE:-kyf31}"
. "$R/mirror.sh"

FB=${FEEDBACKD_DEBS:-$R/out/feedbackd}
if ! ls "$FB"/feedbackd_*+kyf31_armhf.deb >/dev/null 2>&1; then
	sh "$R/mk-feedbackd.sh" "$FB"
fi
# labwc and ModemManager: build them again when their patches moved to a new version
version() { sed -n 's/.*dch -v \([^ ]*\).*/\1/p' "$R/../patches/$1/build.sh"; }
LABWC=${LABWC_DEBS:-$R/out/labwc}
labwc_deb=$LABWC/labwc_$(version labwc)_armhf.deb
[ -f "$labwc_deb" ] || sh "$R/mk-labwc.sh" "$LABWC"
MM=${MODEMMANAGER_DEBS:-$R/out/modemmanager}
mm_version=$(version modemmanager)
if [ ! -f "$MM/modemmanager_${mm_version}_armhf.deb" ] || [ ! -f "$MM/libmm-glib0_${mm_version}_armhf.deb" ]; then
	sh "$R/mk-modemmanager.sh" "$MM"
fi
sh "$R/mk-kyf31-config.sh" "$R/out"
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
for p in feedbackd feedbackd-common libfeedback-0.0-0 gir1.2-lfb-0.0 libfeedback-dev; do
	cp "$FB"/${p}_*+kyf31_*.deb "$D/"
done
cp "$labwc_deb" "$MM/modemmanager_${mm_version}_armhf.deb" "$MM/libmm-glib0_${mm_version}_armhf.deb" "$D/"
cp "$R/out/kyf31-config_$(cat "$R/../VERSION")_all.deb" "$D/"

PKGS=$(grep -v '^#' "$R/packages.txt" | paste -sd, -)
[ "${BUILD_TREE:-0}" != 1 ] || PKGS=$PKGS,$(grep -v '^#' "$R/packages-buildtree.txt" | paste -sd, -)

# The same paths the phone's rootfs was copied without (documentation, translations,
# headers, compiler internals), except the copyright files. A build tree keeps the headers
# and compiler internals.
DEVEXCL="--dpkgopt=path-exclude=/usr/include/* --dpkgopt=path-exclude=/usr/lib/gcc/* --dpkgopt=path-exclude=/usr/lib/llvm-19/*"
[ "${BUILD_TREE:-0}" != 1 ] || DEVEXCL=
set -f
# shellcheck disable=SC2086
mmdebstrap --mode=root --architectures=armhf --variant=minbase \
	--aptopt="$APTOPT" \
	--dpkgopt='path-exclude=/usr/share/doc/*' \
	--dpkgopt='path-include=/usr/share/doc/*/copyright' \
	--dpkgopt='path-exclude=/usr/share/man/*' \
	--dpkgopt='path-exclude=/usr/share/locale/*' \
	--dpkgopt='path-include=/usr/share/locale/locale.alias' \
	$DEVEXCL \
	--include="$PKGS" \
	--customize-hook="copy-in $D /tmp" \
	--customize-hook="chroot \"\$1\" sh -eu -c 'DEBIAN_FRONTEND=noninteractive apt-get install -y /tmp/${D##*/}/*.deb && rm -rf /tmp/${D##*/}'" \
	--customize-hook="DEVICE=$DEVICE sh $R/customize.sh \"\$1\"" \
	trixie "$OUT" "deb $MIRROR_URL trixie main"
ls -l "$OUT"
