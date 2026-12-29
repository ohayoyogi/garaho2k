#!/bin/sh
# SPDX-License-Identifier: MIT
# The emulator's settings on top of the phone's. Fails when the phone's shell.ini no longer
# has a key that emulator/data/shell.ini sets: rename it there too.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
data=$here/../data
phone=$here/../../devices/kyocera-kyf31/config-pkg/etc/bananui/shell.ini
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
merge() { awk -f "$data/merge-settings.awk" "$1" "$2" > "$t/out" 2> "$t/err"; }

# The real files
merge "$data/shell.ini" "$phone"
[ ! -s "$t/err" ] || { cat "$t/err" >&2; exit 1; }
[ "$(wc -l < "$t/out")" = "$(wc -l < "$phone")" ]
grep -c = "$data/shell.ini" > "$t/n"
[ "$(diff "$phone" "$t/out" | grep -c '^>')" = "$(grep -v '^#' "$data/shell.ini" | grep -c =)" ]

# The same key in two sections, a key and a section that are missing, a comment
printf '[a]\nx=1\n\n[b]\nx=2\ngone=3\n\n[c]\nnew=4\n' > "$t/ours"
printf '# note\n[a]\nx=0\ny=0\n\n[b]\n# about x\nx = 0\n' > "$t/phone"
merge "$t/ours" "$t/phone"
printf '# note\n[a]\nx=1\ny=0\n\n[b]\n# about x\nx=2\ngone=3\n\n[c]\nnew=4\n' > "$t/want"
diff "$t/want" "$t/out"
[ "$(grep -c "not in the phone's settings" "$t/err")" = 2 ]
grep -q '\[b\] gone' "$t/err"
grep -q '\[c\] new' "$t/err"
echo "settings OK"
