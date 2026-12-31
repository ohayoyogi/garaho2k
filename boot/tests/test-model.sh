#!/bin/sh
# SPDX-License-Identifier: MIT
# The phone's name, from the device tree, in the USB strings, MTP and photo names.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
I=$here/../initramfs
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_DT_COMPATIBLE=$tmp/compatible
model_of() {
	sed -n '/^UI_MODEL=/,/^UI_MODEL=\${/p' "$I/kyf31-session" > "$tmp/model"
	( . "$tmp/model"; echo "$UI_MODEL" )
}
expr=$(sed -n 's/.*! (umask 022; sed "\(.*\)" "\$R\/etc\/umtprd\/umtprd.conf".*/\1/p' "$I/kyf31-mtp")
test -n "$expr"
for case in kyf31:KYF31 kyf39:KYF39 none:KYF31; do
	name=${case%:*} want=${case#*:}
	printf 'kyocera,%s\0qcom,msm8909\0' "$name" > "$KYF31_DT_COMPATIBLE"
	[ $name != none ] || printf 'qcom,msm8909\0' > "$KYF31_DT_COMPATIBLE"
	UI_MODEL=$(model_of)
	test "$UI_MODEL" = $want
	UI_HOME=/home/phone
	eval "sed \"$expr\"" < "$I/umtprd.conf" > "$tmp/umtprd"
	grep -q "^product \"$want\"\$" "$tmp/umtprd"
	grep -q "^serial \"$want\"\$" "$tmp/umtprd"
	grep -q "^storage \"/home/phone/.local/share/bananui-utils/files\" \"$want\" \"rw\"\$" "$tmp/umtprd"
	grep -q '^storage "/home/phone/Pictures" "Pictures" "rw"$' "$tmp/umtprd"
	model=${name#none}
	line=$(sed -n 's|^\(echo .* mainline"\) > \$G/strings/0x409/product$|\1|p' "$I/init")
	test "$(eval "$line")" = "$want mainline"
done
rm "$KYF31_DT_COMPATIBLE"
test "$(model_of)" = KYF31
test "$(grep -c '${UI_MODEL}_$stamp\.jpg' "$I/kyf31-appbridge")" = 2
echo "USB, MTP and photo names follow the device tree"
