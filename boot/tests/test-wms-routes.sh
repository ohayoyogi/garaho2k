#!/bin/sh
# Test save-once, rollback verification and marker retention with no modem.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
R=$tmp/root
store=$R/var/lib/bananui-modem
mkdir -p "$R/var/lib"
. "$here/../device-tools/kyf31-wms-routes"

stat() {
	# Emulate uid 0 for the test directory; still check its actual mode.
	case "$*" in
	'-c %u:%a .') printf '0:%s\n' "$(command stat -c %a .)" ;;
	'-c %u:%a:%h '*) printf '0:%s\n' "$(command stat -c '%a:%h' "$3")" ;;
	*) command stat "$@" ;;
	esac
}

cat > "$tmp/original" <<'ROUTES'
[/dev/wwan0qmi0] Got 2 SMS routes:
  Route #0:
      Message Type: point
     Message Class: 0
      Storage Type: none
    Receipt Action: transfer-only
  Route #1:
      Message Type: point
     Message Class: 1
      Storage Type: none
    Receipt Action: transfer-only
ROUTES
sed 's/transfer-only/store-and-notify/g' "$tmp/original" > "$tmp/changed"
cp "$tmp/original" "$tmp/current"
cat > "$tmp/qmicli" <<'QMI'
#!/bin/sh
[ "$1" != --device-open-sync ] || shift
case "$1" in
--wms-get-routes) cat "$fixture/current" ;;
--wms-set-routes=type=point,class=0,storage=none,receipt-action=transfer-only,type=point,class=1,storage=none,receipt-action=transfer-only)
	case "$restore" in
	ok) sed 's@\[/dev/wwan0qmi0\]@[/dev/cdc-wdm0]@' "$fixture/original" > "$fixture/current" ;;
	mismatch) : ;;
	fail) exit 1 ;;
	esac
	;;
*) exit 1 ;;
esac
QMI
chmod +x "$tmp/qmicli"
wms_qmi() { fixture="$tmp" restore="$restore" "$tmp/qmicli" "$@"; }

restore=fail
wms_routes save
test "$(stat -c %a "$store")" = 700
test -f "$store/routes-changed"
test "$(stat -c %a "$store/wms-routes.wroomd")" = 600
cmp "$tmp/original" "$store/wms-routes.wroomd"
cp "$tmp/changed" "$tmp/current"
wms_routes save
cmp "$tmp/original" "$store/wms-routes.wroomd"

for restore in fail mismatch; do
	if wms_routes restore; then exit 1; fi
	test -f "$store/routes-changed"
done
restore=ok
wms_routes restore
test -f "$store/routes-changed"
# An early reboot can lose the write, so this boot must try again.
cp "$tmp/changed" "$tmp/current"
restore=fail
if wms_routes restore; then exit 1; fi
test -f "$store/routes-changed"
restore=ok
wms_routes restore
test -f "$store/routes-changed"
# Once the modem keeps the routes, get-routes alone clears the marker.
restore=fail
wms_routes restore
test ! -e "$store/routes-changed"
cmp "$tmp/original" "$store/wms-routes.wroomd"

rm "$store/wms-routes.wroomd"
printf 'truncated output\n' > "$tmp/current"
if wms_routes save; then exit 1; fi
test ! -e "$store/wms-routes.wroomd"
test ! -e "$store/routes-changed"
ln -s "$tmp/original" "$store/routes-changed"
if wms_routes save; then exit 1; fi
rm "$store/routes-changed"
rmdir "$store"
ln -s "$tmp" "$store"
if wms_routes save; then exit 1; fi

# Card status as qmicli prints it; the values follow the start-up race seen on the phone.
card() {
	printf '%s\n' "[/dev/wwan0qmi0] Successfully got card status" "Provisioning applications:" \
		"	Primary GW:   $1" "	Primary 1X:   session doesn't exist" "Slot [1]:" \
		"	Card state: '$2'" "	UPIN state: 'not-initialized'" "	Application [1]:" \
		"		Application type:  'usim (2)'" "		Application state: '$3'"
}
card "slot '1', application '1'" present ready | uim_card_ready
card "slot '1', application '1'" present pin1-or-upin-pin-required | uim_card_ready
card "slot '1', application '1'" present puk1-or-upin-puk-required | uim_card_ready
if card "session doesn't exist" present ready | uim_card_ready; then exit 1; fi
if card "slot '1', application '1'" present detected | uim_card_ready; then exit 1; fi
card_rc() { rc=0; card "$@" | uim_card_ready || rc=$?; echo "$rc"; }
test "$(card_rc "session doesn't exist" present detected)" = 1
# No SIM: qmicli prints the slot with no application at all.
absent() {
	printf '%s\n' "[/dev/wwan0qmi0] Successfully got card status" "Provisioning applications:" \
		"	Primary GW:   session doesn't exist" "	Primary 1X:   session doesn't exist" \
		"Slot [1]:" "	Card state: '$1'" "	UPIN state: 'not-initialized'" \
		"		UPIN retries: '0'" "		UPUK retries: '0'"
}
for state in absent error; do
	rc=0; absent "$state" | uim_card_ready || rc=$?; test "$rc" = 3
done
rc=0; printf '' | uim_card_ready || rc=$?; test "$rc" = 1

modem() {
	printf '%s\n' "modem.generic.state                              : $1" \
		"modem.generic.state-failed-reason                : $2"
}
modem failed sim-missing | mm_sim_state
for state in registered locked enabling disabled; do
	rc=0; modem "$state" -- | mm_sim_state || rc=$?; test "$rc" = 1
done
rc=0; modem failed unknown | mm_sim_state || rc=$?; test "$rc" = 1
for state in initializing unknown; do
	rc=0; modem "$state" -- | mm_sim_state || rc=$?; test "$rc" = 2
done
rc=0; printf '' | mm_sim_state || rc=$?; test "$rc" = 2
echo "SMS routes saved once, verified on restoration, and rejected on failure; SIM readiness parsed"
