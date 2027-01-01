Bananui's user-facing shell, to be used with [labwc](https://github.com/labwc/labwc) (`data/labwc`)
or [phoc](https://gitlab.gnome.org/World/Phosh/phoc), and intended as a simple keypad-oriented replacement for phosh.

This repository contains a lot of code taken from phosh, slightly modified
to work with Bananui.

## Building

Use the Meson build system, just like with libbananui:

```
meson setup _build
ninja -C _build
ninja -C _build install
```

## Running

```
bananui-session
```

## Code style
The code is a mess. Some of the newer code uses GObject and the same coding
style as Phosh. Older code is written without any specific style.

## Contributing
Contributions are welcome. For a list of contributors, see <https://git.abscue.de/obp/bananui/shell/-/graphs/main>.


### Keypad and power

Hold EndCall for at least 1.5 seconds to open the power menu. A short press
ends calls; otherwise it closes the app in front and shows the standby at once
(the other apps keep running). The menu initially selects Cancel. Only an explicit
OK on Power off or Restart writes to the `power-request` FIFO. An initramfs
supervisor must create it and handle clean shutdown. The shell checks
`BANANUI_POWER_REQUEST`, then `BANANUI_SYS_DIR`, then `/run/bananui-sys` if it
exists, and finally `$XDG_RUNTIME_DIR`. Audio and USB use the same directory
lookup with `BANANUI_AUDIO_REQUEST`, `BANANUI_USB_REQUEST` and `BANANUI_USB_STATE`.

With `micromidp-dialog=true`, a short press over a running Java app opens
1 終了 (end), 2 中断 (suspend) and 3 キャンセル (cancel) instead. The digit keys
choose directly, D-pad and Enter work as in the power menu, and a second short
press of EndCall ends the app.

Idle defaults are 15 seconds to dim and 30 seconds to blank. The first key after
idle blank only wakes the display. Calls and lid-close handling inhibit idle
transitions; calls and notifications wake the output. `suspend-after-blank`
seconds after an idle blank (default 60, 0 for never), the shell writes `suspend`
to `power-request`; the supervisor then enters suspend-to-idle. It does not ask
during a call (it then holds the `bananui-call` kernel wake lock), while a USB
host is attached, within 5 seconds of a resume or 15 seconds of its last request. Sleeping a closed phone is left to the supervisor's side.

An app that should keep the display on while it runs (the TV) writes its pid to
`$XDG_RUNTIME_DIR/keep-awake/<name>`. While that process is alive the display
does not dim or blank; once the user blanks it with the power key it stays dark.
The shell removes files whose process is gone.

Configure `~/.config/bananui/shell.ini`, or `/etc/bananui/shell.ini` if the user
file is absent. Missing settings use defaults; zero disables each timeout.

```ini
[power]
dim-after=15
blank-after=30
suspend-after-blank=60
[keys]
user1=none
user2=none
user3=none
user3-long=touchpad
```

The `user1`–`user3` roles take `user1-long`–`user3-long` for a hold of 0.6 s; while one is set, that key's
short action runs on release instead of on press. The older `f1`–`f3` and `f1-long`–`f3-long` names remain aliases. `mail`, `mail-long`, `browser`, `browser-long`, and `side` configure the other roles. `touchpad` turns every
touchpad (a device udev tags `ID_INPUT_TOUCHPAD`) off or back on: the shell creates or removes
`/etc/bananui/touchpad-off` and replays those devices' uevents, and
`data/80-bananui-touchpad-off.rules` (copied to `/etc/udev/rules.d/`) makes
libinput ignore them while the flag exists.

### Top panel

The battery shows as an icon only; its number appears at 15% or below. Set
`battery-percent=true` to always show the number:

```ini
[panel]
battery-percent=false
```

### Mobile data and airplane mode

This section describes the wroomd backend. With ModemManager, the default, the same settings
apply, `bananui-mm-net` configures the interface and ModemManager holds the connection.

The shell keeps the radios in line with `shell.ini` and watches the file, so the
settings app only writes it:

```ini
[cellular]
data=true          ; start a data call on wroomd's default network (profile 1)
apn=povo.jp        ; empty or absent: the profile's (or wroomd's default) APN
[radio]
airplane=false
```

While `data` is on and airplane mode is off, it starts the call with
`Network.StartWithApn`, retries every 30 seconds until it is up (also after it
drops) and starts it again when the APN changes. Configuring the interface is left
to wroomd's `WROOMD_NET_HOOK`. Airplane mode soft-blocks the Wi-Fi and Bluetooth
rfkill switches and puts the modem in low power mode (`Slot.SetRadioPower`), which
also ends the data call; it is applied again whenever wroomd's slot appears, since
wroomd puts the modem online when it starts. Leaving it asks the DHCP client
(busybox udhcpc) to renew after 10 and 30 seconds, since blocking Wi-Fi drops its
routes. The quick settings panel (opened from the standby) has an airplane mode
row, with an on/off switch, above the brightness slider. The selected row is
highlighted; Up selects airplane mode, where Enter toggles the switch and Left or
Right turn it off or on. The selected slider shows arrows for Left and Right.

The top panel shows transmit/receive arrows next to the signal bars while a wroomd
network has an address. The bars themselves are the registration that calls and SMS
use, so they stay with mobile data off.

With wroomd (`[modem] backend=wroomd`), the shell still posts each incoming SMS fragment
directly from MessageReceived. In MM mode only bananui-smsd reads SMS objects.
The shell lists unacknowledged messages on startup, when the service appears
and on Stored, then acknowledges successful notifications with MarkNotified.
A store failure (StoreFailed, or StoreState when the service appears) stays as
a warning until StoreRecovered or a store that works again.
Both modes show SMS route warnings until the status file disappears.

The engraved F1/F2/F3 keys send Linux KEY_F5/F6/F7. Each accepts `none` (default),
`home` (show the standby; the apps keep running), `switcher` (list the running
apps: the key or Down moves on, Up back, 1-9 or Enter switches, Back closes), or
`launch:<desktop-id>` including the `.desktop` suffix. Desktop entries
are launched via GAppInfo; the setting is not a shell command.

While editing, the top panel shows Ab/AB/12/ab/あ/ア; # cycles modes. Digits,
number and phone fields start in 12. The left softkey opens the symbol grid:
D-pad selects, # changes page, Enter commits, Back or left softkey cancels.
Pages contain ASCII punctuation, Japanese symbols, and kaomoji. The right
softkey retains Japanese post-conversion. Star retains kana voicing behavior.

The shell's system soft-key protocol is described in [docs/softkeys.md](docs/softkeys.md), and the standby screen and notifications are documented in [docs/standby.md](docs/standby.md) (Japanese).
