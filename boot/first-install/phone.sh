#!/bin/sh
# SPDX-License-Identifier: MIT
# The phone's side of scripts/first-install.py: runs in the installer initramfs
# (boot/mk-boot.sh with INSTALL=1), as root, over the USB telnet.
#   phone.sh check MODEL NEED_KIB NEED_INODES CACHE_KIB   reads only (mounts ro,noload)
#   phone.sh receive SHA256                      the rootfs tar on port 9100, into a new directory
#   phone.sh finish STAGE                        the small files, then the rootfs's final name
#   phone.sh cache STAGE                         /cache/extlinux, the configuration last
#   phone.sh remove                              what this installer and garaho2k added
# Never formats and never replaces an installation: only "remove" deletes one.
# Exit: 0 done; 10 this phone cannot take it (nothing written); 11 already installed;
# 15 a step failed; 17 still mounted: do not reboot.
set -u
DATA=/run/fi-data
CACHE=/run/fi-cache
MOUNTS=${FI_MOUNTS:-/proc/mounts}
COMPATIBLE=${FI_COMPATIBLE:-/proc/device-tree/compatible}
MOUNT=${FI_MOUNT:-mount}
LOCK=${FI_LOCK:-/run/kyf31-cache.lock}

say() { echo "first-install: $*"; }
fail() { rc=$1; shift; echo "first-install: $*" >&2; exit "$rc"; }

part() {
	for b in /sys/class/block/*; do
		grep -q "^PARTNAME=$1\$" "$b/uevent" 2>/dev/null && { echo "/dev/${b##*/}"; return; }
	done
}
ddev=${FI_DATA_DEV:-$(part userdata)}
cdev=${FI_CACHE_DEV:-$(part cache)}

mounted() { awk -v d="$1" '$1 == d { f = 1 } END { exit !f }' "$MOUNTS"; }
# ext4 leaves this flag set until a clean unmount, and lk2nd does not read such a /cache
needs_recovery() {
	f=$(dd if="$1" bs=1 skip=1120 count=1 2>/dev/null | hexdump -v -e '1/1 "%d"')
	[ $((${f:-4} & 4)) != 0 ]
}

locked=
cleanup() {
	rc=$?
	trap - EXIT
	trap '' HUP INT TERM
	sync
	for m in $DATA $CACHE; do
		awk -v m=$m '$2 == m { f = 1 } END { exit !f }' "$MOUNTS" || continue
		umount $m || { echo "first-install: $m is still mounted: DO NOT REBOOT" >&2; rc=17; }
	done
	[ -z "$locked" ] || rmdir "$LOCK"
	exit $rc
}
start() {
	[ -e "$ddev" ] && [ -e "$cdev" ] || fail 10 "userdata or cache partition not found"
	mkdir "$LOCK" 2>/dev/null || fail 10 "another job uses /cache ($LOCK)"
	locked=1
	trap cleanup EXIT
	trap 'exit 15' HUP INT TERM
	if mounted "$ddev" || mounted "$cdev"; then
		fail 10 "userdata or cache is mounted: start the installer image (boot-install), not the usual one"
	fi
	mkdir -p $DATA $CACHE
}
# "rw" also replays the journal that Android left
mount_data() {
	case $1 in
	ro) $MOUNT -t ext4 -o ro,noload "$ddev" $DATA ;;
	rw) $MOUNT -t ext4 -o noatime "$ddev" $DATA ;;
	esac 2>/dev/null
}
mount_cache() {
	case $1 in
	ro) $MOUNT -t ext4 -o ro,noload "$cdev" $CACHE ;;
	rw) $MOUNT -t ext4 "$cdev" $CACHE ;;
	esac 2>/dev/null
}
kib_free() { df -Pk "$1" | awk 'NR == 2 { print $4 }'; }
inodes_free() { df -Pi "$1" | awk 'NR == 2 { print $4 }'; }

case ${1:-} in
check)
	[ $# = 5 ] || fail 10 "usage: check MODEL NEED_KIB NEED_INODES CACHE_KIB"
	tr '\000' '\n' < "$COMPATIBLE" | grep -qx "kyocera,$2" || fail 10 "this phone is not a $2"
	start
	mount_data ro || fail 10 "userdata is not a readable ext4 (encrypted?): nothing was changed"
	mount_cache ro || fail 10 "cache is not a readable ext4: nothing was changed"
	say "userdata: $(kib_free $DATA) KiB free, $3 needed; cache: $(kib_free $CACHE) KiB free, $5 needed"
	[ ! -e $DATA/local/trixie ] && [ ! -L $DATA/local/trixie ] ||
		fail 11 "/data/local/trixie exists: garaho2k is installed already"
	[ ! -e $CACHE/extlinux/extlinux.conf ] ||
		fail 11 "/cache/extlinux/extlinux.conf exists: update with install-cache.sh instead"
	left=0
	if [ -d $DATA/local/trixie.installing ]; then
		left=$(du -sk $DATA/local/trixie.installing | cut -f1)
		say "an unfinished installation ($left KiB) will be replaced"
	fi
	[ $(($(kib_free $DATA) + left)) -ge "$3" ] || fail 10 "not enough space on userdata: nothing was changed"
	i=$(inodes_free $DATA)
	[ -z "$i" ] || [ "$i" -ge "$4" ] || [ "$left" != 0 ] ||
		fail 10 "not enough inodes on userdata: nothing was changed"
	[ "$(kib_free $CACHE)" -ge "$5" ] || fail 10 "not enough space on cache: nothing was changed"
	say "check passed"
	;;
receive)
	start
	mount_data rw || fail 15 "cannot mount userdata"
	d=$DATA/local/trixie.installing
	[ ! -e $DATA/local/trixie ] && [ ! -L $DATA/local/trixie ] || fail 11 "/data/local/trixie exists"
	mkdir -p $DATA/local
	rm -rf $d /run/fi-pipe /run/fi-sum
	mkdir $d && mkfifo /run/fi-pipe || fail 15 "cannot create $d"
	sha256sum < /run/fi-pipe > /run/fi-sum &
	sum=$!
	# tar may stop before the archive's padding: read the rest, for the checksum
	nc -l -p "${FI_PORT:-9100}" < /dev/null | tee /run/fi-pipe |
		{ tar -xpf - -C $d; rc=$?; cat > /dev/null; exit $rc; }
	rc=$?
	wait $sum
	read -r got rest < /run/fi-sum
	rm -f /run/fi-pipe
	[ "$got" = "$2" ] || fail 15 "the rootfs arrived damaged or not completely: run the installation again"
	[ $rc = 0 ] || fail 15 "tar failed ($rc)"
	sync || fail 15 "sync failed"
	say "rootfs unpacked"
	;;
finish)
	stage=$2
	(cd "$stage" && sha256sum -c SUMS) || fail 15 "a file arrived damaged"
	start
	mount_data rw || fail 15 "cannot mount userdata"
	d=$DATA/local/trixie.installing
	[ -d $d ] && [ ! -e $DATA/local/trixie ] || fail 15 "no unpacked rootfs"
	set -e
	mkdir -p -m 700 $d/root/.ssh
	cp "$stage/authorized_keys" $d/root/.ssh/authorized_keys
	chmod 600 $d/root/.ssh/authorized_keys
	chown -R 0:0 $d/root/.ssh
	tr -d '-' < /proc/sys/kernel/random/uuid > $d/etc/machine-id
	chmod 444 $d/etc/machine-id
	mkdir -p $DATA/local/kyf31
	cp "$stage/kyf31-subdisplay" $DATA/local/kyf31/kyf31-subdisplay
	chmod 755 $DATA/local/kyf31/kyf31-subdisplay
	sync
	mv $d $DATA/local/trixie
	sync
	set +e
	say "rootfs in place"
	;;
cache)
	stage=$2
	(cd "$stage" && sha256sum -c SUMS) || fail 15 "a file arrived damaged"
	start
	mount_cache rw || fail 15 "cannot mount cache"
	[ ! -L $CACHE/extlinux ] && [ ! -e $CACHE/extlinux/extlinux.conf ] ||
		fail 11 "/cache/extlinux/extlinux.conf exists"
	set -e
	mkdir -p $CACHE/extlinux
	mkdir "$stage/x"
	tar -xzf "$stage/payload.tar.gz" -C "$stage/x"
	(cd "$stage/x" && sha256sum -c SHA256SUMS)
	for f in "$stage"/x/extlinux/*; do
		[ "${f##*/}" = extlinux.conf ] || cp "$f" $CACHE/extlinux/
	done
	cp "$stage/x/extlinux/extlinux.conf" $CACHE/extlinux/extlinux.conf.new
	sync
	(cd $CACHE && sed 's|extlinux/extlinux.conf$|extlinux/extlinux.conf.new|' "$stage/x/SHA256SUMS" | sha256sum -c)
	mv $CACHE/extlinux/extlinux.conf.new $CACHE/extlinux/extlinux.conf
	sync
	umount $CACHE
	set +e
	! needs_recovery "$cdev" || fail 17 "cache was not unmounted cleanly: DO NOT REBOOT"
	say "cache in place"
	;;
remove)
	start
	mount_data rw || fail 15 "cannot mount userdata"
	mount_cache rw || fail 15 "cannot mount cache"
	# Names in full: nothing else on these partitions is ours.
	rm -rf $CACHE/extlinux $CACHE/extlinux.prev $CACHE/.kyf31-update $CACHE/pstore $CACHE/kyf31-mainline.log &&
		rm -rf $DATA/local/trixie $DATA/local/trixie.installing $DATA/local/kyf31 ||
		fail 15 "removal failed; run it again"
	sync
	say "garaho2k removed from userdata and cache"
	# copies that updates by hand left: a person decides about those
	for f in $DATA/local/* $CACHE/extlinux*; do
		[ ! -e "$f" ] || say "still there: ${f#/run/fi-}"
	done
	;;
*) fail 10 "usage: check | receive | finish | cache | remove" ;;
esac
