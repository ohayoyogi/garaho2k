#!/bin/sh
# Run the loopback block in isolation. Never change the host's interfaces.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")/../initramfs" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
sed -n '/^say()/,/^\[ -d \$R\/usr /p' "$src/kyf31-services" |
	sed '1d;$d;s|/bin/kyf31-usbtelnet|./wrapper|g;s|/init|./init|g;
	     s|/proc/cmdline|./cmdline|g;s|/data/local/kyf31/wpa_supplicant.conf|./wifi|g' > block
run() {
	: > calls
	: > log
	busybox ash -ec '
		status=$1
		awk() { busybox awk "$@"; }
		ip() { echo "$*" >> calls; return "$status"; }
		say() { echo "$*" >> log; }
		. ./block
		echo continued
	' sh "${1:-0}" > result
	test "$(cat result)" = continued
}
blocked() {
	run
	test ! -s calls
	grep -q 'leaving lo down' log
}

cp "$src/init" init
blocked   # missing wrapper
touch wrapper
chmod +x wrapper
expect_up() {
	run
	test "$(cat calls)" = "link set lo up"
	test ! -s log
}
echo kyf31.nowifi > cmdline
expect_up
: > cmdline
expect_up
echo configured > wifi
expect_up
run 1
test "$(cat calls)" = "link set lo up"
grep -q 'cannot bring up lo' log

sed 's/kyf31-usbtelnet usb0/kyf31-usbtelnet other/' "$src/init" > init
blocked
awk '$1 == "kyf31-usbtelnet" { $5 = $3 } { print }' "$src/init" > init
blocked
cp "$src/init" init
echo 'telnetd -b old-address' >> init
blocked
printf '%s\n' '# kyf31-usbtelnet' 'telnetd -b old-address' > init
blocked
: > init
blocked
rm init
blocked 2>/dev/null
awk '
	/^[[:space:]]*kyf31-services / { sync = $NF != "&" }
	/^[[:space:]]*kyf31-ui / { seen = sync }
	END { exit !seen }
' "$src/init"
echo "Loopback startup and USB telnet guard passed"
