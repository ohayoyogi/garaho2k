#!/bin/sh
# SPDX-License-Identifier: MIT
# Use a marker instead of a shell. Optionally compare a pre-filter source
# file supplied as USBTELNET_BASELINE, in its own pair of namespaces.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")/../device-tools" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gcc -O2 -Wall -Wextra -o "$tmp/current" "$src/kyf31-usbtelnet.c"
if [ -n "${USBTELNET_BASELINE:-}" ]; then
	gcc -O2 -Wall -Wextra -o "$tmp/baseline" "$USBTELNET_BASELINE"
fi
if ! unshare -rn unshare -n true 2>/dev/null; then
	echo "SKIP: user or network namespaces unavailable"
	exit 0
fi
cd "$tmp"
cat > client.py <<'PY'
import errno
import socket
import sys

label, expected, dest, *source = sys.argv[1:]
with socket.socket() as s:
    s.settimeout(2)
    if source:
        if label == "freebind":
            s.setsockopt(socket.IPPROTO_IP, getattr(socket, "IP_FREEBIND", 15), 1)
        s.bind((source[0], 0))
    try:
        s.connect((dest, 23))
    except (ConnectionRefusedError, socket.timeout) as e:
        result = "deny"
        detail = str(e)
    except OSError as e:
        if label != "freebind" or e.errno != errno.ENETUNREACH:
            raise
        result = "deny"
        detail = str(e)
    else:
        data = s.makefile("rb").readline()
        if data not in (b"", b"usb-marker\n"):
            raise SystemExit(f"{label}: unexpected response {data!r}")
        result = "allow" if data else "deny"
        detail = "marker" if data else "EOF"
    print(f"{label}: {result} ({detail})")
    if expected != "observe" and result != expected:
        raise SystemExit(f"{label}: expected {expected}")
PY

for version in baseline current; do
	[ -x "$version" ] || continue
	unshare -rn sh -eu -s "$version" <<'SH'
version=$1
phone=172.16.42.1
peer=172.16.42.2
if ! ip link add usb0 type veth peer name pc; then
	echo "SKIP: veth unavailable"
	exit 0
fi
unshare -n sh -ec 'touch "$1.ready"; exec sleep 60' sh "$version" &
host=$!
server=
trap 'kill "$host" ${server:+"$server"} 2>/dev/null || :; wait' EXIT
until [ -f "$version.ready" ]; do kill -0 "$host"; sleep 0.02; done
remote() { nsenter -t "$host" -n "$@"; }
if ! ip link set pc netns "$host" || ! remote ip link set pc up; then
	echo "SKIP: cannot set up veth peer namespace"
	exit 0
fi
ip link set lo up
ip addr add "$phone/24" dev usb0
ip link set usb0 up
echo "Testing $version"
"./$version" usb0 "$phone" 23 "$peer" /bin/echo usb-marker &
server=$!
i=0
until grep -q ':0017 .* 0A ' /proc/net/tcp; do
	kill -0 "$server"
	i=$((i + 1))
	[ "$i" -lt 100 ] || { echo "listener did not start" >&2; exit 1; }
	sleep 0.02
done

# Exercise IP_FREEBIND and ordinary local connects without capabilities.
client() { setpriv --bounding-set=-all python3 client.py "$@"; }
expected=deny
if [ "$version" = baseline ]; then expected=observe; fi
client freebind "$expected" "$phone" "$peer"
client local deny "$phone"
client loopback deny 127.0.0.1

# FREEBIND alone need not get past route lookup. Give PEER a local route
# as well, so the old listener can actually complete a handshake over lo.
ip addr add "$peer/32" dev usb0
expected=deny
if [ "$version" = baseline ]; then expected=allow; fi
client local-peer "$expected" "$phone" "$peer"
ip addr del "$peer/32" dev usb0

remote ip addr add "$peer/24" dev pc
remote ip addr add 172.16.42.3/24 dev pc
remote python3 client.py wrong-peer deny "$phone" 172.16.42.3
remote python3 client.py usb allow "$phone" "$peer"
kill -0 "$server"
echo "USB telnet $version passed"
SH
done
