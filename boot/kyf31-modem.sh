#!/bin/sh
# SPDX-License-Identifier: MIT
# Start the KYF31's modem and WCNSS under mainline Linux (the bring-up initramfs, busybox sh).
# init runs it at boot unless the kernel command line has kyf31.nomodem. With kyf31.nocell
# the modem runs for sound and Wi-Fi only, in low power, and no daemon drives it (backend none).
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

# Firmware search path: the firmware partition's image/, plus from the system partition the
# WCNSS (Wi-Fi/Bluetooth) calibration, the Venus video firmware and the Adreno 304 microcode
FW=/run/fw
if [ ! -e $FW/wlan/prima/WCNSS_qcom_wlan_nv.bin ]; then
	mkdir -p $FW/wlan/prima /mnt/system
	for f in /firmware/image/*; do ln -sf $f $FW/; done
	if mount -t ext4 -o ro $(part system) /mnt/system; then
		nv=/mnt/system/etc/firmware/wlan/prima/WCNSS_qcom_wlan_nv.bin
		# on the KYF39 that is an absolute link to /system/etc/wifi, dangling here
		[ -e $nv ] || nv=/mnt/system/etc/wifi/WCNSS_qcom_wlan_nv.bin
		cp $nv $FW/wlan/prima/ || say "no WCNSS calibration on the system partition"
		for f in venus.mbn a300_pm4.fw a300_pfp.fw; do
			cp /mnt/system/etc/firmware/$f $FW/ || say "no $f on the system partition"
		done
		umount /mnt/system
	fi
fi
echo -n $FW > /sys/module/firmware_class/parameters/path
# Venus (hardware H.264 decoding): its probe boots the firmware, so only now
for m in v4l2-mem2mem venus-core venus-dec; do
	grep -q "^$(echo $m | tr - _) " /proc/modules || insmod /lib/modules/$m.ko 2>/dev/null || say "insmod $m failed"
done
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
# The modem reports a crash (fatal error, watchdog bark) over smp2p, whose wakeup the driver
# leaves to user space. Without it a crash during s2idle only wakes the CPU briefly, the phone
# sleeps on with a dead modem (no vmin from then on: ~9%/h) and recovers only on the next resume.
echo enabled > /sys/bus/platform/devices/smp2p-hexagon/power/wakeup 2>/dev/null ||
	say "could not make modem crashes wake the phone"
# Keep a copy of the modem's memory when it crashes (devcoredump; the watcher below saves it)
[ -n "$rp" ] && echo enabled > $rp/coredump 2>/dev/null
start $rp
start $(rproc a204000.remoteproc)   # WCNSS: Wi-Fi and Bluetooth
for i in $(seq 1 30); do
	[ -e /proc/asound/card0 ] && break
	sleep 1
done
say "modem $(cat $rp/state), sound card: $(cat /proc/asound/card0/id 2>/dev/null || echo none)"

# Cellular: the modem's QMI control channel (DATA5_CNTL) and its BAM-DMUX data channel only
# open once a Data Port Mapper client maps them, as netmgrd does on the stock system. Then
# /dev/wwan0qmi0 (rpmsg_wwan_ctrl) and wwan0 (qcom_bam_dmux, mux channel 0) appear. The modem
# boots in the 'shutting-down' operating mode, so choose its radio state before registration.
# A data call is up to kyf31-wwan.
for m in qcom_bam_dmux rpmsg_wwan_ctrl; do
	grep -q "^$m " /proc/modules || insmod /lib/modules/$m.ko 2>/dev/null || say "insmod $m failed"
done
. /bin/kyf31-session
requested_backend=$UI_MODEM_BACKEND
# A rollback must leave the QMUX port to wroomd, even when the configured
# backend was MM. The tools and the UI can live in different roots.
if [ "$requested_backend" = mm ]; then
	. /bin/kyf31-wms-routes
	R=$UI_ROOT check_backend
fi
qmi() {
	if [ "$UI_MODEM_BACKEND" = mm ] && [ -x "$R/usr/sbin/ModemManager" ] &&
	   [ "$1:$2" = '-d:/dev/wwan0qmi0' ]; then
		timeout 20 chroot $R /usr/bin/qmicli -p "$@" 2>&1
	else
		timeout 20 chroot $R /usr/bin/qmicli "$@" 2>&1
	fi
}
# Match bsh_shell_ini_path: a user file replaces the system file as a whole.
# Re-read on every port recovery, as the user can change it while running.
airplane_enabled() {
	{
		ui_cat "${XDG_CONFIG_HOME:-$UI_HOME/.config}/bananui/shell.ini" 2>/dev/null ||
			ui_cat /etc/bananui/shell.ini 2>/dev/null
	} | awk '
		{ sub(/^[[:space:]]+/, ""); sub(/[[:space:]]+$/, "") }
		/^\[/ { radio = ($0 == "[radio]"); next }
		radio && /^airplane[[:space:]]*=/ {
			sub(/^[^=]*=[[:space:]]*/, "")
			on = ($0 == "true" || $0 == "1")
		}
		END { exit !on }
	'
}

wwan_up() {
	for i in $(seq 1 30); do
		qmi -d qrtr://0 --dpm-noop > /dev/null && break
		sleep 2
	done
	qmi -d qrtr://0 --dpm-open-port="ctrl-ep-type=bam-dmux,ctrl-ep-iface-number=0,ctrl-port-name=DATA5_CNTL,hw-data-ep-type=bam-dmux,hw-data-ep-iface-number=0,hw-data-rx-id=1,hw-data-tx-id=1" > /dev/null ||
		{ say "DPM open port failed"; return 1; }
	for i in $(seq 1 10); do
		[ -e /dev/wwan0qmi0 ] && break
		sleep 1
	done
	[ -e /dev/wwan0qmi0 ] || { say "no /dev/wwan0qmi0"; return 1; }
	mode=online
	# Keep the default wroomd path unchanged, including its direct QMI setup.
	[ "$requested_backend" = mm ] && airplane_enabled && mode=low-power
	# kyf31.nocell: no daemon will take the modem out of low power. The ports are still
	# mapped: until then the modem never sleeps and the SoC never reaches RPM vmin.
	[ "$requested_backend" = none ] && mode=low-power
	qmi -d /dev/wwan0qmi0 --dms-set-operating-mode="$mode" > /dev/null || say "could not set the modem $mode"
	qmi -d /dev/wwan0qmi0 --wda-set-data-format="link-layer-protocol=raw-ip" > /dev/null
	say "QMI on /dev/wwan0qmi0, requested $mode"
	: > /run/kyf31-modem-ready
}
[ -n "$rp" ] && [ "$(cat $rp/state)" = running ] && wwan_up

# The sound card comes and goes with the modem (it is re-created after a modem restart, and
# its mixer settings with it): route it again every time it appears.
# Tell the user through the shell's notification server (it lights the screen). The session
# bus address changes every boot, so take it from the running shell.
notifications() {
	p=$(pidof bananui-shell) || return 1
	bus=$(tr '\0' '\n' < /proc/${p%% *}/environ | sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p')
	[ -n "$bus" ] || return 1
	# Keep the old system-root lookup when the shell runs as root.
	[ "$UI_UID" != 0 ] || local UI_ROOT=$R
	ui_exec /usr/bin/env DBUS_SESSION_BUS_ADDRESS="$bus" /usr/bin/gdbus call --session \
		--dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications \
		--method "org.freedesktop.Notifications.$@" 2> /dev/null
}
# The marker holds the notification's id, so that it can be closed when the modem is back.
notify_dead() {
	reply=$(notifications Notify "モデム" 0 "" "モデムが停止しました" "再起動すると戻ります" "[]" \
		"{'urgency': <byte 2>, 'resident': <true>}" 0) ||
		{ say "could not show the modem notification"; return 0; }
	echo "$reply" | sed -n 's/^(uint32 \([0-9]*\),)$/\1/p' > /run/kyf31-modem-dead
}
close_dead() {
	id=$(cat /run/kyf31-modem-dead 2>/dev/null)
	[ -z "$id" ] || notifications CloseNotification "$id" > /dev/null || true
}
# A failed recovery leaves the modem offline for good (a restart fails MPSS authentication
# until the phone reboots) and keeps the SoC out of vmin. A recovery that works is offline
# too, but only for a few seconds between stopping and starting the modem (even when it
# crashes again while starting), so only an offline that lasts $dead_after seconds counts.
# Say so once and leave a marker for the UI; take both back when the modem returns.
# $1: the remoteproc state, $2: seconds since boot (counting sleep).
dead_after=60
check_dead() {
	if [ "$1" = offline ]; then
		[ -n "$offline_since" ] || offline_since=$2
		if [ $dead = 0 ] && [ $(($2 - offline_since)) -ge $dead_after ]; then
			dead=1
			say "modem offline after a crash: reboot to get it back"
			: > /run/kyf31-modem-dead
			notify_dead
		fi
	else
		offline_since=
		if [ $dead = 1 ]; then
			dead=0
			say "modem back ($1)"
			close_dead
			rm -f /run/kyf31-modem-dead
		fi
	fi
}
if [ "$1" != "--no-watch" ] && ! [ -e /run/kyf31-modem-watch ]; then
	mkdir -p /run
	(
		echo $$ > /run/kyf31-modem-watch
		had=0
		dead=0
		offline_since=
		while true; do
			[ -z "$rp" ] || check_dead "$(cat $rp/state)" "$(cut -d. -f1 /proc/uptime)"
			# Save the latest modem crash dump (~85 MB of modem memory, gzip) with the
			# kernel log, for working out why it crashed; writing to "data" frees it.
			for d in /sys/class/devcoredump/devcd*; do
				[ -e "$d/data" ] || continue
				case "$(readlink -f $d/failing_device)" in *4080000.remoteproc*) ;; *) continue;; esac
				C=/data/kyf31-modem-crash
				mkdir -p $C && rm -f $C/new.*
				if gzip -1 < $d/data > $C/new.core.gz; then
					dmesg > $C/new.dmesg
					mv $C/new.core.gz $C/last.core.gz; mv $C/new.dmesg $C/last.dmesg
					say "modem crash dump saved to $C/last.core.gz"
				else
					rm -f $C/new.*
					say "could not save the modem crash dump"
				fi
				echo 1 > $d/data
			done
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
			# after a modem restart the QMI and data ports have to be mapped again
			if [ $had = 1 ] && ! [ -e /dev/wwan0qmi0 ]; then
				wwan_up || sleep 30
			fi
			sleep 2
		done
	) < /dev/null > /dev/null 2>&1 &
fi
