#!/bin/sh
# SPDX-License-Identifier: MIT
# However bananui-emu is ended, nothing of it stays: no process, not even its D-Bus daemon,
# and no runtime directory. The phone's programs are stand-ins here; dbus-run-session and the
# file limits are real. Usage: exit.sh bananui-emu-confine
set -eu
confine=$1
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
command -v dbus-run-session > /dev/null && command -v setsid > /dev/null || exit 77
t=$(mktemp -d)
# Processes with this test's directory in their environment
ours() {
	for p in /proc/[0-9]*; do
		[ "${p#/proc/}" != "$$" ] || continue
		cat "$p/environ" 2> /dev/null | tr '\0' '\n' | grep -q "^XDG_RUNTIME_DIR=$t/run/bananui-emu" || continue
		echo "${p#/proc/} $(cat "$p/comm" 2> /dev/null || :)"
	done
}
cleanup() {
	ours | while read -r pid _; do kill "$pid" 2> /dev/null || :; done
	rm -r "$t"
}
trap cleanup EXIT
mkdir "$t/bin" "$t/home" "$t/run"
chmod 700 "$t/run"
cat > "$t/bin/stand-in" << 'EOF'
#!/bin/sh
case "$*" in *--help*) echo '  -S, --session'; exit 0 ;; esac
exec sleep 60
EOF
# The compositor only has its socket; of the windows, the one named in CLOSE is closed.
cat > "$t/bin/labwc" << 'EOF'
#!/bin/sh
case "$*" in *--help*) echo '  -S, --session'; exit 0 ;; esac
exec python3 -c 'import os, socket, time
s = socket.socket(socket.AF_UNIX); s.bind(os.environ["XDG_RUNTIME_DIR"] + "/wayland-0"); time.sleep(60)'
EOF
cat > "$t/bin/bananui-emu-keypad" << 'EOF'
#!/bin/sh
case ${1:-window} in
--probe) exit 0 ;;
--wait-closed) [ "$CLOSE" = screen ] || exec sleep 60 ;;
window) [ "$CLOSE" = keys ] || exec sleep 60 ;;
esac
sleep 3
EOF
# One that starts something which hangs and does not listen to TERM
cat > "$t/bin/bananui-smsd" << 'EOF'
#!/bin/sh
(trap '' TERM; exec sleep 60) &
exec sleep 60
EOF
# The fake modem is not there to be waited for.
printf '#!/bin/sh\n' > "$t/bin/gdbus"
chmod +x "$t/bin/gdbus" "$t/bin/stand-in" "$t/bin/labwc" "$t/bin/bananui-emu-keypad" "$t/bin/bananui-smsd"
for f in bananui-shell bananui-emu-modem-mm wlr-randr; do
	ln -s stand-in "$t/bin/$f"
done
ln -s "$(readlink -f "$confine")" "$t/bin/bananui-emu-confine"

start() {
	env --default-signal=INT PATH="$t/bin:$PATH" HOME="$t/home" XDG_RUNTIME_DIR="$t/run" \
		XDG_DATA_HOME= BANANUI_EMU_HOME= BANANUI_SYS_DIR="$t/run" WAYLAND_DISPLAY=none \
		setsid "$here/../bananui-emu" "$@" > "$t/log" 2>&1 &
	pid=$!
}
nothing_left() {
	sleep 0.5
	left=$(ours; ls "$t/run")
	[ -z "$left" ] || { printf 'left after %s:\n%s\n' "$1" "$left" >&2; exit 1; }
	echo "$1 OK"
}
for signal in HUP INT TERM; do
	# The whole process group, as a terminal does it. A shell started in the background
	# ignores INT, so setsid makes a new group and env resets the signal.
	start --headless
	n=0
	until ours | grep -q dbus-daemon && [ -s "$t"/run/bananui-emu.*/session-pid ]; do
		n=$((n + 1))
		[ "$n" -lt 100 ] || { cat "$t/log" >&2; echo "did not start" >&2; exit 1; }
		sleep 0.1
	done
	sleep 1
	# Nothing else may get the terminal's signals: services that the bus starts have the
	# default action for them again, whatever their parent does.
	ps -o pid=,pgid=,comm= -g "$pid" | while read -r p g c; do
		[ "$g" != "$pid" ] || [ "$p" = "$pid" ] || [ "$c" = sleep ] || echo "$c"
	done > "$t/group"
	[ ! -s "$t/group" ] || { echo "in the terminal's process group:" >&2; cat "$t/group" >&2; exit 1; }
	kill -s "$signal" -- "-$pid"
	wait "$pid" || :
	nothing_left "$signal"
done
# A signal while it starts, before the session has told its process number
for delay in 0.005 0.01 0.015 0.02 0.025 0.03 0.04 0.05 0.1; do
	for signal in HUP INT; do
		start --headless
		sleep "$delay"
		kill -s "$signal" -- "-$pid" 2> /dev/null || kill -s "$signal" "$pid"
		wait "$pid" || :
		nothing_left "$signal after $delay s"
	done
done
# A signal when mktemp has made the directory but not named it yet. The stand-in makes that
# moment long enough to hit.
cat > "$t/bin/mktemp" << 'EOF'
#!/bin/sh
d=$(PATH=${PATH#*:} mktemp "$@") || exit 1
sleep 0.3
echo "$d"
EOF
chmod +x "$t/bin/mktemp"
for signal in HUP INT TERM; do
	start --headless
	n=0
	until [ -n "$(ls "$t/run")" ]; do
		n=$((n + 1))
		[ "$n" -lt 100 ] || { cat "$t/log" >&2; echo "made no directory" >&2; exit 1; }
		sleep 0.01
	done
	kill -s "$signal" -- "-$pid"
	wait "$pid" || :
	nothing_left "$signal while mktemp runs"
done
rm "$t/bin/mktemp"
closes() {
	what=$1; shift
	start "$@"
	n=0
	while kill -0 "$pid" 2> /dev/null; do
		n=$((n + 1))
		[ "$n" -lt 150 ] || { cat "$t/log" >&2; echo "goes on after: $what" >&2; exit 1; }
		sleep 0.1
	done
	wait "$pid" || :
	nothing_left "$what"
}
CLOSE=keys; export CLOSE
closes 'closed window'
closes 'closed keys of two windows' --two-windows
CLOSE=screen
closes 'closed screen of two windows' --two-windows
closes 'closed screen without keys' --no-keypad
