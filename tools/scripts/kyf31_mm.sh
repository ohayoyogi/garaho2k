#!/bin/bash
# SPDX-License-Identifier: MIT
# Run micromidp-linuxdev on the KYF31 from TWRP, inside the Debian armhf chroot at
# /data/local/linux. TWRP's GUI is frozen (SIGSTOP) while micromidp owns the screen.
#
# Usage: [MM_DISPLAY=SPEC] kyf31_mm.sh start [micromidp args...]   e.g. start planetjump.jar
#        kyf31_mm.sh stop
#        kyf31_mm.sh log
set -eu
R=/data/local/linux
LOG=/data/local/linux/tmp/micromidp.out

case "${1:-}" in
start)
    shift
    args=$(printf ' %q' "$@")
    adb push "$(dirname "$0")/kyf31_launcher.sh" $R/opt/kyf31_launcher.sh >/dev/null
    adb shell "
set -e
R=$R
for d in proc sys dev; do mountpoint -q \$R/\$d 2>/dev/null || grep -q \" \$R/\$d \" /proc/mounts || mount --bind /\$d \$R/\$d; done
# TWRP forks a second recovery process (MTP); the GUI is the one whose parent is init
for p in \$(pidof recovery); do [ \"\$(cut -d' ' -f4 /proc/\$p/stat)\" = 1 ] && RP=\$p || true; done
kill -STOP \$RP
mkdir -p \$R/data/micromidp \$R/tmp/micromidp
# setsid: detach from the adb session, whose end would otherwise SIGHUP micromidp.
# kyf31_launcher.sh hands the screen back to TWRP however micromidp ends.
MM_DISPLAY='${MM_DISPLAY:-}' setsid sh \$R/opt/kyf31_launcher.sh \$RP$args </dev/null >/dev/null 2>&1 &
sleep 1
echo started
"
    ;;
stop)
    adb shell "
R=$R
# not pkill -f: this very shell's command line contains the name and would be killed too
p=\$(pidof micromidp-linuxdev); [ -n \"\$p\" ] && kill \$p; sleep 1
kill -CONT \$(pidof recovery)
for d in dev sys proc; do grep -q \" \$R/\$d \" /proc/mounts && umount \$R/\$d; done
echo stopped
"
    ;;
log)
    adb exec-out "cat $LOG"
    ;;
*)
    sed -n 2,8p "$0"; exit 2 ;;
esac
