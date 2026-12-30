#!/bin/sh
# SPDX-License-Identifier: MIT
# Run the loopback block in isolation. Never change the host's interfaces.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")/../initramfs" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
sed -n '/^say()/,/^\[ -d \$R\/usr /p' "$src/kyf31-services" |
	sed '1d;$d;s|/init|./init|g' > block
run() {
	: > calls
	: > log
	busybox ash -ec '
		status=$1
		grep() { busybox grep "$@"; }
		ip() { echo "$*" >> calls; return "$status"; }
		say() { echo "$*" >> log; }
		. ./block
		echo continued
	' sh "${1:-0}" > result
	test "$(cat result)" = continued
	test "$(cat calls)" = "link set lo up"
}

cp "$src/init" init
run
test ! -s log
run 1
grep -q 'cannot bring up lo' log

# Mixed and legacy images still bring up lo, with a warning.
echo 'telnetd -l /bin/sh -b old-address' >> init
run
grep -q 'WARNING: .*telnetd without kyf31-usbtelnet' log
printf '%s\n' '# kyf31-usbtelnet' '  telnetd -b old-address' > init
run
grep -q 'WARNING: .*telnetd without kyf31-usbtelnet' log
echo '# telnetd -b old-address' > init
run
test ! -s log
rm init
run
test ! -s log

awk '
	/^[[:space:]]*kyf31-services / { sync = $NF != "&" }
	/^[[:space:]]*kyf31-ui / { seen = sync }
	END { exit !seen }
' "$src/init"
echo "Loopback startup and legacy telnet warning passed"
