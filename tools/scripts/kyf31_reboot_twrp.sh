#!/bin/bash
# SPDX-License-Identifier: MIT
# Reboot the KYF31 into TWRP, from TWRP or from rooted Android, without touching a key.
#
# `adb reboot recovery` from TWRP boots Android: TWRP's kernel does not leave the reboot
# reason where aboot looks. aboot does honour the bootloader control block in misc, which
# is writable from the OS, and TWRP clears it again when it starts.
set -eu

adb shell '
M=/dev/block/bootdevice/by-name/misc
{ printf "boot-recovery"; dd if=/dev/zero bs=1 count=51 2>/dev/null; printf "recovery\n"; } > /tmp/bcb
dd if=/tmp/bcb of=$M bs=512 conv=sync,notrunc 2>/dev/null
sync
'
adb reboot
sleep 15
if ! timeout 240 bash -c 'until [ "$(adb get-state 2>/dev/null)" = recovery ]; do sleep 2; done'; then
    echo "did not come back in recovery: $(adb get-state 2>&1)" >&2
    exit 1
fi
echo "in TWRP, uptime $(adb shell "cut -d' ' -f1 /proc/uptime")"
