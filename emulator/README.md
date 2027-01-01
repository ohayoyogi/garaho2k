# bananui emulator

Desktop emulator that runs the garaho2k / bananui feature-phone UI (`labwc` + `bananui-shell` + apps) in a window on an ordinary Linux desktop. A fake modem stands in for ModemManager or wroomd, and the battery and backlight are simulated; nothing touches the host's radios, modem, or power management.

## Running

Install `libbananui2`, `bananui-shell`, `bananui-utilities`, and this package (or install the Ubuntu 24.04 `.deb` from the release page), then launch:

```sh
bananui-emu                 # screen and keypad in one window on Wayland (or X11)
bananui-emu --two-windows   # nested screen and keypad in separate windows
bananui-emu --no-keypad     # nested screen only
bananui-emu --scale 1       # change the phone UI scale
bananui-emu --headless      # no window, for scripted screenshots (grim -o HEADLESS-1)
bananui-emu --modem-backend wroomd
```

- The compositor is `labwc` (0.8 or later, for `-S` and the input method protocol; the Ubuntu package bundles the patched build) and the default modem backend is fake ModemManager. `--modem-backend` exports `BANANUI_MODEM_BACKEND` for the entire session.
- The default window shows the screen above the keypad. Mouse/touch operates the keypad, and PC keys forward phone keys while focused (the screen itself does not respond to clicks). If screencopy is unavailable, the launcher falls back to two windows (focus the keypad window to forward PC keys).
- Closing the window (either window in two-window mode), pressing `Ctrl+C`, or closing the launching terminal terminates all emulator processes cleanly.
- `bananui-sysd` runs on a scratch tree so screen recording works (`F5`; requires `wf-recorder` and `ffmpeg`). `bananui-alarmd` rings alarms while the emulator is running. Audio goes to the host sound server.

### State directory and confinement

- Settings, messages, and contacts are stored in `~/.local/share/bananui-emu` (overridable via `BANANUI_EMU_HOME`). The device profile is `emulator.ini`.
- The phone's home directory is `home/` inside the state directory (not the host user's home). Copy files you want to access inside the emulator into the state directory (e.g. `data/bananui-utils/files/`).
- Initial settings are copied once from `devices/common/` (`home.ini`, `input-method.ini`) and KYF31's `shell.ini` merged with `data/shell.ini`. Remove `config/bananui` in the state directory to reset to current defaults.
- With Linux Landlock (5.13+, enabled by default on Ubuntu and Debian), `bananui-emu-confine` restricts processes inside the emulator from reading, modifying, moving, or deleting files outside the state directory, runtime directory, `/tmp`, and required devices (system files remain read-only). Landlock protects file contents and paths only—not permissions, timestamps, extended attributes, or desktop IPC sockets (display, session bus, sound server).

### J2ME runtime

The Ubuntu package bundles `micromidp` (32-bit x86 build with its required 32-bit libraries, launched via `micromidp-launch`). Copy a `.jar` or `.kjx` file into `data/bananui-utils/files/` inside the state directory, open it from the data folder app to register it, and run it from the J2ME app (`F6` or long-press `F4`). J2ME audio goes to `aplay`, and network-capable MIDlets use the PC's network.

### Key bindings

| Phone key (also on the on-screen keypad) | PC key |
|---|---|
| Soft keys left / right | `F1` / `F2` |
| OK, arrows | `Enter`, arrow keys |
| Clear | `BackSpace` |
| Call / End (home) | `F9` / `F10` |
| Mail / Browser (lower soft keys) | `F3` / `F4` |
| Engraved F1–F3 | `F5`–`F7` |
| Side key | `F8` |
| `0`–`9` | Digit keys |
| `*` / `#` | Keypad `*` / `/` (or `F11` / `F12`) |

### Simulating phone events

`bananui-emu` prints its private D-Bus address on startup. In another terminal:

```sh
export DBUS_SYSTEM_BUS_ADDRESS=...     # as printed by bananui-emu
bananui-emu-modem-ctl sms 090-0000-0001 'テストメッセージ'
bananui-emu-modem-ctl call 090-0000-0001
bananui-emu-modem-ctl hangup
bananui-emu-modem-ctl signal 2
bananui-emu-modem-ctl roam on
bananui-emu-modem-ctl sim absent
bananui-emu-modem-ctl data on
```

With the default ModemManager backend, multipart SMS, registration, SIM lock, and SIM hot-swap events are also supported (for a wroomd session, export `BANANUI_MODEM_BACKEND=wroomd` in the control terminal):

```sh
bananui-emu-modem-ctl sms-multipart 090-0000-0001 '連結テスト'
bananui-emu-modem-ctl registration off   # "on" to restore service
bananui-emu-modem-ctl sim locked         # "sim puk" for the PUK prompt
bananui-emu-modem-ctl sim present        # restore an unlocked SIM

# Simulate SIM hot-swap
bananui-emu-modem-ctl modem-remove
bananui-emu-modem-ctl modem-export absent
bananui-emu-modem-ctl modem-remove
bananui-emu-modem-ctl modem-export present
```

Multipart SMS emits `Added` in `RECEIVING` state and publishes the assembled text after ~2 seconds. Data changes Bearer properties with a documentation-only IPv4 address (no real traffic is sent).

## Fake modem implementation (`bananui-emu-modem`)

`bananui-emu-modem` is a wroomd-compatible fake modem written in C with GLib/GDBus. It owns `de.abscue.obp.Wroomd` on the emulator's private bus (`DBUS_SYSTEM_BUS_ADDRESS`) and must never be pointed at the real system bus. Sent and received SMS are appended to `${XDG_STATE_HOME:-$HOME/.local/state}/bananui-emu-modem/messages.log`.

| Interface | Supported members |
|---|---|
| `ObjectManager` | Slot, network, and call add/remove signals |
| `Wroomd` | `Version` |
| `Slot` | SIM, registration, signal, roaming properties; `Activate`, `Deactivate`, `Dial`, `SetPowerSave`, `SetRadioPower`, `SendMessage`, SMS signals |
| `Network` | APN, IPv4/IPv6 state and settings; `Start`, `StartWithApn`, `Stop` |
| `Call` | `Number`, `Direction`, `State`; `Accept`, `Hangup` |
| `Emulator` | `Execute` (used by `bananui-emu-modem-ctl`) |

Not simulated in the wroomd fake modem: real data traffic, multiple simultaneous calls or SIMs, PIN unlock, SMS segmentation/delivery reports, radio power persistence across restarts.

## Building and testing

```sh
meson setup _build
meson compile -C _build
meson test -C _build --print-errorlogs
meson install -C _build
```

- The `private-bus-mm` test runs installed clients (`bananui-smsd`, `bananui-calllogd`, `kyf31-callaudio` with an isolated ALSA config) and checks shell notifications when run as an unprivileged user with `labwc`, `wlr-randr`, `grim`, and `dbus-monitor`.

### Headless screenshot script

```sh
BANANUI_MODEM_BACKEND=mm SHOT_RUNTIME_DIR=/tmp/emu-shot \
    tests/shot.sh "$(command -v bananui-emu-modem-mm)" "$PWD/bananui-emu-modem-ctl" /tmp/emu-frames
```

Requires `bananui-smsd`. Set `SHOT_ALLOW_ROOT=1` inside a chroot where `labwc` cannot allocate buffers as an unprivileged user.

### Wi-Fi test fixture

`tools/headless/with-fake-wifi.sh COMMAND` starts an in-memory fake `wpa_supplicant` (`tools/headless/fake-wpa.py`, fictional networks only) and `bananui-sysd` under a temporary root, then runs `COMMAND` with `BANANUI_SYS_DIR` set (`WIFI_SYSD` overrides the sysd path).

```sh
# Interactive session (Settings > 無線ＬＡＮ)
tools/headless/with-fake-wifi.sh bananui-emu --scale 2.5

# Scripted screenshot sequence
SHOT_SCALE=2.5 APP=bananui-settings STEP=5 \
  tools/headless/with-fake-wifi.sh tools/headless/shot.sh /tmp/wifi \
  '-k Down -k Down -k Down -k Down -k Down -k Down -k Down -k Return' \
  '-k Return' '-k Down -k Return' '-k Escape' '-k Down -k Down -k Return' \
  '-k 2 -k 3 -k 4 -k 5 -k 6 -k 7 -k 8 -k 9' '-k BackSpace' '-k Return' '-k F1' \
  '-k 9 -k Return' '-k Return' '-k F1' \
  '-k Down -k Return' '-k Down -k Return' '-k Down -k Return' '-k Return'
```

## License

MIT License (see [LICENSE](LICENSE)).
