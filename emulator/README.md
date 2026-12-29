# bananui emulator

Run the bananui feature-phone UI (labwc + bananui-shell + apps) in a window on an ordinary
Linux desktop, for people without the phone. A fake modem stands in for wroomd or ModemManager, and the
battery and backlight are fake too; nothing touches the host's radios, modem or power.

## Running

Install bananui (libbananui2, bananui-shell, bananui-utilities) and this package, then:

```sh
bananui-emu                 # screen and keypad in one window on Wayland (or X11)
bananui-emu --two-windows   # nested screen and keypad in separate windows
bananui-emu --no-keypad     # nested screen only
bananui-emu --scale 1       # change the phone UI scale
bananui-emu --headless      # no window, for scripted screenshots (grim -o HEADLESS-1)
bananui-emu --modem-backend wroomd
```

The compositor is labwc, as on the phone, and the modem a fake ModemManager.
`--modem-backend` exports `BANANUI_MODEM_BACKEND` for the entire session, including apps;
you can also set that variable before launch. labwc has to be 0.8 or later, for `-S` and the
input method protocol; the Ubuntu package brings the phone's.

Settings, messages and contacts are kept in `~/.local/share/bananui-emu`
(`BANANUI_EMU_HOME` to change). The device profile is `emulator.ini`.

The phone's home directory is `home/` in there, not the user's: its `Pictures` and `Videos`
are the ones the phone's programs show. With Landlock (Linux 5.13 or later, on by default in
Ubuntu and Debian) `bananui-emu-confine` also keeps every program of the emulator from opening,
writing, moving or deleting files outside the state directory, its runtime directory, `/tmp`
and a few devices; programs and system files are read-only. To give the phone a file, copy it
into the state directory.

Only the contents and names of files are protected. Landlock does not cover permissions, times
and extended attributes, so a program inside could still change those of the user's files. The
phone's own programs have no operation that does.

The sockets of the desktop stay reachable: the display, the session bus and the sound server.
Those run outside the limits, so a program that speaks to them directly could have them record
sound or make a file. J2ME programs cannot open such a socket. The limits are there against
mistakes, not against a hostile program.

The settings start as the phone's: `home.ini` and `input-method.ini` from `devices/common`,
and the KYF31's `shell.ini` with the values in `data/shell.ini` put in (no blanking, and a
message for the keys whose programs are not here). They are copied once: remove
`config/bananui` in the state directory to take the current ones.

`bananui-sysd` runs on a scratch tree instead of the PC's `/sys` and `/run`, so that screen
recording works (F5; it needs `wf-recorder` and `ffmpeg`). `bananui-alarmd` rings the alarms
while the emulator runs.

The Ubuntu package has the phone's Java runtime, micromidp, for J2ME programs: the version and
options of `scripts/build-micromidp.sh`, started by the phone's `micromidp-launch`. Copy a JAR
or KJX into `data/bananui-utils/files` in the state directory, open it in the data folder and
register it; it is then in the J2ME application (F6, or F4 held). The runtime is a 32-bit
program with its own libraries, and `java/micromidp-linuxdev` sends its sound to `aplay`.
Programs that use the network use the PC's.

Sound goes to the PC's sound server.

The default window displays the screen above the keypad. Mouse and touch operate the
keypad; PC keys while the window has focus send the same phone keys. The screen itself
does not respond to clicks. If screencopy is unavailable, the launcher falls back to
two windows. In two-window mode, focus the keypad window to forward PC keys.

Closing the window ends the emulator; of two windows, closing either one does. Ctrl+C in the
terminal and closing the terminal end it as well. Nothing keeps running.

### Keys

| Phone key (also on the on-screen keypad) | PC key |
|---|---|
| Soft keys left / right | F1 / F2 |
| OK, arrows | Enter, arrow keys |
| Clear | BackSpace |
| Call / end (home) | F9 / F10 |
| Mail / browser (lower soft keys) | F3 / F4 |
| Engraved F1-F3 | F5-F7 |
| Side key | F8 |
| 0-9 | digit keys |
| * / # | keypad * and / (or F11 / F12) |

### Phone events

`bananui-emu` prints the private bus address. In another terminal:

```sh
export DBUS_SYSTEM_BUS_ADDRESS=...     # as printed
bananui-emu-modem-ctl sms 090-0000-0001 'テストメッセージ'
bananui-emu-modem-ctl call 090-0000-0001
bananui-emu-modem-ctl hangup
bananui-emu-modem-ctl signal 2
bananui-emu-modem-ctl roam on
bananui-emu-modem-ctl sim absent
bananui-emu-modem-ctl data on
```

With the default ModemManager there are also multipart SMS, registration and SIM lock
events. For a wroomd session, export `BANANUI_MODEM_BACKEND=wroomd` in the terminal that
runs the control commands.

```sh
bananui-emu-modem-ctl sms-multipart 090-0000-0001 '連結テスト'
bananui-emu-modem-ctl registration off  # on to restore service
bananui-emu-modem-ctl sim locked        # sim puk for the PUK prompt
bananui-emu-modem-ctl sim present       # restore an unlocked SIM
```

To reproduce a SIM hot swap in MM mode:

```sh
bananui-emu-modem-ctl modem-remove
bananui-emu-modem-ctl modem-export absent
bananui-emu-modem-ctl modem-remove
bananui-emu-modem-ctl modem-export present
```

Each export uses the next modem index. Removal also drops its SIM, calls, SMS and
bearer. The SIM-less modem exposes only Modem and Voice, with emergency-only
calling. The `sim` commands still change SIM state in place on a normal modem.

The multipart SMS emits `Added` in the RECEIVING state and publishes the assembled
text about two seconds later. The fake SIM accepts nonempty codes for the selected
lock type. A call remains in TERMINATED until the client deletes it. Data changes
the Bearer properties with a documentation-only IPv4 address. No traffic is sent.

Run the headless capture script from this directory after installing the MM mock and shell.

```sh
BANANUI_MODEM_BACKEND=mm SHOT_RUNTIME_DIR=/tmp/emu-shot \
    tests/shot.sh "$(command -v bananui-emu-modem-mm)" "$PWD/bananui-emu-modem-ctl" /tmp/emu-frames
```

The script captures home, SMS, incoming call, active call and data screens. It
requires `bananui-smsd` for MM notifications. The generic `tools/headless/shot.sh` also starts
the installed MM mock when `BANANUI_MODEM_BACKEND=mm` is set. Both use labwc and start it with `ui/shell/data/labwc/run.sh`, like bananui-emu.

Set `SHOT_ALLOW_ROOT=1` for `tests/shot.sh` in a chroot where labwc cannot allocate
buffers as a normal user.

## bananui-emu-modem

A wroomd-compatible fake modem in C with GLib/GDBus. It owns de.abscue.obp.Wroomd on the bus
in `DBUS_SYSTEM_BUS_ADDRESS` (the emulator's private bus) and exits if the name is taken. Never
point it at the real system bus.

Sent and received SMS are appended to
`${XDG_STATE_HOME:-$HOME/.local/state}/bananui-emu-modem/messages.log` and announced on D-Bus.

| Interface | Supported |
|---|---|
| ObjectManager | the slot, the network, calls added and removed |
| Wroomd | Version |
| Slot | SIM, registration, signal, roaming properties; Activate, Deactivate, Dial, SetPowerSave, SetRadioPower, SendMessage and the SMS signals |
| Network | APN, IPv4/IPv6 state and settings; Start, StartWithApn, Stop |
| Call | Number, Direction, State; Accept, Hangup |
| Emulator | Execute (for bananui-emu-modem-ctl only) |

Data is state only (no addresses or traffic). One call at a time; outgoing calls are answered
at once. Not simulated: PIN unlock, SMS segmentation and delivery reports, radio and power
control, state across restarts, several SIMs or calls. The SMS log is not wroomd's JSONL.

## Building

```sh
meson setup _build
meson compile -C _build
meson test -C _build --print-errorlogs
meson install -C _build
```

The `private-bus-mm` test also runs installed clients when available. Run it as
an unprivileged user with `labwc`, `wlr-randr`, `grim` and `dbus-monitor` for the shell screen
and notification checks. It uses temporary stores for `bananui-smsd` and
`bananui-calllogd`, and runs `kyf31-callaudio` with an isolated ALSA configuration.

MIT License (see LICENSE).

### Wi-Fi fixture

`tools/headless/with-fake-wifi.sh COMMAND` starts an in-memory fake
wpa_supplicant (`tools/headless/fake-wpa.py`, fictional networks only) and
`bananui-sysd` under a temporary root, then runs COMMAND with
`BANANUI_SYS_DIR` pointing at that sysd. Install the updated libbananui,
settings app and `bananui-sysd` first (`WIFI_SYSD` overrides the sysd path).

```sh
# Interactive: open Settings > 無線ＬＡＮ from the launcher.
tools/headless/with-fake-wifi.sh bananui-emu --scale 2.5

# Scripted screenshots: Wi-Fi top page, scan list, open-network confirmation,
# password entry (masked), save, saved networks and deletion.
SHOT_SCALE=2.5 APP=bananui-settings STEP=5 \
  tools/headless/with-fake-wifi.sh tools/headless/shot.sh /tmp/wifi \
  '-k Down -k Down -k Down -k Down -k Down -k Down -k Down -k Return' \
  '-k Return' '-k Down -k Return' '-k Escape' '-k Down -k Down -k Return' \
  '-k 2 -k 3 -k 4 -k 5 -k 6 -k 7 -k 8 -k 9' '-k BackSpace' '-k Return' '-k F1' \
  '-k 9 -k Return' '-k Return' '-k F1' \
  '-k Down -k Return' '-k Down -k Return' '-k Down -k Return' '-k Return'
```

The keys assume the stock settings menu (無線ＬＡＮ is the eighth entry). In the
password editor, Return commits the character being composed and ends input; as
in the APN editor, the left soft key (F1) then saves and Return edits again. The
first F1 above is refused (seven characters), the second saves.
