#!/bin/sh
# Inside the trixie rootfs (tools/scripts/trixie_chroot.sh): start phoc headless
# with the bananui shell, optionally type keys, and save screenshots.
#   [APP=command] shot.sh OUT_PREFIX [KEYS...]
# Each KEYS argument is a wtype argument list (e.g. "-k Down"); a screenshot is taken
# after the shell has settled and after each one, as OUT_PREFIX-N.png. APP, if set, is
# started once the shell is up (e.g. APP=foot for a text field to type into).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
out=$1; shift
export XDG_RUNTIME_DIR=${SHOT_RUNTIME_DIR:-/tmp/xdg-$(id -u)}
mkdir -p -m 700 $XDG_RUNTIME_DIR
# Airplane mode must not block the host's own Wi-Fi/Bluetooth or signal its DHCP client.
export BANANUI_RFKILL_DIR=
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1
export XDG_DATA_DIRS=/usr/local/share:/usr/share
export SHOT_COMPOSITOR=${SHOT_COMPOSITOR:-phoc}
export SHOT_COMPOSITOR_CONFIG=${SHOT_COMPOSITOR_CONFIG:-$here/phoc-headless.ini}
export SHOT_COMPOSITOR_LOG=$out-phoc.log
dbus-run-session -- sh -c '
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ulimit -c 0
out=$1; shift
app_pid=
"$SHOT_COMPOSITOR" -C "$SHOT_COMPOSITOR_CONFIG" -E /usr/local/libexec/bananui-shell > "$SHOT_COMPOSITOR_LOG" 2>&1 &
p=$!
cleanup() {
    if [ -n "$app_pid" ]; then
        kill -TERM "$app_pid" 2>/dev/null || true
        wait "$app_pid" 2>/dev/null || true
    fi
    kill "$p" 2>/dev/null || true
    wait "$p" 2>/dev/null || true
}
trap cleanup EXIT INT TERM
sleep ${SETTLE:-25}
export WAYLAND_DISPLAY=wayland-0
if [ -n "${APP:-}" ]; then
	$APP > "$out-app.log" 2>&1 &
	app_pid=$!
	sleep ${APP_SETTLE:-15}
fi
n=0
grim -o HEADLESS-1 $out-$n.png
for k in "$@"; do
	n=$((n + 1))
	wtype $k
	sleep ${STEP:-4}
	grim -o HEADLESS-1 $out-$n.png
done
cleanup
trap - EXIT INT TERM
tail -20 "$SHOT_COMPOSITOR_LOG"
' _ "$out" "$@"
