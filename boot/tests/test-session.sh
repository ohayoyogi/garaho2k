#!/bin/sh
# Exercise the selection cache and fallback with an isolated synthetic root.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_UI_ROOT=$tmp/ui
mkdir -p "$KYF31_UI_ROOT/etc/bananui" "$KYF31_UI_ROOT/home/bananui" \
	"$KYF31_UI_ROOT/usr/bin" "$KYF31_UI_ROOT/usr/sbin" "$KYF31_UI_ROOT/usr/local/sbin"
sed -e "s|/run/kyf31-session|$tmp/cache|g" -e "s|/run/kyf31-modem-backend|$tmp/backend-cache|g" -e "s|/dev/kmsg|$tmp/kmsg|g" \
	"$here/../initramfs/kyf31-session" > "$tmp/session"
# The sandbox maps a single UID, so emulate only the ownership checks.
stat() {
	case $2:$3 in
	%u:*/home/bananui) echo 1100 ;;
	%u:*/etc/bananui/shell.ini) echo 0 ;;
	*) command stat "$@" ;;
	esac
}
echo 'bananui:x:1100:1100::/home/bananui:/usr/sbin/nologin' > "$KYF31_UI_ROOT/etc/passwd"
printf 'audio:x:29:\nvideo:x:44:\ninput:x:105:\n' > "$KYF31_UI_ROOT/etc/group"
config=$KYF31_UI_ROOT/etc/bananui/shell.ini
for f in usr/bin/setpriv usr/sbin/seatd usr/local/sbin/bananui-sysd; do
	touch "$KYF31_UI_ROOT/$f"
	chmod +x "$KYF31_UI_ROOT/$f"
done

. "$tmp/session"
test "$UI_USER:$UI_UID:$UI_GID:$UI_HOME:$UI_SEAT" = root:0:0:/root:noop
test "$UI_COMPOSITOR" = labwc
printf '[session]\nuser=bananui\ncompositor=phoc\n' > "$config"
. "$tmp/session"
test "$UI_USER:$UI_COMPOSITOR" = root:labwc
rm "$tmp/cache"
. "$tmp/session"
test "$UI_USER:$UI_UID:$UI_GID:$UI_HOME:$UI_GROUPS:$UI_SEAT" = bananui:1100:1100:/home/bananui:audio:seatd
test "$UI_COMPOSITOR" = phoc
printf 'seat=noop\ncompositor=labwc\n' >> "$config"
. "$tmp/session"
test "$UI_SEAT:$UI_COMPOSITOR" = seatd:phoc
rm "$tmp/cache" "$KYF31_UI_ROOT/usr/sbin/seatd"
. "$tmp/session"
test "$UI_GROUPS:$UI_SEAT:$UI_COMPOSITOR" = audio,video,input:noop:labwc
rm "$tmp/cache"
printf '[session]\nuser=bananui\ncompositor=labwc\n' > "$config"
. "$tmp/session"
test "$UI_USER:$UI_COMPOSITOR" = root:labwc
test -s "$tmp/kmsg"
touch "$KYF31_UI_ROOT/usr/sbin/seatd"
chmod +x "$KYF31_UI_ROOT/usr/sbin/seatd"

check_selection() {
	rm -f "$tmp/cache"
	. "$tmp/session"
	actual=$UI_USER:$UI_SEAT:$UI_COMPOSITOR
	if [ "$actual" != "$1" ]; then
		cat "$config" >&2
		echo "Expected $1, got $actual" >&2
		exit 1
	fi
}

# Cover every permutation and subset, with conflicting keys in another section.
for order in 'user seat compositor' 'user compositor seat' 'seat user compositor' \
	     'seat compositor user' 'compositor user seat' 'compositor seat user'; do
	for user in '' bananui; do
		for seat in '' noop; do
			for compositor in '' labwc phoc; do
				{
					printf '[session]\r\n  # user=root\r\n  ; seat=seatd\r\n'
					for key in $order; do
						case $key in
						user) value=$user ;;
						seat) value=$seat ;;
						compositor) value=$compositor ;;
						esac
						[ -z "$value" ] || printf '  %s \t=  %s \r\n' "$key" "$value"
					done
					printf '[other]\r\nuser=root\r\nseat=seatd\r\ncompositor=%s\r\n' \
						"$([ "$compositor" = phoc ] && echo labwc || echo phoc)"
				} > "$config"
				expected_seat=${seat:-seatd}
				[ -n "$user" ] || expected_seat=noop
				check_selection "${user:-root}:$expected_seat:${compositor:-labwc}"
			done
		done
	done
done

cat > "$config" <<'EOF'
[session]
user=root
user=bananui
seat=seatd
seat=noop
compositor=phoc
compositor=labwc
EOF
check_selection bananui:noop:labwc

cat >> "$config" <<'EOF'
[other]
user=root
compositor=phoc
[session]
compositor=phoc
EOF
check_selection bananui:noop:phoc

printf '[session]\nuser=unknown\nseat=noop\ncompositor=labwc\n' > "$config"
check_selection root:noop:labwc
printf '[session]\nuser=bananui\nseat=unknown\ncompositor=labwc\n' > "$config"
check_selection bananui:seatd:labwc
printf '[session]\nuser=bananui\nseat=noop\ncompositor=phoc=extra\n' > "$config"
check_selection bananui:noop:labwc
echo "Session selection, cache and fallback passed"
