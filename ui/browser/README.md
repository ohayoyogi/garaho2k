<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Keypad Browser

A web browser for phones that have only a numeric keypad and a D-pad
(feature phones, flip phones). It is built on WebKitGTK 6.0 and GTK 4 and runs
on any Linux Wayland session. It also runs on a normal desktop for
development.

[日本語の説明 (README.ja.md)](README.ja.md)

## Features

- **Link mode** (default): Up/Down move through links and form fields in
  reading order. If the next link is far away, the page scrolls instead, so
  you can read text that has no links. Left/Right move along a line of links,
  scroll a wide page sideways, or jump to the next column.
- **Pointer mode** (`*`, also in the menu): a virtual cursor that the D-pad
  moves, with acceleration, for phones without a touchpad. At the screen edge
  the page scrolls. A real touchpad, touch sensor or mouse works at any time,
  in either mode, and the virtual cursor follows it.
- **Number-key shortcuts** that you can change in a config file (see below).
- **A soft-key bar** at the bottom shows what the left, centre and right keys
  do right now. When the phone's shell draws soft-key labels itself (the
  `bananui-softkeys` socket protocol, see `src/kb-softkeys.h`), the browser
  sends its labels there instead, including the two lower soft keys.
- **Text input** uses the standard GTK input method (Wayland text-input-v3),
  so the system IME works. Fields are highlighted first and only become active
  when you press Select, so moving over a form does not start the IME.
- `<select>` lists open as a full-screen list. JavaScript `alert`,
  `confirm` and `prompt` dialogs work with the keypad.
- A mobile user agent and a 320-CSS-pixel layout viewport, so sites send
  their mobile pages. Zoom (1/3) reflows the page, so it works as a readable
  text zoom.
- Bookmarks, history (plain text files), downloads to the XDG download
  folder, built-in start and error pages, and a clear certificate-error page.
- Tabs (8 by default). Only the current tab has a live page; the others keep
  their back/forward history and reload when you switch to them, so more
  tabs cost almost no memory.
- Low memory: one web process, the "document viewer" cache model, and a
  memory limit for the web process. Images and JavaScript can be switched off
  from the menu.
- English and Japanese user interface.

## Keys

| Key | Link mode | Pointer mode |
|---|---|---|
| Up / Down | previous / next link or field | move the cursor |
| Left / Right | link on the same line, sideways scroll, other column | move the cursor |
| Centre (Enter) | open the link, edit the field, choose from a list | click |
| Left soft key (F1 or XF86KbdLcdMenu1) | menu | menu |
| Right soft key (F2 or XF86KbdLcdMenu2) | back | back |
| Lower soft keys (F3 / F4) | page up / down | |
| Clear (BackSpace) | back (deletes text inside a field) | back |
| 1 / 3 | zoom out / in | |
| 2 / 8 | page up / down | |
| 4 / 6 | back / forward | |
| 5 | address or search | |
| 7 / 9 | top / bottom of the page | |
| 0 | bookmarks | |
| * | switch between link and pointer mode | |
| # | reload (stop while loading) | |

Inside a text field, the keys belong to the field: digits type text and
BackSpace deletes. The right soft key ("Done") leaves the field, and so do
Up/Down in a one-line field.

On the last page of the history, Back closes the tab; on the only tab it asks
you to press Back once more to quit.

On a desktop there are also: Ctrl+L address, Ctrl+T new tab, Ctrl+W close
tab, Ctrl+Tab next tab, Ctrl+D add bookmark, Ctrl+H history, Ctrl+B
bookmarks, Ctrl+R/F5 reload, Alt+Left/Right back/forward, Ctrl+Q quit,
Escape as the right soft key and the Menu key as the left one.

## Configuration

Settings are read in this order, later files overriding earlier ones:

1. built-in defaults;
2. `keypad-browser/config.ini` in each directory of `$XDG_CONFIG_DIRS`
   (a device or distribution default);
3. `~/.config/keypad-browser/config.ini`;
4. a file given with `--config FILE`.

[`data/config.ini.example`](data/config.ini.example) lists every setting
with its default and an explanation. Key bindings are in the `[keys]` group:
`action=key;key`. For example, for a phone whose soft keys send F3/F4 and
that uses 5 for page down:

```ini
[keys]
soft-left=F3
soft-right=F4
page-down=5
address=asterisk
```

Key names are GDK/xkbcommon keysym names (`Return`, `F1`, `asterisk`,
`numbersign`, `KP_5`, `XF86Back` ...), a single character such as `*`, and
optional modifiers such as `<Control>l`. To find the name of a key, run
`wev` or `xkbcli interactive-wayland` and press it.

Actions: `up`, `down`, `left`, `right`, `select`, `soft-left`,
`soft-right`, `back`, `menu`, `go-back`, `go-forward`, `reload`,
`address`, `bookmarks`, `history`, `page-up`, `page-down`, `top`,
`bottom`, `zoom-in`, `zoom-out`, `zoom-reset`, `pointer-toggle`, `tabs`,
`new-tab`, `next-tab`, `close-tab`, `add-bookmark`, `images-toggle`,
`quit`.

Files:

| What | Where |
|---|---|
| bookmarks | `~/.local/share/keypad-browser/bookmarks.tsv` |
| history | `~/.local/share/keypad-browser/history.tsv` |
| cookies, site data | `~/.local/share/keypad-browser/` |
| cache | `~/.cache/keypad-browser/` |
| zoom, image and JavaScript switches | `~/.local/state/keypad-browser/state.ini` |
| downloads | `$XDG_DOWNLOAD_DIR` (or `~/Downloads`) |

The bookmark and history files have one entry per line,
`time<TAB>url<TAB>title`, oldest first. You can edit them with any text
editor while the browser is not running.

The menu's User agent entry selects the configured default or an au, docomo,
or SoftBank feature-phone preset for the current host. The selection is saved
per host; choosing Default removes it. No terminal or subscriber ID is added.

## Devices without a usable GPU

Set this in the config:

```ini
[rendering]
software-rendering=true
```

The browser then never opens a GPU: GTK draws with cairo, Mesa uses
llvmpipe for the few EGL calls WebKit makes, and page buffers go through
shared memory. Keep `hardware-acceleration=true`: WebKit's compositing then
still runs on the CPU, and on a 4-core Cortex-A7 it was about twice as fast
to first paint and several times smoother to scroll than with it off.

Each environment variable that this sets can still be overridden from the
environment; see `force_software_rendering()` in `src/main.c`.

### Sandbox in a chroot

WebKitGTK runs web content in a bubblewrap sandbox. Inside a chroot whose
root is not a mount point, bubblewrap fails with
`Failed to make / slave: Invalid argument`. Start the browser in a private
mount namespace where `/` is a bind mount (as root):

```sh
mkdir -p /run/kb-root
unshare -m --propagation unchanged sh -c \
  'mount --rbind / /run/kb-root && cd /run/kb-root && exec chroot . keypad-browser'
```

## Building

Dependencies: meson, a C compiler, GTK ≥ 4.12, WebKitGTK 6.0 (≥ 2.44),
gettext. On Debian/Ubuntu:

```sh
sudo apt install meson gcc gettext libgtk-4-dev libwebkitgtk-6.0-dev
meson setup _build
ninja -C _build
./_build/src/keypad-browser --size 240x320 https://example.org/
```

`meson install -C _build` installs the program, the translations, the
desktop file and the example config.

## Tests

```sh
meson test -C _build                 # unit tests
meson test -C _build --suite slow    # also the smoke test (needs weston)
```

- `test-keymap`: key name parsing, default bindings, config files, and how
  typed text becomes a URL or a search.
- `test-store`: bookmark/history files.
- `test-linkorder`: the reading-order and Up/Down/Left/Right logic of
  `data/nav.js`, run in JavaScriptCore without a DOM.
- `smoke-test.sh`: starts the browser under a headless weston on
  `tests/data/nav-test.html`, presses keys with `--run-actions` and checks
  which element has the focus after each one. Set `KB_SMOKE_DISPLAY=1` to
  use the Wayland display you are in instead of weston (e.g. on a phone).

The test options can also be used by hand:

```sh
keypad-browser --new-instance --print-timing --print-focus \
  --run-actions=down,down,select,wait,go-back,open:example.com https://example.org/
```

Action names are those of the `[keys]` group, plus `wait` (do nothing for
one step) and `open:URL`.

## How it works

- `src/kb-window.c` — the window: title bar, page area, soft-key bar, the
  menu and other lists, the address page, tabs, downloads, dialogs and key
  handling. A background tab is stored as WebKit session state
  (`webkit_web_view_get_session_state()`) and its view is destroyed.
- `data/nav.js` — injected into every page in an isolated script world (page
  scripts cannot see it). It finds links and fields, orders them, moves the
  highlight, scrolls, and reports when a text field gains focus.
- `src/kb-keymap.c`, `src/kb-config.c`, `src/kb-store.c` — key bindings,
  settings, bookmark/history files (no WebKit dependency; unit-tested).
- `src/kb-pages.c` — the start page (`keypad:start`) and error pages.

The layout viewport is emulated with WebKit's page zoom: the zoom level is
`window width / viewport-width × user zoom`, so a 192-pixel-wide window lays
pages out at 320 CSS pixels.

## Known limitations

- Clicks in pointer mode and on links are synthetic DOM events. Pages that
  need a trusted user gesture (some pop-ups, file pickers, full-screen
  video) may not react.
- Links inside `<iframe>`s are not reached in link mode; use pointer mode.
- In a text field inside an `<iframe>`, Up/Down may stay in the field;
  press the right soft key (Done) first.
- Multiple-choice `<select multiple>` toggles one option per Select press.
- A second start of the program brings the running window forward but does
  not open the URL given on the command line.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE). Every source file carries an SPDX
header.
