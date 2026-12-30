#!/bin/sh
# SPDX-License-Identifier: MIT
# Check that ui_x11_dir leaves a root-owned 1777 /tmp/.X11-unix and never
# changes anything through a link the UI user planted there.
# As root the entries get their real owners; otherwise ownership is emulated.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^ui_x11_dir() {/,/^}/p' "$here/../initramfs/kyf31-session" > "$tmp/x11.sh"
. "$tmp/x11.sh"

root=$tmp/ui
x11=$root/tmp/.X11-unix
mkdir -p "$root/tmp" "$tmp/secret"
chmod 0755 "$tmp" "$root"
chmod 1777 "$root/tmp"
chmod 0700 "$tmp/secret"

if [ "$(id -u)" = 0 ]; then
	as_user() { setpriv --reuid 1100 --regid 1100 --clear-groups "$@"; }
	owner() { command stat -c %u "$1"; }
else
	# A single UID: record the inode of the entry the "user" made.
	as_user() { "$@"; command stat -c %i "$x11" > "$tmp/user-owned"; }
	owner() {
		if [ "$(command stat -c %i "$1" 2>/dev/null)" = "$(cat "$tmp/user-owned" 2>/dev/null)" ]; then
			echo 1100
		else
			echo 0
		fi
	}
	stat() { [ "$1:$2" = "-c:%u" ] && owner "$3" || command stat "$@"; }
fi

reset() { rm -rf "$x11" "$x11".stale.*; rm -f "$tmp/user-owned"; }
expect_ok() {
	test ! -L "$x11"
	test -d "$x11"
	test "$(command stat -c %a "$x11")" = 1777
	test "$(owner "$x11")" = 0
	test "$(command stat -c %a "$tmp/secret")" = 700
	echo "ok: $1"
}

reset; ui_x11_dir "$root"; expect_ok missing
reset; mkdir -m 0755 "$x11"; ui_x11_dir "$root"; expect_ok "root-owned 0755"
reset; as_user mkdir -m 0700 "$x11"; ui_x11_dir "$root"; expect_ok "user's directory"
ls -d "$x11".stale.* >/dev/null
reset; as_user ln -s "$tmp/secret" "$x11"; ui_x11_dir "$root"; expect_ok "symlink to another directory"
reset; touch "$x11"; ui_x11_dir "$root"; expect_ok "regular file"
echo "X11 socket directory passed"
