#!/bin/bash
# SPDX-License-Identifier: MIT
# Run right after TWRP comes up: wait for adb in recovery, disable the stock
# recovery auto-restore on /system, then verify recovery and misc.
set -u
TWRP_SHA=c0bacd98731f572f7f4b2aaae042e6f6479695ae4cde11a0320a0987ebe7c145
TWRP_LEN=16024876

echo "waiting for adb (recovery)..."
until [ "$(adb get-state 2>/dev/null)" = "recovery" ]; do sleep 1; done
echo "connected: $(adb devices | sed -n 2p)"

adb shell '
set -x
mount /system 2>/dev/null || mount -o rw /dev/block/bootdevice/by-name/system /system
mount -o remount,rw /system
for f in /system/bin/install-recovery.sh /system/recovery-from-boot.p; do
  [ -e "$f" ] && mv "$f" "$f.disabled"
done
sync
ls -l /system/bin/install-recovery.sh* /system/recovery-from-boot.p*
umount /system
'

echo "--- recovery partition (first $TWRP_LEN bytes) sha256, expected $TWRP_SHA"
adb shell "dd if=/dev/block/bootdevice/by-name/recovery bs=$TWRP_LEN count=1 2>/dev/null | sha256sum"
echo "--- misc BCB (first 64 bytes)"
adb shell "dd if=/dev/block/bootdevice/by-name/misc bs=64 count=1 2>/dev/null | od -c | head -4"
echo "DONE"
