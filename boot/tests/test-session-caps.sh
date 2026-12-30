#!/bin/sh
# SPDX-License-Identifier: MIT
# Check exactly the capabilities the alarm daemon receives across exec.
set -eu
caps=-all,+wake_alarm,+block_suspend
check_caps='
	test "$(id -u)" = "$1"
	test "$(awk "/^CapAmb:/ {print \$2}" /proc/self/status)" = 0000001800000000
'
if ! unshare -Ur true 2>/dev/null; then
	echo "SKIP: unprivileged user namespace unavailable"
	exit 77
fi
unshare -Ur setpriv --reuid 0 --regid 0 --keep-groups \
	--inh-caps="$caps" --ambient-caps="$caps" sh -ec "$check_caps" sh 0
echo "Alarm capability mask and exec passed at mapped uid 0"

# The uid-changing case needs at least two mapped UIDs in one namespace.
# With only the caller mapped, setresuid(1) necessarily fails.
if ! unshare -r --map-users=auto --map-groups=auto true 2>/dev/null; then
	echo "SKIP: subordinate uid/gid mappings unavailable for the uid-changing case"
	exit 77
fi
unshare -r --map-users=auto --map-groups=auto \
	setpriv --reuid 1 --regid 1 --clear-groups \
	--inh-caps="$caps" --ambient-caps="$caps" sh -ec "$check_caps" sh 1
echo "Alarm capability mask and exec passed after changing uid"
