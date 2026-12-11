#!/bin/sh
# Inside the trixie rootfs (tools/scripts/trixie_chroot.sh): start a headless compositor
# with the bananui shell, optionally type keys, and save screenshots.
#   [BANANUI_MODEM_BACKEND=mm] [SHOT_COMPOSITOR=labwc] [SHOT_SCALE=2] [APP=command] shot.sh OUT_PREFIX [KEYS...]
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
if [ "$SHOT_COMPOSITOR" = labwc ]; then
    labwc_dir=$here/../../ui/shell/data/labwc
    export SHOT_COMPOSITOR_CONFIG=${SHOT_COMPOSITOR_CONFIG:-$labwc_dir}
    export BANANUI_LABWC_START=$labwc_dir/start.sh XKB_DEFAULT_LAYOUT=us
    export BANANUI_LABWC_OUTPUT=HEADLESS-1 BANANUI_LABWC_SCALE=${SHOT_SCALE:-2}
    export BANANUI_LABWC_CUSTOM_MODE=480x854
    export LABWC_SESSION_COMMAND="sh -c 'exec \"\$BANANUI_LABWC_START\"'"
else
    export SHOT_COMPOSITOR_CONFIG=${SHOT_COMPOSITOR_CONFIG:-$here/phoc-headless.ini}
fi
export SHOT_COMPOSITOR_LOG=$out-phoc.log
dbus-run-session -- sh -c '
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ulimit -c 0
out=$1; shift
app_pid=
p=
modem_pid=
cleanup() {
    for pid in "$app_pid" "$p" "$modem_pid"; do
        [ -n "$pid" ] || continue
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
}
trap cleanup EXIT INT TERM
if [ "${BANANUI_MODEM_BACKEND:-}" = mm ]; then
    export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
    bananui-emu-modem-mm > "$out-modem.log" 2>&1 & modem_pid=$!
    gdbus wait --system --timeout 5 org.freedesktop.ModemManager1
fi
(
    if [ "$SHOT_COMPOSITOR" = labwc ]; then
        exec labwc -C "$SHOT_COMPOSITOR_CONFIG" -S "$LABWC_SESSION_COMMAND"
    fi
    exec "$SHOT_COMPOSITOR" -C "$SHOT_COMPOSITOR_CONFIG" -E /usr/local/libexec/bananui-shell
) > "$SHOT_COMPOSITOR_LOG" 2>&1 &
p=$!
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
