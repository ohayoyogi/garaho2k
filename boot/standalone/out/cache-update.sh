#!/bin/sh
# SPDX-License-Identifier: MIT
# Trusted mk-cache-payload archive. Exit stages documented in BUILD-AND-DEPLOY 3-3.
set -u
mnt=${CACHE_MNT:-/run/kc}
dev=${CACHE_DEV:-}
lock=${CACHE_LOCK:-/run/kyf31-cache.lock}
mounts=${CACHE_MOUNTS:-/proc/mounts}
compatible=${CACHE_COMPATIBLE:-/proc/device-tree/compatible}
ext=$mnt/extlinux
conf=$ext/extlinux.conf
prev=$conf.prev
stage=$mnt/.kyf31-update
mode=${1:-}
fail() { echo "cache-update: $2" >&2; exit "$1"; }
clear_mounts() {
	awk -v d="$dev" -v m="$mnt" '$1==d || $2==m {busy=1} END {exit busy+0}' "$mounts"
}
finish() {
	rc=$?
	trap - EXIT
	trap '' HUP INT TERM
	if [ "$mounted" = yes ]; then
		if [ "$mode" != status ]; then rm -rf "$stage" || rc=16; fi
		sync || rc=16
		if ! umount "$mnt" || ! clear_mounts; then
			echo "cache-update: unmount failed or cache still mounted; DO NOT REBOOT" >&2
			rc=17
		fi
	fi
	rmdir "$lock" || { [ "$rc" != 0 ] || rc=16; }
	if [ "$rc" = 0 ]; then echo "$mode complete; unmounted"
	else echo "cache-update: failed ($rc)" >&2; fi
	exit "$rc"
}
# Only accept one simple mainline stanza with bare names.
refs() {
	awk '
	$1=="linux"  {k=$2; a++; if(NF!=2) bad=1}
	$1=="initrd" {i=$2; b++; if(NF!=2) bad=1}
	$1=="fdt"    {d=$2; c++; if(NF!=2) bad=1}
	$1=="label"  {l++; if($2!="mainline") bad=1}
	$1=="default"{t++; if($2!="mainline") bad=1}
	END {
		if (bad || l!=1 || t!=1 || a!=1 || b!=1 || c!=1 ||
		    k !~ /^zImage-dtb([.][a-f0-9]+)?$/ ||
		    i !~ /^initramfs([.][a-f0-9]+)?[.]cpio[.]gz$/ ||
		    d !~ /^kyf3[19]([.][a-f0-9]+)?[.]dtb$/) exit 1
		print k, i, d
	}' "$1"
}
regular() { [ -f "$1" ] && [ -s "$1" ] && [ ! -L "$1" ]; }
check_conf() {
	regular "$1" && names=$(refs "$1") || return 1
	for name in $names; do regular "$ext/$name" || return 1; done
	echo "$names"
}
# The DTB named by a configuration has to be for the phone this runs on. The device tree
# tells, not the current configuration: that one may be the mistake to repair.
this_phone() {
	names=$(refs "$1") || return 1
	model=${names##* }
	model=${model%%.*}
	tr '\000' '\n' < "$compatible" | grep -qx "kyocera,$model" && return 0
	echo "cache-update: $1 is for $model, not for this phone" >&2
	return 1
}
prepare() {
	rm -rf "$stage" || return 1
	space=$(df -Pk "$mnt" | awk 'NR==2 {print $4}')
	# Both GNU and BusyBox tar list the unpacked byte count in field 3.
	listing=$(LC_ALL=C tar tvzf "$archive") || fail 14 "cannot list payload"
	case $space in ''|*[!0-9]*) return 1;; esac
	printf '%s\n' "$listing" | awk -v available="$space" '
		$3 !~ /^[0-9]+$/ {bad=1}
		{need += int(($3+1023)/1024)}
		END {exit (bad || need+256 > available)}' || return 1
	mkdir -p "$stage/extlinux"
}
verify() (
	cd "$stage" || exit 1
	# Extract only named streams. No archive links or paths are installed.
	for path in SHA256SUMS extlinux/extlinux.conf; do
		tar xOzf "$archive" "$path" > "$path" && regular "$path" || exit 1
	done
	files=$(refs extlinux/extlinux.conf) || exit 1
	case "$files" in
		'zImage-dtb initramfs.cpio.gz kyf31.dtb'|'zImage-dtb initramfs.cpio.gz kyf39.dtb') ;;
		*) exit 1;;
	esac
	for f in extlinux.conf $files; do
		awk -v name="extlinux/$f" 'NF==2 && $2==name {found++}
			END {exit found!=1}' SHA256SUMS || exit 1
	done
	[ "$(wc -l < SHA256SUMS)" -eq 4 ] || exit 1
	tar xzf "$archive" extlinux/zImage-dtb extlinux/initramfs.cpio.gz "extlinux/${files##* }" || exit 1
	for f in $files; do regular "extlinux/$f" || exit 1; done
	sha256sum -c SHA256SUMS
)
publish() {
	src=$stage/extlinux
	files=$(refs "$src/extlinux.conf") || return 1
	sync || return 1
	for f in $files; do
		base=${f%%.*}
		dest=$ext/$base.$id${f#"$base"}
		if [ -e "$dest" ] || [ -L "$dest" ]; then
			regular "$dest" && cmp "$src/$f" "$dest" || return 1
		else
			mv "$src/$f" "$dest" || return 1
		fi
	done
	awk -v id="$id" '
	$1=="linux" {$2=$2 "." id; print " " $0; next}
	$1=="initrd" || $1=="fdt" {sub(/[.]/,"." id ".", $2); print " " $0; next}
	{print}' "$src/extlinux.conf" > "$stage/next"
}
prune() {
	for path in "$ext"/zImage-dtb* "$ext"/initramfs*.cpio.gz "$ext"/kyf3[19]*.dtb; do
		name=${path##*/}
		case " $current $next " in *" $name "*) continue;; esac
		echo "$name" | grep -Eq '^(zImage-dtb|initramfs\.cpio\.gz|kyf3[19]\.dtb|zImage-dtb\.[0-9a-f]{16}|initramfs\.[0-9a-f]{16}\.cpio\.gz|kyf3[19]\.[0-9a-f]{16}\.dtb)$' || continue
		rm -f "$path" || return 1
	done
}

case $mode in
	update)
		archive=${2:-payload.tar.gz}
		case $archive in /*) ;; *) archive=$PWD/$archive;; esac
		sum=$(sha256sum < "$archive") || fail 10 "cannot read payload"
		[ "${sum%% *}" = "${3:-}" ] || fail 10 "payload checksum mismatch"
		id=$(printf '%.16s' "$sum");;
	status|rollback) ;;
	*) fail 2 "usage: cache-update.sh update FILE SHA256 | rollback | status";;
esac
mounted=no
mkdir "$lock" || fail 11 "cache lock busy"
trap finish EXIT
trap 'exit 18' HUP INT TERM
[ ! -e /run/bananui-shutdown ] || fail 11 "shutdown pending"
if [ -z "$dev" ]; then
	for d in /sys/class/block/*; do
		grep -q '^PARTNAME=cache$' "$d/uevent" && dev=/dev/${d##*/}
	done
fi
[ -n "$dev" ] || fail 12 "cache device missing"
clear_mounts || fail 12 "already mounted or mount table unavailable; DO NOT REBOOT"
mkdir -p "$mnt" || fail 12 "mount point"
trap '' HUP INT TERM
if [ "$mode" = status ]; then
	mount -t ext4 -o ro "$dev" "$mnt"
else
	mount -t ext4 "$dev" "$mnt"
fi || fail 12 "mount failed"
mounted=yes
trap 'exit 18' HUP INT TERM
[ ! -L "$ext" ] || fail 14 "invalid extlinux directory"
current=$(check_conf "$conf") || fail 14 "invalid current generation"
echo "current: $current"
case $mode in
	status)
		if [ -e "$prev" ] || [ -L "$prev" ]; then
			old=$(check_conf "$prev") || fail 14 "invalid previous generation"
			echo "previous: $old"
		else echo "previous: none"; fi
		exit 0;;
	rollback)
		check_conf "$prev" >/dev/null || fail 14 "invalid previous generation"
		this_phone "$prev" || fail 14 "wrong or unknown phone"
		rm -rf "$stage" && mkdir "$stage" && cp "$prev" "$stage/next" || fail 15 "stage rollback";;
	update)
		prepare || fail 13 "insufficient space or staging failed"
		verify || fail 14 "payload verification failed"
		this_phone "$stage/extlinux/extlinux.conf" || fail 14 "wrong or unknown phone"
		publish || fail 15 "generation write failed";;
esac
next=$(check_conf "$stage/next") || fail 15 "incomplete generation"
if [ "$current" = "$next" ]; then
	cmp "$conf" "$stage/next" || fail 15 "generation conflict"
	# A previous run may have stopped after the rename but before pruning.
	if [ -e "$prev" ] || [ -L "$prev" ]; then
		next=$(check_conf "$prev") || fail 14 "invalid previous generation"
		prune || fail 16 "cleanup failed"
	fi
	exit 0
fi
# Same filesystem throughout. The active name is replaced only once.
[ ! -d "$prev" ] && sync && cp "$conf" "$stage/previous" && sync &&
	mv "$stage/previous" "$prev" && sync &&
	mv "$stage/next" "$conf" && sync || fail 15 "configuration switch failed; check status"
echo "selected: $next"
prune || fail 16 "cleanup failed"
