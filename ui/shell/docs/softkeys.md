# System soft keys

The shell reserves a constant-height bottom strip on the primary output using a
layer-shell surface and a positive exclusive zone. It uses OVERLAY while an app
has focus and TOP while a shell layer has keyboard focus. The four cells correspond
to F1, F2, F3 and F4, in reading order; the centre shape represents Enter and
has no text. Home, settings, dialer, call and slot screens use the OVERLAY layer below
the top panel and retain their own controls. Ordinary apps get
the smaller usable area; unmodified apps receive an empty bar. The existing IME candidate overlay may cover the bar while visible; the
subdisplay is independent of the bar.

## Wire protocol, version 1

Connect an AF_UNIX SOCK_STREAM socket to `$XDG_RUNTIME_DIR/bananui-softkeys`.
The stream consists of UTF-8 lines ending in LF, at most 4096 bytes before LF.
Clients must send `hello 1 APP_ID` first, where APP_ID is the exact xdg-toplevel
app_id and contains no whitespace or control characters. It is not changed to
identify a window. Commands after hello are:

* `title TEXT` sets the optional exact xdg-toplevel title.
* `labels TL<TAB>TR<TAB>BL<TAB>BR` replaces all four labels; empty fields clear cells.
* `clear` clears all four labels.
* `bye` closes the connection.

In TEXT and labels, encode backslash as `\\`, tab as `\t`, LF as `\n`, and CR as
`\r`. Other backslash escapes and invalid UTF-8 are errors. Lines exceeding the
limit, malformed commands, and invalid hello terminate the connection. A client
must not depend on replies or focus notifications. Closing the connection drops
its labels. Clients must handle partial writes and SIGPIPE, close on window
teardown, and reconnect and resend hello, title and labels after a shell restart.

The shell chooses among connections for the activated foreign toplevel's app_id.
If any has a title equal to that toplevel's title, only matching connections are
eligible; otherwise all connections with that app_id are eligible. The most
recent hello, title, clear, or labels update wins among eligible connections. No activated toplevel or no
matching connection means four empty labels. With identical app_id and title,
or without matching titles, independent windows cannot be distinguished; the
most recent update is an approximation. This protocol is for cooperating local
clients and does not authenticate ownership of an app_id.

A non-GLib client can use socket/connect, snprintf and a bounded UTF-8 escaping
routine, then write all bytes in a loop (handling EINTR and a closed socket).
For example, connect, send `hello 1 example-app\n`, optionally
`title Example\n`, and `labels 戻る\t設定\t\t\n`; on a screen change send
another labels line, and close the socket when the window goes away. This does
not require Wayland extensions or an extra library.

The server accepts up to 64 simultaneous connections and restricts the socket
to the runtime-directory owner. It does not send responses.

## Library and priorities

`bSetSystemSoftkeys` associates a persistent connection with a `bWindow`, sends
the window's existing app_id and title and replaces all four labels. It returns
false when the shell socket is unavailable so an app can retain an in-window
fallback. The old `bSoftkeyPanel` API and structure are unchanged. The library
owns connection cleanup with the window and retries on the next API call after a lost connection.

The input method does not override labels in version 1. A future internal IME
override can take precedence over the selected app while composing, then reveal
the saved app labels when composition ends, without changing the client wire
protocol.

The current library ignores later xdg-toplevel size changes after the first
configure. Changing this safely requires managing buffers still in compositor
use and testing resize while a frame is pending; it is left unchanged here.
The fixed bar is present before apps map. In phoc, fullscreen clients cover TOP
and ignore the exclusive zone; clients using this bar must reserve the bottom
40 logical pixels in their own drawing. Verify overlay interactions on the
target compositor.

## Isolated incoming-call fixture

`tests/mock-wroomd-call` owns the Wroomd name on the **session** bus and exports
one incoming ringing call without a modem. `BANANUI_FAKE_CALL_NUMBER` supplies
an optional fictitious display number. Run it in a fresh `dbus-run-session` and
point only the test shell's `DBUS_SYSTEM_BUS_ADDRESS` at that session bus. Do
not connect the fixture to the real system bus. The fixture implements display
state only; it cannot place, answer, or reject a real call.

`tests/mock-call-shot.sh` wraps this fixture in a private session bus and a
headless compositor. It refuses to run as root so the test shell cannot acquire
real kernel wake locks. It requires phoc and grim and takes the fixture binary,
headless phoc configuration, shell binary and output image as arguments.
