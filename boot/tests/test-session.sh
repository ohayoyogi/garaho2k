#!/bin/sh
# Exercise the selection cache and fallback with an isolated synthetic root.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_UI_ROOT=$tmp/ui
mkdir -p "$KYF31_UI_ROOT/etc/bananui" "$KYF31_UI_ROOT/home/bananui" \
	"$KYF31_UI_ROOT/usr/bin" "$KYF31_UI_ROOT/usr/sbin" "$KYF31_UI_ROOT/usr/local/sbin"
sed -e "s|/run/kyf31-session|$tmp/cache|g" -e "s|/dev/kmsg|$tmp/kmsg|g" \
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
printf '[session]\nuser=bananui\n' > "$config"
. "$tmp/session"
test "$UI_USER" = root
rm "$tmp/cache"
. "$tmp/session"
test "$UI_USER:$UI_UID:$UI_GID:$UI_HOME:$UI_GROUPS:$UI_SEAT" = bananui:1100:1100:/home/bananui:audio:seatd
printf 'seat=noop\n' >> "$config"
. "$tmp/session"
test "$UI_SEAT" = seatd
rm "$tmp/cache" "$KYF31_UI_ROOT/usr/sbin/seatd"
. "$tmp/session"
test "$UI_GROUPS:$UI_SEAT" = audio,video,input:noop
rm "$tmp/cache"
printf '[session]\nuser=bananui\n' > "$config"
. "$tmp/session"
test "$UI_USER" = root
test -s "$tmp/kmsg"
echo "Session selection, cache and fallback passed"
