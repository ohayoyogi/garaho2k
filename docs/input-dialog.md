# bananui input dialog protocol, version 1 (draft by me; both sides implement exactly this)

Purpose: an application (first user: micromidp, a Java ME runtime that is NOT a GLib program and
may be built without Wayland) asks the shell to open the OS text entry dialog for one text field.
The user types there with the shell IME (kana, conversion, modes) and confirms or cancels; the
shell returns the final text. The dialog is generic so other programs can reuse it.

Transport: Unix stream socket `$XDG_RUNTIME_DIR/bananui-input-dialog`, created by the shell
(mode 0600, unlinked and recreated at start). UTF-8 lines terminated by `\n`, max 8192 bytes.
Fields are separated by one TAB. In text fields `\\`, `\t`, `\n` are escaped as `\\`, `\t`, `\n`.
Unknown commands get `err <id> unknown`; a client must ignore unknown lines from the shell.

Client -> shell:
- `hello 1 <app_id>`: first line. The shell answers `hello 1` (or closes on a bad version).
  app_id is the client's Wayland app_id; the shell uses it to restore focus to that window.
- `edit <id> <purpose> <hints> <maxlen>\t<title>\t<text>`
  - id: decimal, chosen by the client, unique per connection.
  - purpose: one of any, email, number, phone, url, decimal.
  - hints: comma list or `-`: password, sensitive, no-predict, caps-sentence, caps-word, caps-all.
  - maxlen: maximum length in UTF-16 code units (Java chars), 0 = unlimited.
  - title: the field label (may be empty). text: the current content.
  Only one dialog at a time: if one is open the shell answers `busy <id>`.
- `cancel <id>`: the client closes its request (e.g. the MIDlet changed screen). The shell closes
  the dialog without sending `done`, and answers `cancelled <id>`.

Shell -> client:
- `open <id>`: the dialog is shown.
- `done <id>\t<text>`: the user confirmed; text is final, already limited to maxlen and to the
  purpose (e.g. digits only for number/phone, as the shell can best enforce). The client still
  validates against its own constraints and keeps its old text if invalid.
- `cancelled <id>`: the user cancelled (Back/End), the client cancelled, or the dialog was closed
  for another reason (incoming call, lid closed, shell shutting down). The text is unchanged.
- `err <id> <reason>`: the request was rejected (bad syntax, too long).

Disconnecting closes any open dialog of that client. Password: the dialog masks the text
(the last typed character may be visible briefly, like phones do) and the shell must never log
the text of a password or sensitive request.
