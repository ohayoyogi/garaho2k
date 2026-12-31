#!/bin/sh
# kyf31-pixcam when the frames stop coming, as they do when the phone sleeps with the camera
# open: it starts the stream again and goes on, a photo asked for meanwhile is taken, and it
# can always be stopped. The camera is a pretended one (pixcam-fake.c); the times are real.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
pid=
trap '[ -z "$pid" ] || kill -KILL "$pid" 2>/dev/null; rm -rf "$tmp"' EXIT
${CC:-cc} -O2 -Wall -o "$tmp/pixcam" "$here/pixcam-fake.c" -lm -pthread
fail() { echo "FAIL: $*" >&2; cat "$tmp/err" >&2; exit 1; }
ms() { echo $(($(date +%s%N) / 1000000)); }
val() { sed -n "s/^fake:.* $1=\([0-9]*\).*/\1/p" "$tmp/err"; }

start() {	# the preview; the arguments are the pretended camera's settings
	rm -f "$tmp/p.ppm" "$tmp/snap"
	env "$@" "$tmp/pixcam" -T /dev/null -p "$tmp/p.ppm" -s 60x80 -i 50 -o "$tmp/snap" \
		-I 30000,256,200,200,300 > "$tmp/out" 2> "$tmp/err" &
	pid=$!
}
wait_file() {	# FILE LIMIT_MS
	t0=$(ms)
	while [ ! -e "$1" ]; do
		[ $(($(ms) - t0)) -lt "$2" ] || fail "no ${1##*/} within $2 ms"
		sleep 0.02
	done
	took=$(($(ms) - t0))
}
stop_within() {	# LIMIT_MS
	t0=$(ms)
	kill -TERM "$pid"
	while kill -0 "$pid" 2>/dev/null; do
		[ $(($(ms) - t0)) -lt "$1" ] || fail "still there $1 ms after SIGTERM"
		sleep 0.02
	done
	wait "$pid" && rc=0 || rc=$?
	pid=
}

# As ever: one stream, a photo at once
start A=1
wait_file "$tmp/p.ppm" 1500
sleep 1
kill -USR2 "$pid"
wait_file "$tmp/snap" 600
stop_within 500
[ "$rc" = 0 ] && grep -q '^exposure_us=' "$tmp/out" || fail "no state at the end"
[ "$(val starts)" = 1 ] && [ "$(val bad)" = 0 ] || fail "the stream was disturbed"
echo "normal: photo after $took ms, $(val frames) frames"

# The frames stop: the preview comes back by itself, and so does a photo asked for before that
start FAKE_STALL=20
sleep 1
rm -f "$tmp/p.ppm"
kill -USR2 "$pid"
wait_file "$tmp/p.ppm" 2500
back=$took
wait_file "$tmp/snap" 600
stop_within 500
[ "$rc" = 0 ] && [ "$(val starts)" = 2 ] && [ "$(val bad)" = 0 ] || fail "not started again once"
echo "stalled: the preview is back after $back ms"

# Again and again: each sleep is survived
start FAKE_STALL=8 FAKE_STALLS=3
sleep 7
rm -f "$tmp/p.ppm"
wait_file "$tmp/p.ppm" 600
stop_within 500
[ "$rc" = 0 ] && [ "$(val starts)" = 4 ] && [ "$(val bad)" = 0 ] || fail "three stalls: $(val starts) starts"

# Stopped while no frame comes
start FAKE_STALL=10
sleep 0.7
stop_within 500
[ "$rc" = 0 ] || fail "stopped in a stall: exit $rc"

# A camera that is really dead: an error, not a program that hangs or tries forever
start FAKE_STALLS=-1
t0=$(ms)
while kill -0 "$pid" 2>/dev/null; do
	[ $(($(ms) - t0)) -lt 12000 ] || fail "a dead camera is not given up"
	sleep 0.1
done
wait "$pid" && rc=0 || rc=$?
pid=
[ "$rc" != 0 ] && grep -q "no frames" "$tmp/err" || fail "a dead camera: exit $rc"

# The still's own 3A run (no preview) gets over it too
FAKE_STALL=4 timeout 30 "$tmp/pixcam" -n -T /dev/null -f 12 > "$tmp/out" 2> "$tmp/err" || fail "one shot"
grep -q '^exposure_us=' "$tmp/out" && [ "$(val starts)" = 2 ] && [ "$(val bad)" = 0 ] || fail "one shot"
echo "kyf31-pixcam: ok"
