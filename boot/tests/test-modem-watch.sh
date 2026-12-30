#!/bin/sh
# SPDX-License-Identifier: MIT
# kyf31-modem's watcher: only a lasting offline modem counts as dead, and its notification
# is closed when the modem comes back.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^notifications() {$/,/^if \[ "\$1" != "--no-watch" \]/p' "$here/../kyf31-modem.sh" |
	sed '$d' | sed "s|/run/kyf31-modem-dead|$tmp/dead|g" > "$tmp/watch"
grep -q '^check_dead() {$' "$tmp/watch"
. "$tmp/watch"

say() { echo "say: $*" >> "$tmp/log"; }
reply='(uint32 7,)'
notifications() {
	echo "$*" >> "$tmp/calls"
	case "$1" in
	Notify) echo "$reply" ;;
	esac
}
reset() { dead=0; offline_since=; : > "$tmp/log"; : > "$tmp/calls"; rm -f "$tmp/dead"; }

# A recovery that works: offline for a few seconds, a second crash, then running.
reset
for s in running:100 offline:102 crashed:103 offline:104 offline:106 running:108 running:110; do
	check_dead "${s%:*}" "${s#*:}"
done
test "$dead" = 0
test ! -s "$tmp/log"
test ! -s "$tmp/calls"
test ! -e "$tmp/dead"

# Offline after an interruption starts counting again.
reset
for s in offline:0 offline:59 running:60 offline:61 offline:120; do
	check_dead "${s%:*}" "${s#*:}"
done
test "$dead" = 0
check_dead offline 121
test "$dead" = 1

# A failed recovery: offline for a minute (sleep included) counts once.
reset
check_dead offline 1000
check_dead offline 1059
test "$dead" = 0
check_dead offline 1060
test "$dead" = 1
test "$(cat "$tmp/dead")" = 7
grep -q '^say: modem offline after a crash' "$tmp/log"
test "$(grep -c '^Notify ' "$tmp/calls")" = 1
check_dead offline 2000
test "$(grep -c '^Notify ' "$tmp/calls")" = 1
test "$(grep -c '^say: ' "$tmp/log")" = 1

# Back (e.g. started by hand): the notification and the marker go away.
check_dead running 2010
test "$dead" = 0
test ! -e "$tmp/dead"
grep -qx 'CloseNotification 7' "$tmp/calls"
grep -q '^say: modem back (running)' "$tmp/log"

# Without a notification server the marker stays empty and nothing is closed later.
reset
notifications() { echo "$*" >> "$tmp/calls"; return 1; }
check_dead offline 0
check_dead offline 60
test -e "$tmp/dead" && test ! -s "$tmp/dead"
grep -q 'could not show the modem notification' "$tmp/log"
check_dead running 70
test ! -e "$tmp/dead"
! grep -q CloseNotification "$tmp/calls"

echo "Modem watcher passed"
