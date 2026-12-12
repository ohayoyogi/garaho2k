#!/bin/sh
# Exercise the backend cache without changing the session cache.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_UI_ROOT=$tmp/ui
mkdir -p "$KYF31_UI_ROOT/etc/bananui"
config=$KYF31_UI_ROOT/etc/bananui/shell.ini
sed -e "s|/run/kyf31-session|$tmp/session-cache|g" \
	-e "s|/run/kyf31-modem-backend|$tmp/backend-cache|g" \
	"$here/../initramfs/kyf31-session" > "$tmp/session"

# Emulate ownership independently of the test runner's uid.
owner=0
stat() {
	case $2:$3 in
	%u:*/etc/bananui/shell.ini) echo "$owner" ;;
	*) command stat "$@" ;;
	esac
}

. "$tmp/session"
test "$UI_MODEM_BACKEND" = wroomd
printf ' [modem]\r\n backend = mm \r\n[other]\nbackend=wroomd\n' > "$config"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = wroomd
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm

for backend in wroomd unknown mm=extra; do
	printf '[modem]\nbackend=mm\n[modem]\nbackend=%s\n' "$backend" > "$config"
	rm "$tmp/backend-cache"
	. "$tmp/session"
	test "$UI_MODEM_BACKEND" = wroomd
done

printf '[modem]\nbackend=mm\n' > "$config"
owner=1100
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = wroomd
owner=0
mv "$config" "$tmp/elsewhere"
ln -s "$tmp/elsewhere" "$config"
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = wroomd
test "$(cat "$tmp/session-cache")" = 'root phoc'

# Check the value inherited by daemons when MM is present or absent.
sed -n '/^ui_runtime$/,/^export BANANUI_MODEM_BACKEND/{p;/^export/q;}' \
	"$here/../initramfs/kyf31-bananui" |
	sed -e "s|/dev/kmsg|$tmp/kmsg|g" -e '/^\. \/bin\/kyf31-wms-routes/d' > "$tmp/export-backend"
R=$KYF31_UI_ROOT
LOG=$tmp
SYS=$tmp
ui_runtime() { :; }
. "$here/../device-tools/kyf31-wms-routes"
uim_kmsg() { echo "$*" > "$tmp/kmsg"; }
UI_MODEM_BACKEND=mm
. "$tmp/export-backend"
sh -ec 'test "$BANANUI_MODEM_BACKEND" = wroomd'
test -s "$tmp/kmsg"
mkdir -p "$R/usr/sbin" "$R/usr/local/sbin"
touch "$R/usr/sbin/ModemManager"
chmod +x "$R/usr/sbin/ModemManager"
# MM alone is not enough: the shim and the bearer helper must be there too.
UI_MODEM_BACKEND=mm
. "$tmp/export-backend"
sh -ec 'test "$BANANUI_MODEM_BACKEND" = wroomd'
for helper in bananui-login1-shim bananui-mm-net; do
	touch "$R/usr/local/sbin/$helper"
	chmod +x "$R/usr/local/sbin/$helper"
done
UI_MODEM_BACKEND=mm
. "$tmp/export-backend"
sh -ec 'test "$BANANUI_MODEM_BACKEND" = mm'
echo "Modem backend selection, independent cache and daemon environment passed"
