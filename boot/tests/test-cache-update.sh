#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
script=$(cd "$(dirname "$0")/../standalone/out" && pwd)/cache-update.sh
runner=sh
case $(readlink /proc/$$/exe) in *busybox) runner='busybox ash';; esac
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
cd "$t"
export CACHE_MNT=$t/cache CACHE_DEV=/dev/fake CACHE_MOUNTS=$t/mounts CACHE_LOCK=$t/lock
export CACHE_COMPATIBLE=$t/compatible
printf 'kyocera,kyf31\0qcom,msm8909\0' > compatible
export PATH=$t/bin:$PATH
mkdir bin cache cache/pstore extlinux
touch cache/pstore/last cache/kyf31-mainline.log mounts
cat > bin/fake <<'EOF'
#!/bin/sh
case ${0##*/} in
mount) [ "$fault" != mount ] || exit 1
	echo "$*" > mount.args
	echo "$CACHE_DEV $CACHE_MNT ext4 rw" > "$CACHE_MOUNTS";;
umount) [ "$fault" != umount ] || exit 1
	[ "$fault" = lingering ] || : > "$CACHE_MOUNTS";;
sync) :;;
df) echo header; echo "device 1 1 ${space:-99999}";;
cp) if [ "$fault" = cp ]; then echo partial > "$2"; exit 1; fi
	exec /bin/cp "$@";;
mv) /bin/mv "$@" || exit 1
	echo moved >> moves
	if [ "$fault" = "stop$(wc -l < moves)" ]; then kill -9 "$PPID"; fi;;
esac
EOF
chmod +x bin/fake
cat > runner <<'EOF'
mount() { "$PWD/bin/mount" "$@"; }
umount() { "$PWD/bin/umount" "$@"; }
sync() { "$PWD/bin/sync"; }
df() { "$PWD/bin/df" "$@"; }
cp() { "$PWD/bin/cp" "$@"; }
mv() { "$PWD/bin/mv" "$@"; }
tar() {
	if [ "$fault" = extract ] && [ "$1" = xzf ]; then
		echo partial > extlinux/zImage-dtb
		echo "partial extraction" >&2
		return 1
	fi
	command tar "$@"
}
file=$1; shift
. "$file"
EOF
for f in mount umount sync df cp mv; do ln -s fake bin/$f; done
export fault= space=
payload() {
	for f in zImage-dtb initramfs.cpio.gz kyf31.dtb; do echo "$1-$f" > "extlinux/$f"; done
	printf 'default mainline\nlabel mainline\n linux zImage-dtb\n initrd initramfs.cpio.gz\n fdt kyf31.dtb\n append test\n' > extlinux/extlinux.conf
	sha256sum extlinux/* > SHA256SUMS
}
pack() {
	tar czf payload extlinux SHA256SUMS
	sum=$(sha256sum < payload)
	sum=${sum%% *}
}
check() {
	conf=cache/extlinux/extlinux.conf${2:-}
	[ "$(awk '/^ (linux|initrd|fdt) / {n++} END {print n}' "$conf")" = 3 ]
	for pair in linux:zImage-dtb initrd:initramfs.cpio.gz fdt:kyf31.dtb; do
		name=$(awk -v key="${pair%:*}" '$1==key {print $2}' "$conf")
		expected=$(echo "$1-${pair#*:}" | sha256sum)
		[ "$expected" = "$(sha256sum < "cache/extlinux/$name")" ]
	done
}
run() {
	want=$1; shift
	rm -f mount.args
	: > moves
	rc=0
	$runner runner "$script" "$@" > log 2>&1 || rc=$?
	[ "$rc" = "$want" ] || { cat log; echo "wanted $want got $rc ($fault)"; exit 1; }
	if [ "$rc" = 0 ]; then
		case $1 in
			status) grep -q ' -o ro ' mount.args;;
			*) ! grep -q ' -o ro ' mount.args || exit 1;;
		esac
	fi
	if [ "$rc" != 137 ] && [ "$rc" != 11 ]; then [ ! -d lock ]; fi
}
update() { run "$1" update payload "$sum"; }
payload base
cp -r extlinux cache/
payload one
pack
run 10 update payload bad
mkdir lock
run 11 update payload "$sum"
check base
rmdir lock
check base
echo '/dev/fake /elsewhere ext4 rw' > mounts
update 12
grep -q elsewhere mounts
: > mounts
fault=mount; update 12; check base
fault=; space=0; update 13; check base; space=
# The compressed archive fits, but its expanded kernel alone needs 512 KiB.
dd if=/dev/zero of=extlinux/zImage-dtb bs=1024 count=512 2>/dev/null
sha256sum extlinux/* > SHA256SUMS
pack
[ "$(wc -c < payload)" -lt 65536 ]
space=320; update 13; check base; space=
payload one
echo broken > extlinux/kyf31.dtb
pack; update 14; check base
rm extlinux/kyf31.dtb
pack; update 14; check base
payload one
sed -i '/ fdt/d' extlinux/extlinux.conf
sha256sum extlinux/* > SHA256SUMS
pack; update 14; check base
payload one; pack
fault=extract; update 14; check base
grep -q 'partial extraction' log
[ ! -e cache/.kyf31-update ]
[ ! -s mounts ]
fault=
cp -r cache initial
fault=cp; update 15; check base
retry_update() {
	[ -d lock ]
	[ -d cache/.kyf31-update ]
	grep -q "$CACHE_DEV" mounts
	# Simulate manually unmounting after SIGKILL before clearing the stale lock.
	fault=
	bin/umount "$CACHE_MNT"
	rmdir lock
	update 0
	[ ! -e cache/.kyf31-update ]
	[ "$(ls cache/extlinux | wc -l)" = 8 ]
}
for n in 1 2 3 4 5; do
	rm -rf cache lock
	/bin/cp -r initial cache
	: > mounts
	fault=stop$n; update 137
	if [ "$n" = 5 ]; then check one; else check base; fi
	retry_update
	check one; check base .prev
done
for fault in umount lingering; do
	run 17 status
	grep -q 'DO NOT REBOOT' log
	: > mounts
done
rm -rf cache
cp -r initial cache
fault=
update 0; check one; check base .prev
payload two; pack
cp -r cache before_two
# Stop after selecting the new config but before pruning the oldest generation.
fault=stop5; update 137
check two; check one .prev
retry_update
check two; check one .prev
rm -rf cache
cp -r before_two cache
update 0; check two; check one .prev
update 0; check one .prev
[ "$(ls cache/extlinux | wc -l)" = 8 ]
[ -f cache/pstore/last ] && [ -f cache/kyf31-mainline.log ] || exit 1
run 0 status
run 0 rollback; check one; check two .prev
rm "cache/extlinux/$(awk '$1=="linux"{print $2}' cache/extlinux/extlinux.conf.prev)"
run 14 rollback; check one
# The other phone's files, or a phone that cannot be told: nothing changes.
before=$(cd cache && find . -type f -exec sha256sum {} + | sort)
unchanged() { [ "$before" = "$(cd cache && find . -type f -exec sha256sum {} + | sort)" ]; }
payload three; pack
for model in 'kyocera,kyf39\0qcom,msm8909\0' 'kyocera,kyf310\0' ''; do
	printf "$model" > compatible
	update 14; grep -q 'not for this phone' log; unchanged; [ ! -s mounts ]
done
rm compatible
update 14; unchanged; [ ! -s mounts ]
# A phone with the other one's files takes its own again, but does not go back to them.
printf 'kyocera,kyf39\0qcom,msm8909\0' > compatible
mv extlinux/kyf31.dtb extlinux/kyf39.dtb
sed -i 's/kyf31/kyf39/' extlinux/extlinux.conf
sha256sum extlinux/* > SHA256SUMS
pack; update 0
grep -q '^ fdt kyf39[.]' cache/extlinux/extlinux.conf
grep -q '^ fdt kyf31[.]' cache/extlinux/extlinux.conf.prev
before=$(cd cache && find . -type f -exec sha256sum {} + | sort)
run 14 rollback; grep -q 'not for this phone' log; unchanged; [ ! -s mounts ]
run 0 status
echo "cache update OK ($runner)"
