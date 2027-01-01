#!/bin/sh
# SPDX-License-Identifier: MIT
# Compare what this tree built with a manifest taken from the phone
# (rootfs/reference/deployed-manifest-*.txt: "md5  place:path"):
#   /cache/extlinux/F  boot/out/extlinux-kyf31/extlinux/F  (boot/mk-cache-payload.sh)
#   initramfs:/F       boot/initramfs-kyf31.cpio.gz
#   trixie:/F          $G2K_WORKSPACE/rootfs-trixie-armhf/F
# Prints SAME / DIFF / MISSING per file and a summary. Built files are not expected to be
# byte-identical everywhere (newer Debian packages, build paths); DIFF lists what to look at.
#   compare-deployed.sh [MANIFEST]
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
MAN=${1:-$(ls "$G2K"/rootfs/reference/deployed-manifest-*.txt | tail -1)}
R=$K/rootfs-trixie-armhf
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
if [ -f "$G2K/boot/initramfs-kyf31.cpio.gz" ]; then
	mkdir "$t/i" && (cd "$t/i" && zcat "$G2K/boot/initramfs-kyf31.cpio.gz" | cpio -id --quiet 2>/dev/null)
fi
same=0 diff=0 miss=0
while read -r sum path; do
	case $sum in ''|'#'*) continue ;; esac
	case $path in
		/cache/extlinux/*) f=$G2K/boot/out/extlinux-kyf31/extlinux/${path#/cache/extlinux/} ;;
		initramfs:*) f=$t/i${path#initramfs:} ;;
		trixie:*) f=$R${path#trixie:} ;;
		*) continue ;;
	esac
	if [ ! -e "$f" ]; then echo "MISSING $path"; miss=$((miss + 1))
	elif [ "$(md5sum < "$f" | cut -d' ' -f1)" = "$sum" ]; then echo "SAME    $path"; same=$((same + 1))
	else echo "DIFF    $path"; diff=$((diff + 1)); fi
done < "$MAN"
echo "same=$same diff=$diff missing=$miss ($MAN)"
