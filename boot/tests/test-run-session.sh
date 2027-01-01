#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise the launcher without booting, mounting or changing credentials.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
script=$here/../initramfs/kyf31-bananui
R=$tmp/ui
session_pid=$tmp/session.pid
scale=1.5
config_dir=/usr/local/share/bananui/labwc
mkdir -p "$tmp/bin" "$R/usr/bin" "$R$config_dir"
export trace="$tmp/trace"
export XDG_RUNTIME_DIR=/run/bananui

cat > "$tmp/bin/stub" <<'STUB'
#!/bin/sh
set -eu
test "${MESA_SHADER_CACHE_MAX_SIZE:-}" = 32M
name=${0##*/}
stubs=${0%/*}
printf '%s\n' "$name" "$@" >> "$trace"
case $name in
unshare)
	# Model the final chroot in the namespace helper.
	shift 3
	exec "$stubs/chroot" . "$@"
	;;
chroot)
	if [ "$2" = /usr/bin/setpriv ]; then
		shift 2
		exec "$stubs/setpriv" "$@"
	fi
	;;
esac
printf 'runtime=%s\nseat=%s\noutput=%s\nscale=%s\ncursor=%s\n' \
	"$XDG_RUNTIME_DIR" "$LIBSEAT_BACKEND" "${BANANUI_LABWC_OUTPUT:-}" \
	"${BANANUI_LABWC_SCALE:-}" "${LABWC_HIDE_CURSOR_AT_START:-}" >> "$trace"
STUB
chmod +x "$tmp/bin/stub"
for name in unshare chroot setpriv; do
	ln -s stub "$tmp/bin/$name"
done
# Some BusyBox builds prefer their own applets ahead of PATH.
chroot() { "$tmp/bin/chroot" "$@"; }
setsid() {
	printf '%s\n' setsid "$1" >> "$trace"
	test "$1" = unshare
	shift
	"$tmp/bin/unshare" "$@"
}

# Extract the launcher and its check of the files so the test runs production code
# without the boot-time device setup or shutdown handlers.
sed -n '/ui_exec/q; /^export MESA_SHADER_CACHE_MAX_SIZE=/p' "$script" > "$tmp/cache"
sed -n '/^labwc_config=/,/^}$/p' "$script" > "$tmp/files"
sed -n '/^run_session() {$/,/^}$/p' "$script" > "$tmp/run"
. "$tmp/run"
. "$tmp/files"
unset BANANUI_LABWC_OUTPUT BANANUI_LABWC_SCALE LABWC_HIDE_CURSOR_AT_START
LOG=$tmp/log
mkdir -p "$LOG" "$R/usr/local/libexec"
for file in usr/local/libexec/bananui-shell usr/bin/labwc usr/bin/wlr-randr "${config_dir#/}/start.sh"; do
	touch "$R/$file"
	chmod +x "$R/$file"
done
touch "$R$config_dir/rc.xml"

check_run() {
	: > "$trace"
	# The production pipeline runs the function in a subshell too.
	(run_session) 2> "$tmp/stderr"
	test ! -e "$session_pid"
	{
		if [ "$UI_UID" = 0 ]; then
			printf '%s\n' chroot "$R"
		else
			printf '%s\n' setsid unshare unshare -m /bin/kyf31-uins "$R"
			printf '%s\n' /usr/bin/setpriv --reuid 1100 --regid 1100 --groups audio \
				--inh-caps=-all --ambient-caps=-all "$@"
			printf '%s\n' chroot . /usr/bin/setpriv --reuid 1100 --regid 1100 --groups audio \
				--inh-caps=-all --ambient-caps=-all "$@"
			printf '%s\n' setpriv --reuid 1100 --regid 1100 --groups audio \
				--inh-caps=-all --ambient-caps=-all
		fi
		printf '%s\n' "$@" 'runtime=/run/bananui' "seat=$LIBSEAT_BACKEND"
		printf '%s\n' 'output=DSI-1' 'scale=1.5' 'cursor=1'
	} > "$tmp/expected"
	diff -u "$tmp/expected" "$trace"
}

for UI_UID in 0 1100; do
	UI_GID=$UI_UID UI_GROUPS=audio
	unset MESA_SHADER_CACHE_MAX_SIZE
	. "$tmp/cache"
	export LIBSEAT_BACKEND=noop
	[ "$UI_UID" = 0 ] || LIBSEAT_BACKEND=seatd
	check_files 2> "$tmp/stderr"
	test ! -s "$tmp/stderr"
	check_run /usr/bin/dbus-run-session -- /usr/bin/labwc \
		-C "$config_dir" -S "$config_dir/start.sh"
	test ! -s "$tmp/stderr"
done

# Without one of these the UI does not start, and both logs name the file.
for file in /usr/local/libexec/bananui-shell /usr/bin/labwc "$config_dir/start.sh"; do
	mv "$R$file" "$tmp/missing"
	: > "$LOG/bananui.log"
	if check_files 2> "$tmp/stderr"; then
		echo "started without $file" >&2
		exit 1
	fi
	test "$(cat "$tmp/stderr")" = "kyf31-bananui: $file is missing; the UI cannot start"
	cmp "$tmp/stderr" "$LOG/bananui.log"
	mv "$tmp/missing" "$R$file"
done
# Without one of these it starts, with a warning.
for file in /usr/bin/wlr-randr "$config_dir/rc.xml"; do
	mv "$R$file" "$tmp/missing"
	check_files 2> "$tmp/stderr"
	test "$(cat "$tmp/stderr")" = "kyf31-bananui: $file is missing; the screen may look wrong"
	mv "$tmp/missing" "$R$file"
done

echo "Session launch arguments, environment and missing files passed"
