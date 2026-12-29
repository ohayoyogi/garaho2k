#!/bin/sh
# SPDX-License-Identifier: MIT
# What a confined program can and cannot do to files. Usage: confine.sh bananui-emu-confine
set -eu
confine=$1
"$confine" --check || exit 77
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
mkdir "$t/home" "$t/home/state" "$t/home/Pictures" "$t/ro"
echo photo > "$t/home/Pictures/photo"
echo text > "$t/ro/file"
# A way out that a file manager would follow
ln -s "$t/home/Pictures" "$t/home/state/link"
cd /
run() {
	"$confine" -w "$t/home/state" -w /dev/null -r "$t/ro" -r /usr -r /bin -r /lib -r /lib64 \
		-r /etc -r "$t/missing" -- "$@" 2>/dev/null
}
denied() {
	if run "$@"; then echo "allowed: $*" >&2; exit 1; fi
}
# Inside: everything
run sh -c "echo a > '$t/home/state/a' && mkdir '$t/home/state/d' &&
	mv '$t/home/state/a' '$t/home/state/d/b' && cat '$t/home/state/d/b' > /dev/null &&
	rm '$t/home/state/d/b'"
run cat "$t/ro/file" > /dev/null
# Outside: nothing, directly, through a link, or from a child
denied cat "$t/home/Pictures/photo"
denied ls "$t/home/Pictures"
denied ls "$t/home/state/link/"
denied sh -c "echo x > '$t/home/Pictures/new'"
denied sh -c "echo x > '$t/home/state/link/photo'"
denied sh -c ": > '$t/home/Pictures/photo'"
denied rm "$t/home/Pictures/photo"
denied mv "$t/home/Pictures/photo" "$t/home/state/photo"
denied mv "$t/home/state/link/photo" "$t/home/state/link/other"
denied mkdir "$t/home/new"
denied ln "$t/home/Pictures/photo" "$t/home/state/hard"
denied sh -c "sh -c 'rm $t/home/Pictures/photo'"
# Named only for reading
denied sh -c "echo x > '$t/ro/file'"
denied rm "$t/ro/file"
[ "$(cat "$t/home/Pictures/photo")" = photo ]
[ "$(ls "$t/home/Pictures")" = photo ]
[ "$(cat "$t/ro/file")" = text ]
echo "confine OK"
