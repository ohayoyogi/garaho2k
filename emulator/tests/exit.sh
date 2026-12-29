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
chmod +x "$t/bin/stand-in"
for f in bananui-shell bananui-emu-modem bananui-smsd labwc wlr-randr; do
	ln -s stand-in "$t/bin/$f"
done
ln -s "$(readlink -f "$confine")" "$t/bin/bananui-emu-confine"

for signal in HUP INT TERM; do
	# The whole process group, as a terminal does it. A shell started in the background
	# ignores INT, so setsid makes a new group and env resets the signal.
	env --default-signal=INT PATH="$t/bin:$PATH" HOME="$t/home" XDG_RUNTIME_DIR="$t/run" \
		XDG_DATA_HOME= BANANUI_EMU_HOME= BANANUI_SYS_DIR="$t/run" \
		setsid "$here/../bananui-emu" --headless --modem-backend wroomd > "$t/log" 2>&1 &
	pid=$!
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
	sleep 0.5
	left=$(ours; ls "$t/run")
	[ -z "$left" ] || { printf 'left after %s:\n%s\n' "$signal" "$left" >&2; exit 1; }
	echo "$signal OK"
done
