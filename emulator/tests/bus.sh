#!/bin/sh
set -eu
modem=$1; ctl=$2
export modem ctl
if [ "${3:-}" = mm ]; then
exec dbus-run-session -- sh -eu -s <<'MM_TEST'
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS BANANUI_MODEM_BACKEND=mm
tmp=$(mktemp -d)
"$modem" & pid=$!
monitor=
trap 'kill "$pid" ${monitor:+"$monitor"} 2>/dev/null || :; rm -rf "$tmp"' EXIT
name=org.freedesktop.ModemManager1
root=/org/freedesktop/ModemManager1
slot=$root/Modem/0
voice=$name.Modem.Voice
messaging=$name.Modem.Messaging
simple=$name.Modem.Simple
gdbus wait --system --timeout 5 "$name"
call() {
    path=$1; method=$2; shift 2
    gdbus call --system --timeout 5 --dest "$name" --object-path "$path" --method "$method" "$@"
}
prop() { call "$1" org.freedesktop.DBus.Properties.Get "$2" "$3"; }
objects() { call "$root" org.freedesktop.DBus.ObjectManager.GetManagedObjects; }
only_modem_managed() {
    managed=$(objects)
    printf '%s\n' "$managed" | grep -q "'$slot':"
    if printf '%s\n' "$managed" | grep -Eq "'$root/(Call|SMS|Bearer|SIM)/[^']*':"; then
        exit 1
    fi
}
only_modem_managed
objects | grep -q エミュ通信
sim=$root/SIM/0
prop "$slot" "$name.Modem" Sim | grep -q "$sim"
prop "$sim" "$name.Sim" Active | grep -q true
prop "$slot" "$name.Modem" State | grep -q '<8>'
"$ctl" signal 2
prop "$slot" "$name.Modem" SignalQuality | grep -q '(uint32 40, true)'
"$ctl" roam on
prop "$slot" "$name.Modem.Modem3gpp" RegistrationState | grep -q 'uint32 5'
"$ctl" registration off
prop "$slot" "$name.Modem.Modem3gpp" RegistrationState | grep -q 'uint32 0'
"$ctl" registration on
"$ctl" roam off

gdbus monitor --system --dest "$name" > "$tmp/signals" & monitor=$!
sleep 2
"$ctl" call 090-0000-0001
incoming=$root/Call/1
prop "$incoming" "$name.Call" Direction | grep -q '<1>'
prop "$incoming" "$name.Call" State | grep -q '<3>'
call "$incoming" "$name.Call.Accept"
prop "$incoming" "$name.Call" State | grep -q '<4>'
"$ctl" hangup
prop "$incoming" "$name.Call" State | grep -q '<7>'
prop "$slot" "$voice" Calls | grep -q "$incoming"
only_modem_managed
call "$slot" "$voice.DeleteCall" "$incoming"
prop "$slot" "$voice" Calls | grep -q '\[\]'
if prop "$incoming" "$name.Call" State 2>/dev/null; then exit 1; fi
call "$slot" "$voice.CreateCall" "{'number': <'090-0000-0001'>}" | grep -q "$root/Call/2"
outgoing=$root/Call/2
prop "$outgoing" "$name.Call" Direction | grep -q '<2>'
call "$outgoing" "$name.Call.Start"
prop "$outgoing" "$name.Call" State | grep -q '<4>'
call "$outgoing" "$name.Call.Hangup"
call "$slot" "$voice.DeleteCall" "$outgoing"

"$ctl" sms 090-0000-0001 テスト
sms=$root/SMS/1
prop "$sms" "$name.Sms" State | grep -q 'uint32 3'
prop "$slot" "$messaging" Messages | grep -q "$sms"
only_modem_managed
call "$slot" "$messaging.List" | grep -q "$sms"
call "$slot" "$messaging.Delete" "$sms"
call "$slot" "$messaging.List" | grep -q '\[\]'
if prop "$sms" "$name.Sms" State 2>/dev/null; then exit 1; fi
"$ctl" sms-multipart 090-0000-0001 連結テスト
multipart=$root/SMS/2
prop "$multipart" "$name.Sms" State | grep -q 'uint32 2'
sleep 3
prop "$multipart" "$name.Sms" State | grep -q 'uint32 3'
prop "$multipart" "$name.Sms" Text | grep -q 連結テスト
call "$slot" "$messaging.Delete" "$multipart"
call "$slot" "$messaging.Create" "{'number': <'090-0000-0001'>, 'text': <'テスト'>}" | grep -q "$root/SMS/3"
call "$root/SMS/3" "$name.Sms.Send"
prop "$root/SMS/3" "$name.Sms" State | grep -q 'uint32 5'

call "$slot" "$simple.Connect" "{'ip-type': <uint32 1>}" | grep -q "$root/Bearer/0"
bearer=$root/Bearer/0
prop "$slot" "$name.Modem" Bearers | grep -q "$bearer"
only_modem_managed
prop "$bearer" "$name.Bearer" Connected | grep -q true
prop "$bearer" "$name.Bearer" Ip4Config | grep -q "'method': <uint32 2>.*192\.0\.2\.2"
call "$slot" "$simple.Disconnect" /
prop "$bearer" "$name.Bearer" Connected | grep -q false
"$ctl" data on
prop "$bearer" "$name.Bearer" Connected | grep -q true
call "$slot" "$name.Modem.Enable" false
prop "$slot" "$name.Modem.Modem3gpp" RegistrationState | grep -q 'uint32 0'
prop "$bearer" "$name.Bearer" Connected | grep -q false
call "$slot" "$name.Modem.SetPowerState" 2
prop "$slot" "$name.Modem" PowerState | grep -q 'uint32 2'
call "$slot" "$name.Modem.Enable" true
prop "$slot" "$name.Modem.Modem3gpp" RegistrationState | grep -q 'uint32 1'
"$ctl" sim absent
prop "$slot" "$name.Modem" Sim | grep -q "objectpath '/'"
if prop "$sim" "$name.Sim" Active 2>/dev/null; then exit 1; fi
"$ctl" sim locked
prop "$slot" "$name.Modem" UnlockRequired | grep -q 'uint32 2'
call "$root/SIM/0" "$name.Sim.SendPin" 0000
prop "$slot" "$name.Modem" UnlockRequired | grep -q 'uint32 1'
"$ctl" sim puk
prop "$slot" "$name.Modem" UnlockRequired | grep -q 'uint32 4'
call "$root/SIM/0" "$name.Sim.SendPuk" 00000000 0000
prop "$slot" "$name.Modem" UnlockRequired | grep -q 'uint32 1'

sleep 1
kill "$monitor"
wait "$monitor" 2>/dev/null || :
monitor=
if grep -Eq 'ObjectManager\.Interfaces(Added|Removed)' "$tmp/signals"; then exit 1; fi
grep -q "CallAdded.*$incoming" "$tmp/signals"
grep -q "CallDeleted.*$incoming" "$tmp/signals"
grep -q "$incoming:.*StateChanged (4, 7, uint32 4)" "$tmp/signals"
grep -q "$incoming:.*PropertiesChanged.*'State': <7>" "$tmp/signals"
grep -q "Messaging.Added.*$sms.*true" "$tmp/signals"
grep -q "Messaging.Added.*$multipart.*true" "$tmp/signals"
grep -q "$multipart:.*PropertiesChanged.*'State': <uint32 3>" "$tmp/signals"
grep -q "$bearer:.*PropertiesChanged.*'Connected': <false>" "$tmp/signals"
MM_TEST
fi
exec dbus-run-session -- sh -eu -c '
unset BANANUI_MODEM_BACKEND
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
