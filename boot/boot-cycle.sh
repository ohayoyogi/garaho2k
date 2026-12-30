#!/bin/bash
# SPDX-License-Identifier: MIT
# Boot boot/out/boot-mainline.img (boot/mk-boot.sh) N times and report how the modem and
# the sound card came up. Logs go to boot/out/cycles/.
M=$(cd "$(dirname "$0")/.." && pwd)
SH=$M/tools/scripts/kyf31_mlsh.py
mkdir -p "$M/boot/out/cycles"
for n in $(seq 1 ${1:-5}); do
	if ping -c1 -W1 172.16.42.1 >/dev/null 2>&1; then
		$SH -t 5 'sync; (sleep 1; reboot -f) &' >/dev/null 2>&1; sleep 3
	fi
	for i in $(seq 1 30); do timeout 3 fastboot devices | grep -q fastboot && break; sleep 2; done
	timeout 20 fastboot boot $M/boot/out/boot-mainline.img >/dev/null 2>&1 || { echo "#$n fastboot boot failed"; continue; }
	for i in $(seq 1 30); do sleep 2; ping -c1 -W1 172.16.42.1 >/dev/null 2>&1 && break; done
	sleep ${WAIT:-90}
	$SH 'dmesg' > $M/boot/out/cycles/dmesg-$n.txt 2>&1
	$SH 'cat /data/local/linux/tmp/rmtfs.log' > $M/boot/out/cycles/rmtfs-$n.txt 2>&1
	$SH 'chroot /data/local/linux /usr/bin/qrtr-lookup' > $M/boot/out/cycles/qrtr-$n.txt 2>&1
	echo "#$n $($SH 'echo "up $(cut -d" " -f1 /proc/uptime)s modem=$(cat /sys/class/remoteproc/remoteproc0/state) crashes=$(dmesg | grep -c "crash detected") card=$(cat /proc/asound/card0/id 2>/dev/null || echo none) out=$(cat /run/kyf31-audio-output 2>/dev/null)"; dmesg | grep -E "fatal error received|memshare" | sed "s/^/    /"' 2>&1)"
done
