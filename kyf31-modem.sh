#!/bin/sh
# Start the KYF31's modem and WCNSS under mainline Linux (the bring-up initramfs, busybox sh).
# init runs it at boot unless the kernel command line has kyf31.nomodem.
# The modem firmware also provides the QDSP6 audio services, so this is what brings up sound.
#
#   - the modem partition (FAT, firmware in image/) is mounted read-only on /firmware
#   - rmtfs serves the modem's EFS from files, not from the modemst1/modemst2/fsg/fsc
#     partitions: they are copied once into $EFS and the partitions are never written
#   - rmtfs and tqftpserv run from the system rootfs on /data (kyf31-sysroot); tqftpserv
#     hands the modem its configuration from the firmware partition (without it, the
#     modem's start-up stalls and its watchdog restarts it)
L=/data/local/linux
EFS=/var/lib/modem-efs        # inside the chroot

say() { echo "kyf31-modem: $*"; echo "kyf31-modem: $*" > /dev/kmsg; }
part() {
	for b in /sys/class/block/*; do
		grep -q "^PARTNAME=$1\$" $b/uevent && echo /dev/${b##*/}
	done
}

grep -q " /data " /proc/mounts || { mkdir -p /data; mount -t ext4 -o noatime $(part userdata) /data; }
mkdir -p /firmware
grep -q " /firmware " /proc/mounts || mount -t vfat -o ro $(part modem) /firmware
R=$(kyf31-sysroot)
for d in proc sys dev; do
	grep -q " $R/$d " /proc/mounts || mount -o bind /$d $R/$d
done
# tqftpserv serves the modem's /readonly/firmware/image/ (its configuration, mcfg) from
# /lib/firmware, and /readwrite/ from /tmp/tqftpserv
mkdir -p $R/lib/firmware $R/tmp/tqftpserv
grep -q " $R/lib/firmware " /proc/mounts || mount -o bind,ro /firmware/image $R/lib/firmware
# trixie's tqftpserv (1.1) also looks in the kernel's firmware search path (/run/fw, set
# below, whose links point into /firmware): give the chroot both
if [ $R != $L ]; then
	mkdir -p $R/firmware $R/run/fw
	grep -q " $R/firmware " /proc/mounts || mount -o bind,ro /firmware $R/firmware
fi

mkdir -p $R$EFS
# Moving from the Debian 12 chroot: take its EFS (the modem's state since then) along,
# before rmtfs runs, rather than starting again from the partitions.
if [ $R != $L ] && [ ! -s $R$EFS/modem_fs1 ] && [ -s $L$EFS/modem_fs1 ]; then
	mkdir -p $R$EFS/.new.$$ && cp -a $L$EFS/modem_fs* $R$EFS/.new.$$/
	ok=1
	for f in modem_fs1 modem_fs2 modem_fsg modem_fsc; do cmp -s $L$EFS/$f $R$EFS/.new.$$/$f || ok=0; done
	if [ $ok = 1 ]; then
		for f in modem_fs1 modem_fs2 modem_fsg modem_fsc; do mv $R$EFS/.new.$$/$f $R$EFS/$f; done
		sync; say "EFS taken over from $L$EFS"
	fi
	rm -rf $R$EFS/.new.$$
fi
for p in modemst1:modem_fs1 modemst2:modem_fs2 fsg:modem_fsg fsc:modem_fsc; do
	f=$R$EFS/${p##*:}
	if [ ! -s $f ]; then
		dd if=$(part ${p%%:*}) of=$f bs=64k 2>/dev/null && say "copied ${p%%:*} to $EFS/${p##*:}"
	fi
done

if ! pidof rmtfs >/dev/null; then
	setsid chroot $R /usr/bin/env -i PATH=/usr/bin:/bin /usr/bin/stdbuf -oL /usr/bin/rmtfs -v -o $EFS \
		> $R/tmp/rmtfs.log 2>&1 < /dev/null &
fi
if ! pidof tqftpserv >/dev/null; then
	setsid chroot $R /usr/bin/env -i PATH=/usr/bin:/bin /usr/bin/tqftpserv \
		> $R/tmp/tqftpserv.log 2>&1 < /dev/null &
fi
sleep 1

# Firmware search path: the firmware partition's image/, plus the WCNSS (Wi-Fi/Bluetooth)
# calibration from the system partition
FW=/run/fw
if [ ! -e $FW/wlan/prima/WCNSS_qcom_wlan_nv.bin ]; then
	mkdir -p $FW/wlan/prima /mnt/system
	for f in /firmware/image/*; do ln -sf $f $FW/; done
	mount -t ext4 -o ro $(part system) /mnt/system &&
		cp /mnt/system/etc/firmware/wlan/prima/WCNSS_qcom_wlan_nv.bin $FW/wlan/prima/ &&
		umount /mnt/system
fi
echo -n $FW > /sys/module/firmware_class/parameters/path
[ $R = $L ] || grep -q " $R/run/fw " /proc/mounts || mount -o bind $FW $R/run/fw

# Remote processors by name: their numbers depend on the probe order
rproc() {
	for r in /sys/class/remoteproc/*; do
		[ "$(cat $r/name)" = "$1" ] && echo $r
	done
}
start() {
	[ -n "$1" ] && [ "$(cat $1/state)" != running ] && echo start > $1/state
}
rp=$(rproc 4080000.remoteproc)      # the modem, with the QDSP6 audio services
start $rp
start $(rproc a204000.remoteproc)   # WCNSS: Wi-Fi and Bluetooth
for i in $(seq 1 30); do
	[ -e /proc/asound/card0 ] && break
	sleep 1
done
say "modem $(cat $rp/state), sound card: $(cat /proc/asound/card0/id 2>/dev/null || echo none)"

# The sound card comes and goes with the modem (it is re-created after a modem restart, and
# its mixer settings with it): route it again every time it appears.
if [ "$1" != "--no-watch" ] && ! [ -e /run/kyf31-modem-watch ]; then
	mkdir -p /run
	(
		echo $$ > /run/kyf31-modem-watch
		had=0
		while true; do
			if [ -e /proc/asound/card0/id ]; then
				if [ $had = 0 ]; then
					sleep 1
					kyf31-audio > /dev/null && say "sound card up, routed to $(cat /run/kyf31-audio-output)"
				fi
				had=1
			else
				[ $had = 1 ] && say "sound card gone (modem restarting?)"
				had=0
			fi
			sleep 2
		done
	) < /dev/null > /dev/null 2>&1 &
fi
