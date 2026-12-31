#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise the moved root, using only temporary mounts and fake device trees.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
uins=${UINS_SCRIPT:-"$here/../initramfs/kyf31-uins"}
namespace=-Urm
if [ "$(id -u)" -eq 0 ]; then
	namespace=-m
fi
if ! unshare "$namespace" true 2>/dev/null; then
	echo "SKIP: mount namespace unavailable ($namespace)"
	exit 77
fi
scratch=$(mktemp -d)
trap 'rmdir "$scratch"' EXIT
unshare "$namespace" sh -ec '
	root=$1
	mount -t tmpfs tmpfs "$root"
	mkdir -p "$root/bin" "$root/proc"
	cp "$(command -v busybox)" "$root/bin/busybox"
	cp "$2" "$root/uins"
	mount --bind /proc "$root/proc"
	cat > "$root/setup" <<\SETUP
set -eu
/bin/busybox --install -s /bin
R=/data/ui
mkdir -p /config /mnt /data
mount -t tmpfs tmpfs /data
mkdir -p "$R/proc" "$R/sys" "$R/dev/pts" "$R/dev/shm" \
	"$R/dev/ffs-mtp" "$R/run" "$R/initrd/data" "$R/bin"
mount -t tmpfs tmpfs /config
mount -t tmpfs tmpfs /mnt
mount -t tmpfs tmpfs "$R/initrd/data"
mount -t tmpfs tmpfs "$R/dev/ffs-mtp"
mount -t tmpfs tmpfs "$R/run"
mount -o bind /proc "$R/proc"
echo inherited > "$R/dev/ffs-mtp/hidden"
echo inherited > "$R/initrd/data/hidden"
echo runtime > "$R/run/visible"
cp /bin/busybox "$R/bin/busybox"
cat > "$R/check" <<\CHECK
set -eu
test "$(/bin/busybox cat /run/visible)" = runtime
test ! -e /dev/ffs-mtp/hidden
test ! -e /initrd/data/hidden
for path in /config /mnt /data; do
	test ! -e "$path"
done
for path in /proc /sys /dev /dev/pts /dev/shm /run; do
	/bin/busybox grep -Fq " $path " /proc/self/mountinfo
done
/bin/busybox unshare -Ur /bin/busybox true
CHECK
cat > /observe <<\OBSERVE
set -eu
# Stay rooted at the old root and open mountinfo before /uins detaches /proc.
# Holding the file open makes the old /proc use the lazy-unmount fallback.
exec 3</proc/self/mountinfo
/bin/sh /uins "$1" /bin/busybox sh /check 3<&-
mounts=$(cat <&3)
# The old root and the moved UI root each contribute one entry.
# /check already verified the six mounts under the UI root.
if [ "$(printf "%s\n" "$mounts" | wc -l)" -ne 8 ]; then
	echo "Unexpected mounts in the UI mount namespace:" >&2
	printf "%s\n" "$mounts" >&2
	exit 1
fi
OBSERVE
exec unshare -m /bin/sh /observe "$R"
SETUP
	cd "$root"
	mount -n --move . /
	exec chroot . /bin/busybox sh /setup
' sh "$scratch" "$uins"
echo "UI mount namespace passed"
