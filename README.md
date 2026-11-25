# bananui emulator

Run the bananui feature-phone UI (phoc + bananui-shell + apps) in a window on an ordinary
Linux desktop, for people without the phone. A fake modem stands in for wroomd, and the
battery and backlight are fake too; nothing touches the host's radios, modem or power.

## Running

Install bananui (libbananui2, bananui-shell, bananui-utilities) and this package, then:

```sh
bananui-emu                 # screen and keypad in one window on Wayland (or X11)
bananui-emu --two-windows   # nested screen and keypad in separate windows
bananui-emu --no-keypad     # nested screen only
bananui-emu --scale 1       # change the phone UI scale
bananui-emu --headless      # no window, for scripted screenshots (grim -o HEADLESS-1)
```

Settings, messages and contacts are kept in `~/.local/share/bananui-emu`
(`BANANUI_EMU_HOME` to change). The device profile is `emulator.ini`.

The default window displays the screen above the keypad. Mouse and touch operate the
keypad; PC keys while the window has focus send the same phone keys. The screen itself
does not respond to clicks. If screencopy is unavailable, the launcher falls back to
two windows. In two-window mode, focus the keypad window to forward PC keys.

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

MIT License (see LICENSE).
