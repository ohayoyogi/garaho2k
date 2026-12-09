#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ "$(id -u)" -ne 0 ] || { echo '一般ユーザーで実行してください。' >&2; exit 1; }
modem=$1; ctl=$2; out=$3
base=${SHOT_RUNTIME_DIR:?SHOT_RUNTIME_DIRを設定してください}
mkdir -p -m 700 "$base" "$out"
runtime=$(mktemp -d "$base/shot.XXXXXX")
trap 'rm -rf "$runtime"' EXIT INT TERM
mkdir -p "$runtime/config/bananui"
printf '[power]\ndim-after=0\nblank-after=0\nsuspend-after-blank=0\n' > "$runtime/config/bananui/shell.ini"
export XDG_RUNTIME_DIR="$runtime" XDG_CONFIG_HOME="$runtime/config" XDG_STATE_HOME="$runtime/state"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 BANANUI_RFKILL_DIR= XDG_DATA_DIRS=/usr/local/share:/usr/share
export modem ctl out
exec_status=0
dbus-run-session -- sh -eu -c '
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
"$modem" > "$out/modem.log" 2>&1 & fixture=$!
phoc -C "${SHOT_COMPOSITOR_CONFIG:-$here/../../tools/headless/phoc-headless.ini}" -E /usr/local/libexec/bananui-shell > "$out/phoc.log" 2>&1 & compositor=$!
trap '\''kill "$compositor" "$fixture" 2>/dev/null || :; wait "$compositor" "$fixture" 2>/dev/null || :'\'' EXIT INT TERM
sleep "${SETTLE:-25}"
export WAYLAND_DISPLAY=wayland-0
grim -o HEADLESS-1 "$out/home.png"
"$ctl" sms 090-0000-0001 テストメッセージ
sleep 3
grim -o HEADLESS-1 "$out/sms.png"
"$ctl" call 090-0000-0001
sleep 3
grim -o HEADLESS-1 "$out/call.png"
' || exec_status=$?
exit "$exec_status"
