#!/bin/sh
# SPDX-License-Identifier: MIT
# The phone's side of scripts/first-install.py: runs in the installer initramfs
# (boot/mk-boot.sh with INSTALL=1), as root, over the USB telnet.
#   phone.sh model MODEL                         is this phone a MODEL? reads only
#   phone.sh check MODEL NEED_KIB NEED_INODES CACHE_KIB   reads only (mounts ro,noload)
#   phone.sh receive SHA256                      the rootfs tar on port 9100, into a new directory
#   phone.sh finish STAGE                        the small files, then the rootfs's final name
#   phone.sh cache STAGE                         /cache/extlinux, the configuration last
#   phone.sh remove                              what this installer and garaho2k added
# With FI_DRY=1 it only prints the commands of a step, on any computer: scripts/first-install.py
# shows them that way before it starts the step. docs/PHONE-INSTALL.md has the same by hand.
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
DRY=${FI_DRY:-}

say() { echo "first-install: $*"; }
fail() { rc=$1; shift; echo "first-install: $*" >&2; exit "$rc"; }
# Every command that matters goes through one of these two: what FI_DRY=1 prints is what runs.
# "line" is for redirections and pipes.
line() {
	if [ -n "$DRY" ]; then printf '[phone] %s\n' "$1"; return 0; fi
	eval "$1" && return
	set -- "$1" $?
	printf 'first-install: failed (%s): %s\n' "$2" "$1" >&2
	return "$2"
}
run() { line "$*"; }
# checks of what is on the phone: nothing to look at in a dry run
real() { [ -z "$DRY" ]; }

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
used=' '
cleanup() {
	rc=$?
	trap - EXIT
	trap '' HUP INT TERM
	run sync
	for m in $DATA $CACHE; do
		if real; then
			awk -v m=$m '$2 == m { f = 1 } END { exit !f }' "$MOUNTS" || continue
		else
			case $used in *" $m "*) ;; *) continue ;; esac
		fi
		run umount $m || { echo "first-install: $m is still mounted: DO NOT REBOOT" >&2; rc=17; }
	done
	[ -z "$locked" ] || rmdir "$LOCK"
	exit $rc
}
start() {
	real || { trap cleanup EXIT; run mkdir -p $DATA $CACHE; return; }
	[ -e "$ddev" ] && [ -e "$cdev" ] || fail 10 "userdata or cache partition not found"
	mkdir "$LOCK" 2>/dev/null || fail 10 "another job uses /cache ($LOCK)"
	locked=1
	trap cleanup EXIT
	trap 'exit 15' HUP INT TERM
	if mounted "$ddev" || mounted "$cdev"; then
		fail 10 "userdata or cache is mounted: start the installer image (boot-install), not the usual one"
	fi
	run mkdir -p $DATA $CACHE
}
# "rw" also replays the journal that Android left
mount_data() {
	used="$used$DATA "
	case $1 in
	ro) run "$MOUNT" -t ext4 -o ro,noload "$ddev" $DATA ;;
	rw) run "$MOUNT" -t ext4 -o noatime "$ddev" $DATA ;;
	esac
}
mount_cache() {
	used="$used$CACHE "
	case $1 in
	ro) run "$MOUNT" -t ext4 -o ro,noload "$cdev" $CACHE ;;
	rw) run "$MOUNT" -t ext4 "$cdev" $CACHE ;;
	esac
}
kib_free() { df -Pk "$1" | awk 'NR == 2 { print $4 }'; }
inodes_free() { df -Pi "$1" | awk 'NR == 2 { print $4 }'; }

is_model() {
	line "tr '\\000' '\\n' < $COMPATIBLE | grep -x kyocera,$1" || fail 10 "this phone is not a $1"
}

case ${1:-} in
model) is_model "${2:?}" ;;
check)
	[ $# = 5 ] || fail 10 "usage: check MODEL NEED_KIB NEED_INODES CACHE_KIB"
	is_model "$2"
	start
	mount_data ro || fail 10 "userdata is not a readable ext4 (encrypted?): nothing was changed"
	mount_cache ro || fail 10 "cache is not a readable ext4: nothing was changed"
	real || { run df -Pk $DATA $CACHE; run ls $DATA/local $CACHE; exit 0; }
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
	run mkdir -p $DATA/local
	run rm -rf $d /run/fi-pipe /run/fi-sum
	run mkdir $d && run mkfifo /run/fi-pipe || fail 15 "cannot create $d"
	line 'sha256sum < /run/fi-pipe > /run/fi-sum &'
	sum=${!:-}
	# tar may stop before the archive's padding: read the rest, for the checksum
	line "nc -l -p ${FI_PORT:-9100} < /dev/null | tee /run/fi-pipe | { tar -xpf - -C $d; rc=\$?; cat > /dev/null; exit \$rc; }"
	rc=$?
	real || { line "cat /run/fi-sum    # has to be $2"; exit 0; }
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
	line "(cd $stage && sha256sum -c SUMS)" || fail 15 "a file arrived damaged"
	start
	mount_data rw || fail 15 "cannot mount userdata"
	d=$DATA/local/trixie.installing
	! real || { [ -d $d ] && [ ! -e $DATA/local/trixie ]; } || fail 15 "no unpacked rootfs"
	set -e
	run mkdir -p -m 700 $d/root/.ssh
	run cp $stage/authorized_keys $d/root/.ssh/authorized_keys
	run chmod 600 $d/root/.ssh/authorized_keys
	run chown -R 0:0 $d/root/.ssh
	line "tr -d '-' < /proc/sys/kernel/random/uuid > $d/etc/machine-id"
	run chmod 444 $d/etc/machine-id
	run mkdir -p $DATA/local/kyf31
	run cp $stage/kyf31-subdisplay $DATA/local/kyf31/kyf31-subdisplay
	run chmod 755 $DATA/local/kyf31/kyf31-subdisplay
	run sync
	run mv $d $DATA/local/trixie
	run sync
	set +e
	! real || say "rootfs in place"
	;;
cache)
	stage=$2
	line "(cd $stage && sha256sum -c SUMS)" || fail 15 "a file arrived damaged"
	start
	mount_cache rw || fail 15 "cannot mount cache"
	[ ! -L $CACHE/extlinux ] && [ ! -e $CACHE/extlinux/extlinux.conf ] ||
		fail 11 "/cache/extlinux/extlinux.conf exists"
	set -e
	run mkdir -p $CACHE/extlinux $stage/x
	run tar -xzf $stage/payload.tar.gz -C $stage/x
	line "(cd $stage/x && sha256sum -c SHA256SUMS)"
	line "for f in $stage/x/extlinux/*; do case \$f in */extlinux.conf) ;; *) cp \$f $CACHE/extlinux/ || exit 15 ;; esac; done"
	run cp $stage/x/extlinux/extlinux.conf $CACHE/extlinux/extlinux.conf.new
	run sync
	line "(cd $CACHE && sed 's|extlinux/extlinux.conf\$|&.new|' $stage/x/SHA256SUMS | sha256sum -c)"
	run mv $CACHE/extlinux/extlinux.conf.new $CACHE/extlinux/extlinux.conf
	run sync
	run umount $CACHE
	used=' '
	set +e
	real || { line "dd if=$cdev bs=1 skip=1120 count=1 | hexdump -v -e '1/1 \"%d\"'    # bit 4 has to be clear"; exit 0; }
	! needs_recovery "$cdev" || fail 17 "cache was not unmounted cleanly: DO NOT REBOOT"
	say "cache in place"
	;;
remove)
	start
	mount_data rw || fail 15 "cannot mount userdata"
	mount_cache rw || fail 15 "cannot mount cache"
	# Names in full: nothing else on these partitions is ours.
	run rm -rf $CACHE/extlinux $CACHE/extlinux.prev $CACHE/.kyf31-update $CACHE/pstore $CACHE/kyf31-mainline.log &&
		run rm -rf $DATA/local/trixie $DATA/local/trixie.installing $DATA/local/kyf31 ||
		fail 15 "removal failed; run it again"
	real || exit 0
	sync
	say "garaho2k removed from userdata and cache"
	# copies that updates by hand left: a person decides about those
	for f in $DATA/local/* $CACHE/extlinux*; do
		[ ! -e "$f" ] || say "still there: ${f#/run/fi-}"
	done
	;;
*) fail 10 "usage: model | check | receive | finish | cache | remove" ;;
esac
