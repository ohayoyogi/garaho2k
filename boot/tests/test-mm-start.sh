#!/bin/sh
# SPDX-License-Identifier: MIT
# Test the checks before ModemManager starts: its parts, the SIM and its state, with no modem.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
R=$tmp/root
sed "s|/proc/uptime|$tmp/uptime|g" "$here/../device-tools/kyf31-mm-start" > "$tmp/start"
. "$tmp/start"
echo '0.90 0.00' > "$tmp/uptime"

# Card status as qmicli prints it; the values follow the start-up race seen on the phone.
card() {
	printf '%s\n' "[/dev/wwan0qmi0] Successfully got card status" "Provisioning applications:" \
		"	Primary GW:   $1" "	Primary 1X:   session doesn't exist" "Slot [1]:" \
		"	Card state: '$2'" "	UPIN state: 'not-initialized'" "	Application [1]:" \
		"		Application type:  'usim (2)'" "		Application state: '$3'"
}
card "slot '1', application '1'" present ready | uim_card_ready
card "slot '1', application '1'" present pin1-or-upin-pin-required | uim_card_ready
card "slot '1', application '1'" present puk1-or-upin-puk-required | uim_card_ready
if card "session doesn't exist" present ready | uim_card_ready; then exit 1; fi
if card "slot '1', application '1'" present detected | uim_card_ready; then exit 1; fi
card_rc() { rc=0; card "$@" | uim_card_ready || rc=$?; echo "$rc"; }
test "$(card_rc "session doesn't exist" present detected)" = 1
# No SIM: qmicli prints the slot with no application at all.
absent() {
	printf '%s\n' "[/dev/wwan0qmi0] Successfully got card status" "Provisioning applications:" \
		"	Primary GW:   session doesn't exist" "	Primary 1X:   session doesn't exist" \
		"Slot [1]:" "	Card state: '$1'" "	UPIN state: 'not-initialized'" \
		"		UPIN retries: '0'" "		UPUK retries: '0'"
}
for state in absent error; do
	rc=0; absent "$state" | uim_card_ready || rc=$?; test "$rc" = 3
done
rc=0; printf '' | uim_card_ready || rc=$?; test "$rc" = 1

modem() {
	printf '%s\n' "modem.generic.state                              : $1" \
		"modem.generic.state-failed-reason                : $2"
}
modem failed sim-missing | mm_sim_state
for state in registered locked enabling disabled; do
	rc=0; modem "$state" -- | mm_sim_state || rc=$?; test "$rc" = 1
done
rc=0; modem failed unknown | mm_sim_state || rc=$?; test "$rc" = 1
for state in initializing unknown; do
	rc=0; modem "$state" -- | mm_sim_state || rc=$?; test "$rc" = 2
done
rc=0; printf '' | mm_sim_state || rc=$?; test "$rc" = 2

# wait_uim on a fake clock: the card looks absent while the modem starts, then present.
clock=0
date() {
	# Jump forward and back while the absent timer is running.
	case $clock in
	0) echo 1000 ;;
	1|2|3|4|5|6|7|8|9|10|11|12) echo 90000 ;;
	*) echo 100 ;;
	esac
}
for clock in 0 1 13; do
	echo "$clock.90 0.00" > "$tmp/uptime"
	test "$(uim_now)" = "$clock"
	echo "date=$(date +%s) uim_now=$(uim_now)"
done
uim_pause() {
	clock=$((clock + 1))
	test "$clock" -le 121 || exit 1
	echo "$clock.90 0.00" > "$tmp/uptime"
}
uim_kmsg() { echo "$*" >> "$tmp/kmsg"; }
# Card status by time: absent until $present_at, detected until $ready_at, then ready.
modem_qmi() {
	if [ "$clock" -lt "$present_at" ]; then
		absent "$absent_state"
	elif [ "$clock" -lt "$ready_at" ]; then
		card "slot '1', application '1'" present detected
	else
		card "slot '1', application '1'" present ready
	fi
	# Identifiers must not reach the log.
	echo "		ICCID: 0000000000000000000"
}
run_wait() {
	: > "$tmp/kmsg"
	echo "0.90 0.00" > "$tmp/uptime"
	clock=0 present_at=$1 ready_at=$2 absent_state=$3
	rc=0
	wait_uim "$4" "$5" > "$tmp/uim.log" || rc=$?
}
# Absent, then error, for 12 s at start-up, then ready: no early "no SIM card".
run_wait 12 15 absent 90 60; test "$rc" = 0
test "$clock" = 15
test ! -s "$tmp/kmsg"
grep -q "rc=3: Primary GW: session doesn't exist; Card state: 'absent'" "$tmp/uim.log"
grep -q "rc=1: Primary GW: slot '1', application '1'; Card state: 'present'; Application state: 'detected'" "$tmp/uim.log"
grep -q 'SIM ready after 15 s' "$tmp/uim.log"
test "$(grep -c 'card status' "$tmp/uim.log")" = 3
grep -q '^1000 (uptime 0.90)' "$tmp/uim.log"
grep -q '^90000 (uptime 12.90)' "$tmp/uim.log"
grep -q '^100 (uptime 15.90)' "$tmp/uim.log"
if grep -q ICCID "$tmp/uim.log"; then exit 1; fi
run_wait 12 15 error 90 60; test "$rc" = 0
# As measured on the phone: absent for 30 s, then present and ready at once.
run_wait 30 30 absent 90 60; test "$rc" = 0
test "$clock" = 30
test ! -s "$tmp/kmsg"
# Twice that still counts as a SIM coming up.
run_wait 59 62 absent 90 60; test "$rc" = 0
test ! -s "$tmp/kmsg"
# No SIM: absent for the whole window gives up after 60 s.
run_wait 999 999 absent 90 60; test "$rc" = 3
test "$clock" = 60
grep -q 'no SIM card (absent or card error for 60 s)' "$tmp/kmsg"
# Present but never ready: start MM anyway at the limit.
run_wait 5 999 absent 90 60; test "$rc" = 1
test "$clock" = 90
grep -q 'SIM not ready after 90 s' "$tmp/kmsg"
# The check after sim-missing tolerates 44 s of absent (seen on the phone) and restarts.
run_wait 44 46 absent 120 60; test "$rc" = 0
run_wait 999 999 absent 120 60; test "$rc" = 3
test "$clock" = 60
echo "SIM readiness parsed and awaited"
