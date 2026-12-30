#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise the initramfs request readers and first-boot copy without booting the UI.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

for script in kyf31-bananui kyf31-appbridge; do
	sed -n '/^read_request() {$/,/^}$/p' "$here/../initramfs/$script" > "$tmp/reader"
	mkfifo "$tmp/requests"
	{
		printf 'suspend\nshoot %064d\n' 0
		printf '%0128d\n' 0
		printf 'reboot%020090dmtp 1\n' 0
		printf 'reb\000oot\nmtp 0\n'
		printf 'poweroff'
	} > "$tmp/requests" &
	writer=$!
	busybox ash -ec '
		. "$1"
		while read_request; do
			[ -z "$line" ] || printf "%s\n" "$line"
		done
	' sh "$tmp/reader" < "$tmp/requests" > "$tmp/actual"
	wait "$writer"
	printf 'suspend\nshoot %064d\nmtp 0\n' 0 > "$tmp/expected"
	cmp "$tmp/expected" "$tmp/actual"
	rm "$tmp/requests"
done
echo "Bounded FIFO readers passed"

# Run only the copy block, substituting a fake system directory and a user shell.
sed -n '/^	# An unusable user directory/,/^	.*cannot initialize user configuration/p' \
	"$here/../initramfs/kyf31-bananui" |
	sed "s|/etc/bananui|$tmp/system|g" > "$tmp/copy-config"
export HOME=$tmp/home
mkdir -p "$tmp/system" "$HOME/.config"
for f in shell.ini home.ini audio.ini; do
	echo "$f" > "$tmp/system/$f"
done
ui_exec() { "$@"; }
echo blocked > "$HOME/.config/bananui"
(
	. "$tmp/copy-config"
	echo continued
) > "$tmp/result" 2> "$tmp/warning"
test "$(cat "$tmp/result")" = continued
grep -q 'cannot initialize user configuration' "$tmp/warning"
test "$(cat "$HOME/.config/bananui")" = blocked
rm "$HOME/.config/bananui"
mkdir "$HOME/.config/bananui"
echo existing > "$HOME/.config/bananui/home.ini"
. "$tmp/copy-config"
test "$(cat "$HOME/.config/bananui/home.ini")" = existing
for f in shell.ini audio.ini; do
	cmp "$tmp/system/$f" "$HOME/.config/bananui/$f"
done
echo "User configuration copy and startup after a copy failure passed"
