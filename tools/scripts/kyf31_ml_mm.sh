#!/bin/bash
# SPDX-License-Identifier: MIT
# Run micromidp-linuxdev on the KYF31 under mainline Linux, inside the Debian armhf chroot
# at /data/local/linux (the same one kyf31_mm.sh uses from TWRP). Talks to the phone over
# the initramfs's telnet (kyf31_mlsh.py); the console is taken off the screen meanwhile.
#
# Usage: [MM_DISPLAY=SPEC] kyf31_ml_mm.sh start [micromidp args...]   e.g. start planetjump.jar
#        kyf31_ml_mm.sh stop
#        kyf31_ml_mm.sh log
#        kyf31_ml_mm.sh shot OUT.png
set -eu
D=$(dirname "$0")
SH=$D/kyf31_mlsh.py
R=/data/local/linux

# userdata is mounted on /data by hand for now: the initramfs does not mount it.
mount_data='grep -q " /data " /proc/mounts || { mkdir -p /data; for b in /sys/class/block/*; do grep -q "^PARTNAME=userdata$" $b/uevent && mount -t ext4 -o noatime /dev/${b##*/} /data; done; }'

case "${1:-}" in
start)
	shift
	args=$(printf ' %q' "$@")
	$SH "$mount_data"
	$SH --push "$D/kyf31_ml_launcher.sh" $R/opt/kyf31_ml_launcher.sh
	$SH "
R=$R
for d in proc sys dev; do grep -q \" \$R/\$d \" /proc/mounts || mount -o bind /\$d \$R/\$d; done
mkdir -p \$R/data/micromidp \$R/tmp/micromidp
MM_DISPLAY='${MM_DISPLAY:-}' setsid sh \$R/opt/kyf31_ml_launcher.sh$args </dev/null >/dev/null 2>&1 &
sleep 1
echo started
"
	;;
stop)
	$SH "
R=$R
p=\$(pidof micromidp-linuxdev); [ -n \"\$p\" ] && kill \$p; sleep 1
for d in dev sys proc; do grep -q \" \$R/\$d \" /proc/mounts && umount \$R/\$d; done
echo stopped
"
	;;
log)
	$SH "cat $R/tmp/micromidp.out"
	;;
shot)
	"$D/kyf31_mlshot.py" "$2"
	;;
*)
	sed -n 2,11p "$0"; exit 2 ;;
esac
