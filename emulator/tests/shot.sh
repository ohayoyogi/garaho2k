#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ "$(id -u)" -ne 0 ] || [ "${SHOT_ALLOW_ROOT:-}" = 1 ] || { echo '一般ユーザーで実行してください。' >&2; exit 1; }
modem=$1; ctl=$2; out=$3
base=${SHOT_RUNTIME_DIR:?SHOT_RUNTIME_DIRを設定してください}
mkdir -p -m 700 "$base" "$out"
runtime=$(mktemp -d "$base/shot.XXXXXX")
trap 'rm -rf "$runtime"' EXIT INT TERM
mkdir -p "$runtime/config/bananui"
printf '[power]\ndim-after=0\nblank-after=0\nsuspend-after-blank=0\n' > "$runtime/config/bananui/shell.ini"
export XDG_RUNTIME_DIR="$runtime" XDG_CONFIG_HOME="$runtime/config" XDG_STATE_HOME="$runtime/state"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 BANANUI_RFKILL_DIR= XDG_DATA_DIRS=/usr/local/share:/usr/share
export SHOT_LABWC=$here/../../ui/shell/data/labwc/run.sh XKB_DEFAULT_LAYOUT=us
export BANANUI_LABWC_OUTPUT=HEADLESS-1 BANANUI_LABWC_SCALE=${SHOT_SCALE:-2}
export BANANUI_LABWC_CUSTOM_MODE=480x854
export modem ctl out
exec_status=0
dbus-run-session -- sh -eu -c '
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
"$modem" > "$out/modem.log" 2>&1 & fixture=$!
smsd=
compositor=
trap '\''kill "$fixture" ${compositor:+"$compositor"} ${smsd:+"$smsd"} 2>/dev/null || :; wait 2>/dev/null || :'\'' EXIT INT TERM
if [ "${BANANUI_MODEM_BACKEND:-}" = mm ]; then
    gdbus wait --system --timeout 5 org.freedesktop.ModemManager1
    export BANANUI_SMS_DIR="$XDG_RUNTIME_DIR/messages"
    mkdir -p "$BANANUI_SMS_DIR"
    # MM notifications now depend on the store. Use the fixture bus without kernel wake locks.
    bananui-smsd --session-bus > "$out/smsd.log" 2>&1 & smsd=$!
    gdbus wait --session --timeout 5 de.abscue.obp.Messages
fi
"$SHOT_LABWC" > "$out/labwc.log" 2>&1 & compositor=$!
# Not for a session that has already ended
t=0
while [ "$t" -lt "${SETTLE:-25}" ]; do
    sleep 1
    t=$((t + 1))
    kill -0 "$compositor" 2>/dev/null && continue
    tail -5 "$out/labwc.log" >&2
    echo "The session ended while starting. The installed bananui-shell may be older than its labwc support." >&2
    exit 1
done
export WAYLAND_DISPLAY=wayland-0
grim -o HEADLESS-1 "$out/home.png"
"$ctl" sms 090-0000-0001 テストメッセージ
sleep 3
grim -o HEADLESS-1 "$out/sms.png"
"$ctl" call 090-0000-0001
sleep 3
grim -o HEADLESS-1 "$out/call.png"
if [ "${BANANUI_MODEM_BACKEND:-}" = mm ]; then
    gdbus call --system --dest org.freedesktop.ModemManager1 \
        --object-path /org/freedesktop/ModemManager1/Call/1 --method org.freedesktop.ModemManager1.Call.Accept
    sleep 3
    grim -o HEADLESS-1 "$out/active-call.png"
    "$ctl" hangup
    "$ctl" data on
    sleep 3
    grim -o HEADLESS-1 "$out/data.png"
fi
' || exec_status=$?
exit "$exec_status"
