#!/bin/sh
set -eu
modem=$1; ctl=$2
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export modem ctl here
if [ "${3:-}" = mm ]; then
exec dbus-run-session -- sh -eu -s <<'MM_TEST'
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS BANANUI_MODEM_BACKEND=mm
tmp=$(mktemp -d)
"$modem" & pid=$!
monitor=
clients=
cleanup() {
    status=$?
    [ "$status" -eq 0 ] || cat "$tmp"/*.log >&2 || :
    kill "$pid" ${monitor:+"$monitor"} $clients 2>/dev/null || :
    wait 2>/dev/null || :
    rm -rf "$tmp"
}
trap cleanup EXIT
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
# Keep client state and all their bus and sysd requests inside the fixture.
export XDG_RUNTIME_DIR="$tmp/run" XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
export XDG_STATE_HOME="$tmp/state" XDG_CACHE_HOME="$tmp/cache"
export BANANUI_SMS_DIR="$tmp/store" BANANUI_CONTACTS_DIR="$tmp/store"
export BANANUI_SYS_DIR="$tmp/sys" BANANUI_RFKILL_DIR=
export BANANUI_POWER_SUPPLY_DIR="$tmp/power" BANANUI_TEST_POWER_SUPPLY_DIR="$tmp/power"
export BANANUI_BACKLIGHT_DIR="$tmp/backlight" BANANUI_DEVICE_PROFILE="$here/../data/emulator.ini"
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/bananui" "$BANANUI_SMS_DIR" "$BANANUI_SYS_DIR" \
    "$BANANUI_POWER_SUPPLY_DIR" "$BANANUI_BACKLIGHT_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
printf '[power]\ndim-after=0\nblank-after=0\nsuspend-after-blank=0\n' > "$XDG_CONFIG_HOME/bananui/shell.ini"
# Freeze the clock and backdrop so the modem is the only visual change.
printf '[home]\nclock-format=12:00\ndate=false\nstatus-line=true\nwallpaper-animation=none\n' > "$XDG_CONFIG_HOME/bananui/home.ini"

wait_for() {
    for delay in 1 2 3 4 5 6 7 8 9 10; do
        if "$@"; then return 0; fi
        sleep 1
    done
    echo "Timed out: $*" >&2
    return 1
}
start_client() {
    log=$1; shift
    "$@" > "$tmp/$log.log" 2>&1 &
    clients="$clients $!"
}
smsd=$(command -v bananui-smsd || :)
calllogd=$(command -v bananui-calllogd || :)
audio=$(command -v kyf31-callaudio || :)
shell=$(command -v bananui-shell || :)
if [ -z "$shell" ] && [ -x /usr/local/libexec/bananui-shell ]; then
    shell=/usr/local/libexec/bananui-shell
fi
if [ "$(id -u)" -eq 0 ]; then
    # The real shell and smsd can write kernel wake locks when run as root.
    echo 'SKIP: shell and smsd need an unprivileged session'
    shell= smsd=
fi
if [ -n "$smsd" ]; then
    start_client smsd "$smsd"
    gdbus wait --system --timeout 5 de.abscue.obp.Messages
elif [ "$(id -u)" -ne 0 ]; then
    echo 'SKIP: bananui-smsd unavailable'
fi
if [ -n "$calllogd" ]; then
    start_client calllogd "$calllogd"
else
    echo 'SKIP: bananui-calllogd unavailable'
fi
if [ -n "$audio" ]; then
    # An empty ALSA configuration prevents the real daemon from opening hardware.
    touch "$tmp/alsa.conf"
    start_client callaudio env ALSA_CONFIG_PATH="$tmp/alsa.conf" "$audio" --card emu-test --pcm emu-test
    gdbus wait --system --timeout 5 de.abscue.obp.CallAudio
else
    echo 'SKIP: kyf31-callaudio unavailable'
fi

# Only the status bar and the operator's name: the notices further down grow with each
# missed call and message.
capture() { grim -g '0,0 240x60' "$tmp/current.png"; }
frame_matches() { capture && cmp -s "$tmp/current.png" "$tmp/$1.png"; }
frame_differs() { capture && ! cmp -s "$tmp/current.png" "$tmp/$1.png"; }
"$ctl" signal 4
if [ -n "$shell" ] && command -v labwc >/dev/null && command -v wlr-randr >/dev/null && command -v grim >/dev/null &&
        command -v dbus-monitor >/dev/null; then
    unset DISPLAY WAYLAND_DISPLAY WAYLAND_SOCKET
    export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1
    export BANANUI_LABWC_OUTPUT=HEADLESS-1 BANANUI_LABWC_SCALE=2
    export BANANUI_LABWC_CUSTOM_MODE=480x854 BANANUI_LABWC_SHELL="$shell"
    start_client labwc "$here/../../ui/shell/data/labwc/run.sh"
    gdbus wait --session --timeout 15 org.freedesktop.Notifications
    export WAYLAND_DISPLAY=wayland-0
    wait_for capture
    sleep 2
    capture
    cp "$tmp/current.png" "$tmp/with-sim.png"
    # Establish the expected no-SIM screen with the older in-place control.
    "$ctl" sim absent
    wait_for frame_differs with-sim
    cp "$tmp/current.png" "$tmp/no-sim.png"
    "$ctl" sim present
    wait_for frame_matches with-sim
    start_client notices dbus-monitor --session "type='method_call',interface='org.freedesktop.Notifications',member='Notify'"
else
    shell=
    if [ "$(id -u)" -ne 0 ]; then
        echo 'SKIP: bananui-shell, labwc, wlr-randr, grim or dbus-monitor unavailable'
    fi
fi

gdbus monitor --system --dest "$name" > "$tmp/swap-signals.log" & monitor=$!
sleep 1
"$ctl" call 090-0000-0001
old_call=$root/Call/3
prop "$old_call" "$name.Call" State | grep -q '<3>'
"$ctl" hangup
"$ctl" modem-remove
objects | grep -Fq '{}'
for child in "$sim:$name.Sim:Active" "$old_call:$name.Call:State" "$root/SMS/3:$name.Sms:State" "$bearer:$name.Bearer:Connected"; do
    child_path=${child%%:*}
    rest=${child#*:}
    if prop "$child_path" "${rest%:*}" "${rest##*:}" 2>/dev/null; then exit 1; fi
done

"$ctl" modem-export absent
slot=$root/Modem/1
only_modem_managed
managed=$(objects)
if printf '%s\n' "$managed" | grep -Eq "Modem\.(Modem3gpp|Simple|Messaging)"; then exit 1; fi
prop "$slot" "$name.Modem" State | grep -q '<-1>'
prop "$slot" "$name.Modem" StateFailedReason | grep -q '<uint32 2>'
prop "$slot" "$name.Modem" Sim | grep -q "objectpath '/'"
prop "$slot" "$voice" EmergencyOnly | grep -q '<true>'
if [ -n "$shell" ]; then wait_for frame_matches no-sim; fi
if call "$slot" "$voice.CreateCall" "{'number': <'090-0000-0001'>}" 2>"$tmp/rejected"; then exit 1; fi
grep -q 'Unauthorized' "$tmp/rejected"
for number in 112 911 000 08 110 999 118 119; do
    created=$(call "$slot" "$voice.CreateCall" "{'number': <'$number'>}")
    emergency=$(printf '%s\n' "$created" | cut -d "'" -f 2)
    call "$emergency" "$name.Call.Hangup"
    call "$slot" "$voice.DeleteCall" "$emergency"
done

"$ctl" modem-remove
"$ctl" modem-export present
slot=$root/Modem/2
only_modem_managed
prop "$slot" "$name.Modem" Sim | grep -q "$root/SIM/2"
prop "$slot" "$voice" EmergencyOnly | grep -q '<false>'
if [ -n "$shell" ]; then wait_for frame_matches with-sim; fi

"$ctl" call 090-0000-0001
created=$(prop "$slot" "$voice" Calls)
incoming=$(printf '%s\n' "$created" | cut -d "'" -f 2)
prop "$incoming" "$name.Call" State | grep -q '<3>'
if [ -n "$shell" ]; then wait_for frame_differs with-sim; fi
# Accept on the fake bus to let callaudio observe the active incoming call.
call "$incoming" "$name.Call.Accept"
if [ -n "$audio" ]; then
    wait_for grep -q '通話音声の要求：あり' "$tmp/callaudio.log"
fi
"$ctl" hangup
if [ -n "$audio" ]; then
    wait_for grep -q '通話音声の要求：なし' "$tmp/callaudio.log"
    [ "$(grep -c '通話音声の要求：あり' "$tmp/callaudio.log")" -eq 1 ]
fi
"$ctl" sms 090-0000-0001 hot-swap-test
if [ -n "$smsd" ]; then
    sms_deleted() { call "$slot" "$messaging.List" | grep -q '\[\]'; }
    wait_for sms_deleted
    [ "$(grep -cx 'text=hot-swap-test' "$BANANUI_SMS_DIR/sms.ini")" -eq 1 ]
fi
if [ -n "$calllogd" ]; then
    history="$BANANUI_CONTACTS_DIR/call-history.ini"
    wait_for grep -qs '^direction=incoming$' "$history"
    [ "$(grep -cx 'direction=incoming' "$history")" -eq 1 ]
fi
if [ -n "$shell" ]; then
    call_deleted() { prop "$slot" "$voice" Calls | grep -q '\[\]'; }
    wait_for call_deleted
    wait_for grep -q 'string "hot-swap-test"' "$tmp/notices.log"
    [ "$(grep -c 'string "hot-swap-test"' "$tmp/notices.log")" -eq 1 ]
    wait_for grep -q "CallDeleted.*$incoming" "$tmp/swap-signals.log"
    [ "$(grep -c "CallDeleted.*$incoming" "$tmp/swap-signals.log")" -eq 1 ]
fi
wait_for grep -q "InterfacesAdded.*$root/Modem/2" "$tmp/swap-signals.log"
grep -q "InterfacesRemoved.*$root/Modem/0" "$tmp/swap-signals.log"
grep -q "InterfacesAdded.*$root/Modem/1" "$tmp/swap-signals.log"
grep -q "InterfacesRemoved.*$root/Modem/1" "$tmp/swap-signals.log"

MM_TEST
fi
exec dbus-run-session -- sh -eu -c '
export BANANUI_MODEM_BACKEND=wroomd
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
