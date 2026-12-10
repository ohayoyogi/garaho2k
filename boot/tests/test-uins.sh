#!/bin/sh
# Exercise the moved root, using only temporary mounts and fake device trees.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if ! unshare -Urm true 2>/dev/null; then
	echo "SKIP: unprivileged mount namespace unavailable"
	exit 77
fi
scratch=$(mktemp -d)
trap 'rmdir "$scratch"' EXIT
unshare -Urm sh -ec '
	root=$1
	mount -t tmpfs tmpfs "$root"
	mkdir -p "$root/bin" "$root/proc"
	cp "$(command -v busybox)" "$root/bin/busybox"
	cp "$2/../initramfs/kyf31-uins" "$root/uins"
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
if /bin/busybox grep -Eq " /(data|mnt|config)(/| )" /proc/self/mountinfo; then
	exit 1
fi
for path in /proc /sys /dev /dev/pts /dev/shm /run; do
	/bin/busybox grep -Fq " $path " /proc/self/mountinfo
done
/bin/busybox unshare -Ur /bin/busybox true
CHECK
exec unshare -m /bin/sh /uins "$R" /bin/busybox sh /check
SETUP
	cd "$root"
	mount -n --move . /
	exec chroot . /bin/busybox sh /setup
' sh "$scratch" "$here"
echo "UI mount namespace passed"
