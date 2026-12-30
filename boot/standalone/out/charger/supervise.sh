#!/bin/sh
# SPDX-License-Identifier: MIT
# Run in the phone initramfs shell over WiFi SSH with /sys mounted.
# Only for a separately authorized readonly=0 boot. No change to input limits.
set -eu
p=/sys/class/power_supply/smb1357
c=
for d in /sys/class/thermal/cooling_device*; do
    [ "$(cat "$d/type")" != smb1357 ] || c=$d
done
[ -n "$c" ]
reg=/sys/bus/i2c/drivers/smb1357/*/registers
stop() {
    trap - EXIT INT TERM
    echo 3 > "$c/cur_state" || echo 'STOP FAILED: unplug immediately'
    # Read the CHIP command, rather than trusting the requested cooling state.
    value=$(cat $reg 2>/dev/null | sed -n 's/^42: //p')
    if [ -n "$value" ] && [ $((0x$value & 2)) -eq 0 ]; then
        echo 'CHIP CHARGING DISABLED: 0x42 bit1=0'
    else
        echo 'UNCONFIRMED: unplug immediately; do not trust software stop'
    fi
    echo 'Unplug the charging cable now. Keep observing over WiFi.'
}
trap stop EXIT
trap 'exit 1' INT TERM
start=0 # Absolute boot uptime: charging may have started before SSH connected.
base=$(cat "$p/temp")
# Compare each sample with the sample ten minutes earlier (30-second cadence).
set --
while :; do
    now=$(cut -d. -f1 /proc/uptime)
    temp=$(cat "$p/temp")
    voltage=$(cat /sys/class/power_supply/*bms*/voltage_now)
    input=$(cat "$p/input_current_limit")
    current=$(cat "$p/current_max")
    port=$(cat "$p/usb_type")
    echo "elapsed=$((now-start)) temp=$temp voltage=$voltage input=$input aicl_capped=$current usb_type=$port"
    [ $((now-start)) -lt 900 ] || break
    [ "$temp" -gt 0 ] && [ "$temp" -lt 400 ] || break
    [ "$voltage" -le 4300000 ] || break
    # Above the USB 2.0 budget only a DCP may draw (stock DCP cap 1200 mA).
    case "$port" in *"[DCP]"*) lim=1200000 ;; *) lim=500000 ;; esac
    [ "$input" -le "$lim" ] || break
    [ $((temp-base)) -le 50 ] || break
    set -- "$@" "$temp"
    if [ "$#" -gt 20 ]; then
        [ $((temp-$1)) -le 50 ] || break
        shift
    fi
    sleep 30
done
