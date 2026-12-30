#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise the backend cache without changing the session cache.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_UI_ROOT=$tmp/ui
mkdir -p "$KYF31_UI_ROOT/etc/bananui"
config=$KYF31_UI_ROOT/etc/bananui/shell.ini
sed -e "s|/run/kyf31-session|$tmp/session-cache|g" \
	-e "s|/run/kyf31-modem-backend|$tmp/backend-cache|g" -e "s|/dev/kmsg|$tmp/kmsg|g" \
	-e "s|/proc/cmdline|$tmp/cmdline|g" "$here/../initramfs/kyf31-session" > "$tmp/session"
: > "$tmp/cmdline"

# Emulate ownership independently of the test runner's uid.
owner=0
stat() {
	case $2:$3 in
	%u:*/etc/bananui/shell.ini) echo "$owner" ;;
	*) command stat "$@" ;;
	esac
}

. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm
printf ' [modem]\r\n backend = wroomd \r\n[other]\nbackend=mm\n' > "$config"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = wroomd

# The last key wins; anything but wroomd means the default, MM.
for case in wroomd:wroomd mm:mm unknown:mm mm=extra:mm wroomd=extra:mm; do
	printf '[modem]\nbackend=wroomd\n[modem]\nbackend=%s\n' "${case%:*}" > "$config"
	rm "$tmp/backend-cache"
	. "$tmp/session"
	test "$UI_MODEM_BACKEND" = "${case##*:}"
done

# Only a root-owned regular file may choose; otherwise the default applies.
printf '[modem]\nbackend=wroomd\n' > "$config"
owner=1100
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm
owner=0
mv "$config" "$tmp/elsewhere"
ln -s "$tmp/elsewhere" "$config"
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm
test "$(cat "$tmp/session-cache")" = 'root labwc'
# kyf31.nocell wins over the configuration: no daemon drives the modem.
echo 'panic=5 kyf31.nocell' > "$tmp/cmdline"
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = none
: > "$tmp/cmdline"
rm "$tmp/backend-cache"
. "$tmp/session"
test "$UI_MODEM_BACKEND" = mm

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
# none needs no MM and does not fall back to wroomd, even with broken SMS routes.
mkdir "$R/var" "$R/var/lib" "$R/var/lib/bananui-modem"
UI_MODEM_BACKEND=none
. "$tmp/export-backend"
sh -ec 'test "$BANANUI_MODEM_BACKEND" = none'
test -z "$route_error"
rm -r "$R/var"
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

# Exercise the boot and recovery call sites on fake ports. Keep the real
# ui_cat and qmi wrappers so the test sees credentials and proxy options.
sed -n '/^requested_backend=/,/^\[ -n "\$rp" .*wwan_up$/p' "$here/../kyf31-modem.sh" |
	sed -e "s|/dev/wwan0qmi0|$tmp/port|g" -e "s|/run/kyf31-modem-ready|$tmp/ready|g" \
	    -e '/^	\. \/bin\/kyf31-wms-routes/d' > "$tmp/up"
sed -n '/# after a modem restart/,/^[[:space:]]*fi$/p' "$here/../kyf31-modem.sh" |
	sed "s|/dev/wwan0qmi0|$tmp/port|g" > "$tmp/recover"
unset XDG_CONFIG_HOME
say() { :; }
timeout() {
	case "$*" in
	*" /usr/bin/head "*)
		echo "$*" >> "$tmp/reads"
		for path do :; done
		cat "$R$path" ;;
	*" /usr/bin/qmicli "*)
		echo "$*" >> "$tmp/qmi"
		case "$*" in *--dpm-open-port=*) touch "$tmp/port" ;; esac ;;
	*) return 1 ;;
	esac
}
check_mode() {
	test -f "$tmp/ready"
	test "$(grep -c -- --wda-set-data-format "$tmp/qmi")" = 1
	arg=$(sed -n 's/.* \(--dms-set-operating-mode=.*\)$/\1/p' "$tmp/qmi")
	echo "uid=$UI_UID $1 $arg"
	test "$arg" = "--dms-set-operating-mode=$2"
	: > "$tmp/qmi"
	rm "$tmp/ready" "$tmp/port"
}
rp=$tmp
echo running > "$rp/state"
rm "$config"
printf '[modem]\nbackend=mm\n[radio]\nairplane=true\n' > "$config"
echo mm > "$tmp/backend-cache"
for seat in root seatd; do
	echo "$seat phoc" > "$tmp/session-cache"
	. "$tmp/session"
	ui_runtime() { :; }
	mkdir -p "$R$UI_HOME/.config/bananui"
	user=$R$UI_HOME/.config/bananui/shell.ini
	: > "$tmp/reads"
	: > "$tmp/qmi"
	. "$tmp/up"
	check_mode boot low-power
	# A user file replaces the entire system file, even without a radio key.
	printf '[other]\nairplane=true\n' > "$user"
	wwan_up
	check_mode override online
	printf '[radio]\nairplane=false\n [radio] \r\n airplane = true \r\n[other]\nairplane=false\n' > "$user"
	had=1
	. "$tmp/recover"
	check_mode recovery low-power
	chmod -x "$R/usr/local/sbin/bananui-login1-shim"
	. "$tmp/up"
	test "$UI_MODEM_BACKEND" = wroomd
	if grep -q 'qmicli -p ' "$tmp/qmi"; then exit 1; fi
	check_mode missing-shim low-power
	chmod +x "$R/usr/local/sbin/bananui-login1-shim"
	UI_MODEM_BACKEND=mm
	chmod -x "$R/usr/sbin/ModemManager"
	. "$tmp/up"
	. "$tmp/export-backend"
	test "$BANANUI_MODEM_BACKEND" = wroomd
	check_mode missing-MM low-power
	chmod +x "$R/usr/sbin/ModemManager"
	grep -q " -- $UI_HOME/.config/bananui/shell.ini$" "$tmp/reads"
	test "$(grep -c ' -- /etc/bananui/shell.ini$' "$tmp/reads")" = 1
	if [ "$seat" = seatd ]; then
		test "$(grep -c 'setpriv --reuid 1100 --regid 1100 --groups audio ' "$tmp/reads")" = 6
	else
		if grep -q setpriv "$tmp/reads"; then exit 1; fi
	fi
	. "$tmp/up"
	check_mode default-wroomd online
	# kyf31.nocell: low power even with airplane mode off, without the MM proxy.
	printf '[radio]\nairplane=false\n' > "$user"
	UI_MODEM_BACKEND=none
	. "$tmp/up"
	test "$UI_MODEM_BACKEND" = none
	if grep -q 'qmicli -p ' "$tmp/qmi"; then exit 1; fi
	check_mode nocell low-power
	had=1
	. "$tmp/recover"
	check_mode nocell-recovery low-power
done
