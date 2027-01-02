#!/bin/sh
# The camera app when the display goes off (the phone is closed) and on again: the preview is
# stopped and started, a photo on its way is finished first, and the app goes on.
#   test-screen-off.sh BANANUI_CAMERA BANANUI_LOGIN1_SHIM
# Needs labwc, wtype, python3 and dbus-daemon. The compositor is headless and the bridge is
# played here; the shim is the real one (built with -DTEST_FIFO_OWNER) and gets the shell's words.
set -eu
[ "$#" = 2 ] || { sed -n '2,6p' "$0" >&2; exit 2; }
[ -n "${SCREEN_OFF_INNER:-}" ] || SCREEN_OFF_INNER=1 exec dbus-run-session -- sh "$0" "$@"
tmp=$(mktemp -d)
trap 'trap - EXIT; kill $pids 2>/dev/null || :; wait 2>/dev/null || :; rm -rf "$tmp"' EXIT
pids=
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS HOME=$tmp XDG_RUNTIME_DIR=$tmp/run
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1
export BANANUI_CAMERA_REQUEST=$tmp/request BANANUI_CAMERA_DIR=$tmp/camera
mkdir -m 700 "$tmp/run" "$tmp/camera" "$tmp/Pictures"
mkfifo -m 600 "$tmp/request" "$tmp/login1"
: > "$tmp/camera/status"
cat > "$tmp/bridge.py" <<'P'
import os, sys, threading, time
root = sys.argv[1]; cam = root + '/camera/'; on = False
log = open(root + '/log', 'a', buffering=1); status = open(cam + 'status', 'a', buffering=1)
def frames():
    n = 0
    while True:
        time.sleep(.05)
        if on:
            n += 1
            open(cam + 'new', 'wb').write(b'P6\n24 42\n255\n' + bytes([n % 256]) * (24 * 42 * 3))
            os.rename(cam + 'new', cam + 'preview.ppm')
threading.Thread(target=frames, daemon=True).start()
while True:
    with open(root + '/request') as f:      # as the bridge: one after the other, then anew
        for line in f:
            w = line.split(); log.write(line)
            if w[0] == 'preview-start': time.sleep(.3); on = True
            elif w[0] == 'preview-stop': on = False
            elif w[0] == 'shoot':
                status.write('shooting %s\n' % w[1]); time.sleep(1)
                status.write('captured %s\n' % w[1]); log.write('captured\n')
                status.write('done %s %s/Pictures/x.jpg\n' % (w[1], root))
    time.sleep(.2)      # a while without a reader: requests must not get lost
P
python3 "$tmp/bridge.py" "$tmp" & pids="$pids $!"
"$2" "$tmp/login1" > "$tmp/shim.log" & pids="$pids $!"
labwc -C "$(dirname "$0")/../../../../shell/data/labwc" -S "sleep 60" > "$tmp/labwc.log" 2>&1 & pids="$pids $!"
wait_for() {	# WHAT COMMAND...
	what=$1; shift; n=0
	until "$@"; do
		n=$((n + 1))
		[ "$n" -lt 100 ] || { echo "FAIL: $what" >&2; cat "$tmp/log" "$tmp/shim.log" "$tmp/app.log" >&2; exit 1; }
		sleep 0.05
	done
}
log_is() { [ "$(cut -d' ' -f1 "$tmp/log" | tr '\n' ' ')" = "$1 " ]; }
display() { [ -S "$XDG_RUNTIME_DIR/wayland-0" ]; }
screen() { timeout 3 sh -c "echo $1 > $tmp/login1" || { echo "FAIL: no shim" >&2; exit 1; }; }
wait_for "no compositor" display
export WAYLAND_DISPLAY=wayland-0
wtype -s 60000 & pids="$pids $!"	# a keyboard, which the app expects a seat to have
sleep 0.5
"$1" > "$tmp/app.log" 2>&1 & app=$!; pids="$pids $app"
A=preview-start
wait_for "not started" log_is "$A"
sleep 1
kill -0 "$app"

screen sleep; A="$A preview-stop"; wait_for "closed: not stopped" log_is "$A"
sleep 6		# longer than the app waits for a first picture
screen wake; A="$A preview-start"; wait_for "opened: not started" log_is "$A"
sleep 1
wtype -k Return; A="$A shoot captured"; wait_for "no photo after opening" log_is "$A"
sleep 0.5
echo "Closed, the camera is off; opened, it is back and takes photos"

wtype -k Return; sleep 0.3; screen sleep
A="$A shoot captured preview-stop"; wait_for "closed in a photo" log_is "$A"
screen wake; A="$A preview-start"; wait_for "not back after the photo" log_is "$A"
sleep 1
echo "A photo on its way is finished before the camera stops"

screen sleep; screen wake; screen sleep; sleep 1.5
test "$(tail -n 1 "$tmp/log")" = preview-stop
echo "The last state wins"
kill -0 "$app"
kill -TERM "$app"; wait "$app"
echo "camera screen-off: ok"
