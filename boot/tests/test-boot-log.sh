#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
sed -n '/^# BEGIN boot log/,/^# END boot log/p' "$(dirname "$0")/../initramfs/init" |
	sed -E 's@/(mnt|sys|run|proc|data)/@./\1/@g; s@/mnt([" ;]|$)@./mnt\1@g' > "$t/functions"
cd "$t"
. ./functions
mkdir -p run proc sys/fs/pstore mnt
: > proc/cmdline
part() { echo fake; }
say() { echo "$*" >> messages; }
sync() { :; }
sleep() {
	if [ "$1" = 2 ] && [ "$fault" = race ]; then echo 'fake /other' >> proc/mounts; fi
}
dmesg() { echo "$trace"; }
mount() {
	[ "$2" = ext4 ] || return 0
	echo mounted >> calls
	echo "fake ./mnt" >> proc/mounts
}
umount() {
	[ "$fault" != busy ] || return 1
	sed -i '/^fake /d' proc/mounts
}
reboot() { touch rebooted; }
run_log() {
	rc=0
	(set +e; save_boot_log) || rc=$?
	[ "$rc" = "$1" ]
}
# kyf31-logs: whether the phone keeps its logs
mkdir bin
printf '#!/bin/sh\n[ "$1" = wanted ] && [ -e "%s/keep" ]\n' "$PWD" > bin/kyf31-logs
chmod +x bin/kyf31-logs
PATH=$PWD/bin:$PATH
trace= fault=
log=data/local/kyf31/bootlog/current
echo 'userdata /data ext4' > proc/mounts
# Off: nothing on /data, nothing in /cache, not even after a reset
echo previous > sys/fs/pstore/console
run_log 0
[ ! -e data ] && [ ! -e calls ]
rm sys/fs/pstore/console
touch keep
for i in 1 2 3 4 5; do run_log 0; done
[ ! -e calls ]
[ -s "$log.3" ]
[ ! -e "$log.4" ]
echo previous > sys/fs/pstore/console
run_log 0
grep -q previous mnt/pstore/last/console
rm sys/fs/pstore/console
trace='sleep-trace: cpu'
run_log 0
grep -q sleep-trace mnt/pstore/hist/001/dmesg-boot.txt
trace=
[ ! -e mnt/kyf31-mainline.log ]
: > proc/mounts
run_log 0
[ -s mnt/kyf31-mainline.log ]
echo 'userdata /data ext4' > proc/mounts
echo kyf31.logreboot > proc/cmdline
mkdir run/kyf31-cache.lock
rm calls
run_log 1
[ ! -e calls ]
grep -q 'lock busy' "$log"
rmdir run/kyf31-cache.lock
fault=busy
run_log 1
grep -q 'unmount failed' "$log"
grep -q 'unmount failed' messages
[ ! -e rebooted ]
echo 'userdata /data ext4' > proc/mounts
fault=race
run_log 1
[ ! -e rebooted ]
grep -q 'mount detected' "$log"
echo 'userdata /data ext4' > proc/mounts
fault=
run_log 0
[ -e rebooted ]
echo "boot log OK"
