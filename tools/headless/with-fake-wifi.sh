#!/bin/sh
# SPDX-License-Identifier: MIT
# with-fake-wifi.sh COMMAND [ARGS...] runs a command with a local Wi-Fi fixture.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(mktemp -d "${TMPDIR:-/tmp}/wifi.XXXXXX")
trap 'cleanup' EXIT
trap 'exit 1' HUP INT TERM
wpa=
sysd=
cleanup() {
    for pid in "$sysd" "$wpa"; do
        [ -n "$pid" ] || continue
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    rm -rf "$root"
}
mkdir -p "$root/run/wpa_supplicant" "$root/sys/power"
touch "$root/sys/power/wake_lock" "$root/sys/power/wake_unlock"
python3 "$here/fake-wpa.py" "$root" &
wpa=$!
"${WIFI_SYSD:-bananui-sysd}" --uid "$(id -u)" --socket /run/control --root "$root" &
sysd=$!
n=0
while [ ! -S "$root/run/wpa_supplicant/wlan0" ] || [ ! -S "$root/run/control" ]; do
    if ! kill -0 "$wpa" "$sysd" 2>/dev/null; then
        echo 'The Wi-Fi fixture could not start.' >&2
        exit 1
    fi
    n=$((n + 1))
    [ "$n" -le 50 ] || exit 1
    sleep .1
done
export BANANUI_SYS_DIR="$root/run" BANANUI_RFKILL_DIR= BANANUI_WIFI_IFACE=none
"$@"
