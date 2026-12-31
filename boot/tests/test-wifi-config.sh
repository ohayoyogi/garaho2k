#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^wifi_prepare_config() (/,/^)/p' "$here/../initramfs/kyf31-net" > "$tmp/prepare.sh"
. "$tmp/prepare.sh"

mkdir "$tmp/fresh" "$tmp/migrate"
fresh=$tmp/fresh/wifi/wpa_supplicant.conf
old=$tmp/migrate/wpa_supplicant.conf
new=$tmp/migrate/wifi/wpa_supplicant.conf
wifi_prepare_config "$tmp/fresh"
printf '%s\n' 'ctrl_interface=/run/wpa_supplicant' 'update_config=1' > "$tmp/expected"
cmp "$fresh" "$tmp/expected"
test "$(stat -c %a "$fresh")" = 600
test "$(stat -c %a "$(dirname "$fresh")")" = 700
test "$(stat -c %u "$(dirname "$fresh")")" = "$(id -u)"
cat > "$old" <<'CONF'
ctrl_interface=DIR=/run/wpa_supplicant GROUP=root
# example
network={
	ssid="Example-Home"
	psk="example-pass-1234"
}
CONF
cp "$old" "$tmp/original"
wifi_prepare_config "$tmp/migrate"
{ printf '%s\n' 'update_config=1'; cat "$tmp/original"; } > "$tmp/expected"
cmp "$new" "$tmp/expected"
cmp "$old" "$tmp/original"
printf '%s\n' '# edit saved by the supplicant' >> "$new"
cp "$new" "$tmp/expected"
wifi_prepare_config "$tmp/migrate"
cmp "$new" "$tmp/expected"
printf '%s\n' 'update_config=0' >> "$new"
wifi_prepare_config "$tmp/migrate"
cmp "$new" "$tmp/expected"
echo 'Wi-Fi configuration tests passed'
