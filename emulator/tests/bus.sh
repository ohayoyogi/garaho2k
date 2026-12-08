#!/bin/sh
set -eu
modem=$1; ctl=$2
export modem ctl
exec dbus-run-session -- sh -eu -c '
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
export XDG_STATE_HOME=$(mktemp -d)
"$modem" & pid=$!
trap '\''kill "$pid" 2>/dev/null || :; rm -rf "$XDG_STATE_HOME"'\'' EXIT
sleep 2
call() { gdbus call --system --dest de.abscue.obp.Wroomd "$@"; }
objects=$(call --object-path /de/abscue/obp/Wroomd --method org.freedesktop.DBus.ObjectManager.GetManagedObjects)
printf "%s" "$objects" | grep -q エミュ通信
printf "%s" "$objects" | grep -q "registered"
"$ctl" signal 2
call --object-path /de/abscue/obp/Wroomd/qrtr/1 --method org.freedesktop.DBus.Properties.Get de.abscue.obp.Wroomd.Slot Signal | grep -q "uint32 2"
"$ctl" data on
call --object-path /de/abscue/obp/Wroomd/qrtr/1/net/1 --method org.freedesktop.DBus.Properties.Get de.abscue.obp.Wroomd.Network Ipv4State | grep -q active
gdbus monitor --system --dest de.abscue.obp.Wroomd > "$XDG_STATE_HOME/signals" & monitor=$!
sleep 2
"$ctl" call 090-0000-0001
call --object-path /de/abscue/obp/Wroomd/qrtr/1/call/1 --method de.abscue.obp.Wroomd.Call.Accept
call --object-path /de/abscue/obp/Wroomd/qrtr/1/call/1 --method org.freedesktop.DBus.Properties.Get de.abscue.obp.Wroomd.Call State | grep -q active
"$ctl" hangup
"$ctl" sms 090-0000-0001 テスト
call --object-path /de/abscue/obp/Wroomd/qrtr/1 --method de.abscue.obp.Wroomd.Slot.SendMessage 090-0000-0001 テスト
[ "$(wc -l < "$XDG_STATE_HOME/bananui-emu-modem/messages.log")" -eq 2 ]
sleep 2
kill "$monitor"
wait "$monitor" 2>/dev/null || :
grep -q InterfacesAdded "$XDG_STATE_HOME/signals"
grep -q InterfacesRemoved "$XDG_STATE_HOME/signals"
grep -q MessageReceived "$XDG_STATE_HOME/signals"
grep -q MessageSending "$XDG_STATE_HOME/signals"
grep -q MessageSent "$XDG_STATE_HOME/signals"
"$ctl" sim absent
call --object-path /de/abscue/obp/Wroomd/qrtr/1 --method org.freedesktop.DBus.Properties.Get de.abscue.obp.Wroomd.Slot CardPresent | grep -q false
'
