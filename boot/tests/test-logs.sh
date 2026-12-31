#!/bin/sh
# SPDX-License-Identifier: MIT
# Keeping the kernel logs: off on a new phone, unchanged on one that had them; and nothing of
# it, or of anything else, may keep /data busy when the phone is shut down.
set -eu
command -v busybox > /dev/null || { echo "needs busybox" >&2; exit 77; }
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/../initramfs
t=$(mktemp -d)
held=
cleanup() {
	KYF31_DATA=$t/data KYF31_RUN=$t/run "$t/bin/kyf31-logs" stop || :
	for p in $held; do kill -KILL "$p" 2>/dev/null || :; done
	rm -rf "$t"
}
trap cleanup EXIT
mkdir -p "$t/bin" "$t/run" "$t/data/local"
export KYF31_DATA="$t/data" KYF31_RUN="$t/run" PATH="$t/bin:$PATH"
D=$t/data/local/kyf31
cp "$here/kyf31-logs" "$here/kyf31-data-users" "$t/bin/"
# Its /data, /run and kernel log here
sed -e "s|/data/local|$t/data/local|; s|/run/|$t/run/|; s|cat /dev/kmsg|tail -n +1 -f $t/kmsg|" \
	-e "1s|.*|#!$(which busybox) sh|" -e 's|^until grep.*|until true; do|' "$here/kyf31-kmsglog" > "$t/bin/kyf31-kmsglog"
chmod +x "$t/bin/"*
echo 'first line' > "$t/kmsg"
soon() {	# COMMAND...: within 5 s
	n=0
	until "$@" 2>/dev/null; do
		n=$((n + 1)); [ "$n" -lt 50 ] || { echo "never: $*" >&2; return 1; }
		sleep 0.1
	done
}
saved() { cat "$D"/kmsg/*.log | grep -q "$1"; }

# A new phone keeps none
if kyf31-logs wanted; then exit 1; fi
kyf31-logs start
sleep 0.3
test ! -e "$D/kmsg"
test "$(kyf31-logs status)" = off

# On, and off again: the files stay until they are cleared
kyf31-logs on > /dev/null
soon saved 'first line'
test "$(kyf31-logs status | head -n 1)" = on
pid=$(cat "$t/run/kyf31-kmsglog.pid")
kyf31-logs off > /dev/null
if kill -0 "-$pid" 2>/dev/null; then exit 1; fi
saved 'first line'
if kyf31-logs wanted; then exit 1; fi
kyf31-logs clear > /dev/null
test ! -e "$D/kmsg"
test "$(kyf31-logs status)" = off

# A phone from before the setting: on, also after clear
rm "$D/logs"
mkdir "$D/kmsg"
kyf31-logs wanted
kyf31-logs clear > /dev/null
kyf31-logs wanted
soon saved 'first line'

# Started again in the same boot: one file
kyf31-logs stop
echo 'second line' >> "$t/kmsg"
kyf31-logs start
soon saved 'second line'
test "$(ls "$D/kmsg" | wc -l)" = 1
echo "The log setting passed"

# Shutdown: the logger has nothing open after stop
kyf31-data-users | grep -q "awk\|tail\|kmsglog"
kyf31-logs stop
test -z "$(kyf31-data-users)"
# Others: a file, the working directory, one that ignores TERM; and one that is none of it
sleep 100 > "$D/file" & held="$held $!"; a=$!
(cd "$D" && exec sleep 100) & held="$held $!"; b=$!
sh -c 'trap "" TERM; exec 3> "$1"; while :; do sleep 0.1; done' sh "$D/other" & held="$held $!"; c=$!
sleep 100 & held="$held $!"; d=$!
sleep 0.3
test "$(cd "$D" && kyf31-data-users | wc -l)" -ge 3	# its caller is not in the list
kyf31-data-users kill > "$t/killed"
grep -q "^$a " "$t/killed"	# busybox sh names its own sleep otherwise
if kill -0 "$a" 2>/dev/null || kill -0 "$b" 2>/dev/null || kill -0 "$c" 2>/dev/null; then exit 1; fi
kill -0 "$d"
test -z "$(kyf31-data-users)"
echo "Nothing keeps /data busy"
