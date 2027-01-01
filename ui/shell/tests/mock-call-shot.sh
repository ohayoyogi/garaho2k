#!/bin/sh
# Isolated headless call screen; never connect the shell to the real system bus.
set -eu
if [ "$(id -u)" -eq 0 ]; then
    echo '模擬着信は一般ユーザーで実行してください。' >&2
    exit 1
fi
if [ "$#" -ne 3 ]; then
    echo '使い方：mock-call-shot.sh 模擬プログラム シェル 出力画像' >&2
    exit 1
fi
base=${SHOT_RUNTIME_DIR:?SHOT_RUNTIME_DIRを設定してください}
mkdir -p -m 700 "$base"
runtime=$(mktemp -d "$base/mock-call.XXXXXX")
trap 'rm -rf "$runtime"' EXIT INT TERM
mkdir -p "$runtime/config/bananui"
cat > "$runtime/config/bananui/shell.ini" <<'CONFIG'
[power]
dim-after=0
blank-after=0
suspend-after-blank=0
CONFIG
export XDG_RUNTIME_DIR="$runtime" XDG_CONFIG_HOME="$runtime/config"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1
export BANANUI_RFKILL_DIR= XDG_DATA_DIRS=/usr/local/share:/usr/share
exec_status=0
export BANANUI_LABWC_OUTPUT=HEADLESS-1 BANANUI_LABWC_SCALE=2 BANANUI_LABWC_CUSTOM_MODE=480x854
export BANANUI_LABWC_SHELL="$2"
labwc_run=$(CDPATH= cd -- "$(dirname -- "$0")/../data/labwc" && pwd)/run.sh
dbus-run-session -- sh -c '
set -eu
export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"
"$1" & fixture=$!
"$2" & compositor=$!
cleanup() {
    kill "$compositor" "$fixture" 2>/dev/null || true
    wait "$compositor" "$fixture" 2>/dev/null || true
}
trap cleanup EXIT INT TERM
sleep "${MOCK_CALL_SETTLE:-25}"
export WAYLAND_DISPLAY=wayland-0
grim -o HEADLESS-1 "$3"
' _ "$1" "$labwc_run" "$3" || exec_status=$?
exit "$exec_status"
