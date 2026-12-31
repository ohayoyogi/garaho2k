#!/bin/sh
# SPDX-License-Identifier: MIT
# Run the supervisor against short-lived fake children and a virtual clock.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
script=$here/../initramfs/kyf31-bananui
sed -n '/^next_delay() {$/,/^}$/p; /^watch_session_daemon() {$/,/^}$/p; /^launch_mm() {$/,/^restore_routes() {$/p' "$script" |
	sed -e '/^restore_routes() {$/d' -e "s|/run/bananui-shutdown|$tmp/shutdown|g" > "$tmp/functions"
. "$here/../device-tools/kyf31-wms-routes"
. "$tmp/functions"
R=$tmp LOG=$tmp SYS=$tmp UI_SYS_DIR=/control UI_LOG_DIR=/log
clock=0
uim_now() { echo "$clock"; }
uim_log() { echo "$clock $*"; }
modem_ready() { [ "$clock" -ge 70 ]; }
chroot() { :; }
wait_uim() { test "$*" = '90 60'; }
wms_routes() { test "$1" = save; }
route_status() { :; }
timeout() {
	case "$*" in
	*gdbus*) [ -f "$tmp/claimed" ] && echo '(true,)' ;;
	*) return 1 ;;
	esac
}
setsid() {
	case "$3" in
	*/bananui-login1-shim)
		if [ ! -e "$tmp/failed" ]; then touch "$tmp/failed"; exit 1; fi
		touch "$tmp/claimed" ;;
	*/ModemManager)
		echo "$clock" >> "$tmp/mm"
		if [ "$(wc -l < "$tmp/mm")" -lt 3 ]; then exit 7; fi ;;
	*/bananui-mm-net)
		if [ ! -e "$tmp/net" ]; then touch "$tmp/net"; exit 8; fi ;;
	*) exit 9 ;;
	esac
	exec sleep 10
}
sleep() {
	clock=$((clock + $1))
	# Give the short-lived children time to exit.
	command sleep 0.03
	if [ "$clock" -ge 125 ]; then exit 0; fi
}
(
	trap 'for pid in ${shim_pid:-} ${mm_pid:-} ${net_pid:-}; do kill "$pid" 2>/dev/null || :; done; wait' EXIT
	supervise_mm
) > "$tmp/log"
grep -q 'shim did not claim' "$tmp/log"
grep -q 'login1-shim exited .*retry in 5 s' "$tmp/log"
grep -q 'waiting for modem setup' "$tmp/log"
grep -q 'ModemManager exited (status 7), retry in 5 s' "$tmp/log"
grep -q 'ModemManager exited (status 7), retry in 10 s' "$tmp/log"
grep -q 'bananui-mm-net exited (status 8)' "$tmp/log"
test "$(grep -c 'starting bananui-mm-net' "$tmp/log")" = 2
awk 'NR==1 && ($1<70 || $1>=75) {exit 1}
     NR==2 && $1-prev<5 {exit 1}
     NR==3 && $1-prev<10 {exit 1}
     {prev=$1} END {if (NR!=3) exit 1}' "$tmp/mm"
test "$(next_delay 160)" = 300
test "$(next_delay 300)" = 300
echo "Late modem, shim failure and independent MM and network helper retries passed"

# Keep the shim alive without a bus name, then let it claim one. Skip idle
# polling intervals on the virtual clock, but run real child exit handling.
stopped=0
timeout() {
	case "$*" in
	*gdbus*) [ "$clock" -ge 40 ] && echo '(true,)' ;;
	*mmcli*) printf 'modem.generic.state: failed\nmodem.generic.state-failed-reason: sim-missing\n' ;;
	*) return 1 ;;
	esac
}
wait_uim() { echo "$*" >> "$tmp/waits"; }
setsid() {
	case "$3" in
	*/ModemManager)
		echo "$clock" >> "$tmp/starts"
		if [ "$(wc -l < "$tmp/starts")" -le 8 ]; then exit 7; fi ;;
	esac
	exec sleep 15
}
sleep() {
	clock=$((clock + $1))
	command sleep 0.02
	if [ -z "$mm_pid" ] && [ "$clock" -lt "$mm_at" ]; then clock=$mm_at; fi
	if [ -n "$mm_pid" ] && [ "$mm_delay" = 300 ] && [ "$(wc -l < "$tmp/starts")" = 9 ]; then
		# A stable MM exits after ten minutes. Its next delay must be 5.
		clock=$((mm_start + 600))
		kill "$mm_pid"
		command sleep 0.02
	fi
	if [ ! -e "$tmp/shutdown" ] && [ -n "$mm_pid" ] && [ "$(wc -l < "$tmp/starts")" = 11 ] && [ "$clock" -ge $((mm_start + 25)) ]; then
		touch "$tmp/shutdown"
		kill "$mm_pid" "$net_pid" "$shim_pid" 2>/dev/null || :
		clock=$((clock + 600))
	fi
	if [ -e "$tmp/shutdown" ] && [ "$1" = 2 ]; then
		# Stay down across multiple polls even after all retry deadlines.
		stopped=$((stopped + 1))
		if [ "$stopped" = 4 ]; then exit 0; fi
	fi
	if [ "$clock" -gt 4000 ]; then exit 1; fi
}
(
	trap 'for pid in ${shim_pid:-} ${mm_pid:-} ${net_pid:-}; do kill "$pid" 2>/dev/null || :; done; wait' EXIT
	supervise_mm
) > "$tmp/retries" 2>&1
test "$(grep -c 'shim did not claim' "$tmp/retries")" = 2
test "$(grep -c 'starting login1 shim' "$tmp/retries")" = 3
test "$(grep -c 'starting bananui-mm-net' "$tmp/retries")" = 1
test "$(grep -c 'restarting ModemManager once' "$tmp/retries")" = 1
test "$(grep -c '^120 60$' "$tmp/waits")" = 1
test "$(grep -c '^90 60$' "$tmp/waits")" = 11
awk '/ModemManager exited/ { print $(NF-1) }' "$tmp/retries" > "$tmp/delays"
printf '%s\n' 5 10 20 40 80 160 300 300 5 10 | cmp - "$tmp/delays"
awk 'NR==FNR {delay[NR]=$1; next}
     FNR>1 && $1-prev<delay[FNR-1] {exit 1}
     {prev=$1} END {if (FNR!=11) exit 1}' "$tmp/delays" "$tmp/starts"
echo "Missing bus name, capped delays, uptime reset, single SIM rescue and shutdown passed"
rm "$tmp/shutdown"

# Run the actual launch block twice while the first UI's supervisor lives.
UI_MODEM_BACKEND=mm
sed -n '/^if \[ "\$UI_MODEM_BACKEND" = mm \]; then$/,/^fi$/p' "$script" |
	sed "s|/run/kyf31-modem-start.lock|$tmp/lock|g" > "$tmp/launch"
supervise_mm() {
	echo started >> "$tmp/supervisors"
	for i in $(seq 1 200); do
		[ ! -f "$tmp/stop" ] || return 0
		command sleep 0.01
	done
	return 1
}
. "$tmp/launch"
first=$!
for i in $(seq 1 100); do
	[ ! -s "$tmp/supervisors" ] || break
	command sleep 0.01
done
test -d "$tmp/lock"
. "$tmp/launch"
wait "$!"
test -d "$tmp/lock"
touch "$tmp/stop"
wait "$first"
test ! -d "$tmp/lock"
test "$(wc -l < "$tmp/supervisors")" = 1
echo "Second UI launch kept the original supervisor"

# Run both session launch blocks and the actual cleanup with fake daemons.
sed -n '/^cleanup() {$/,/^}$/p; /^d=$(daemon_path \(smsd\|calllogd\))$/,/^fi$/p' "$script" > "$tmp/session"
daemon_path() { echo "$1"; }
ui_exec_child() {
	for name do :; done
	echo "$*" >> "$tmp/$name"
	if [ "$(wc -l < "$tmp/$name")" -lt 3 ]; then exit 2; fi
	# Record the PID after exec so cleanup must terminate the daemon itself.
	exec sh -c 'echo $$ > "$1"; exec sleep 15' sh "$tmp/$name.pid"
}
sleep() { exec sleep 0.03; }
appbridge_pid= subdisplay_pid= session_workers= power_fifo=$tmp/fifo
command sleep 15 &
power_reader=$!
. "$tmp/session"
for i in $(seq 1 200); do
	[ -s "$tmp/smsd.pid" ] && [ -s "$tmp/calllogd.pid" ] && break
	command sleep 0.01
done
cleanup
wait "$power_reader" 2>/dev/null || :
for name in smsd calllogd; do
	test "$(wc -l < "$tmp/$name")" = 3
	grep -q 'retry in 5 s' "$LOG/bananui-$name.log"
	grep -q 'retry in 10 s' "$LOG/bananui-$name.log"
	pid=$(cat "$tmp/$name.pid")
	if kill -0 "$pid" 2>/dev/null; then exit 1; fi
done
# A pending backoff is also a child and must be cancelled at logout.
sleep() { exec sh -c 'echo $$ > "$1"; exec sleep 15' sh "$tmp/pending"; }
watch_session_daemon pending-service > "$tmp/pending-log" &
session_workers=$!
for i in $(seq 1 100); do
	[ ! -s "$tmp/pending" ] || break
	command sleep 0.01
done
power_reader=
cleanup
pid=$(cat "$tmp/pending")
if kill -0 "$pid" 2>/dev/null; then exit 1; fi
echo "smsd and calllogd retry and session cleanup passed"
