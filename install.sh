#!/bin/sh
set -eu
# Install into an explicit staging root. Activation is deliberately separate.
: "${DESTDIR:?DESTDIR を指定してください}"
case "$DESTDIR" in /) printf '%s\n' '実機への直接インストールは未対応です。ステージング先を指定してください。' >&2; exit 1;; esac
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
install -Dm644 "$root/udev/90-feedbackd.rules" "$DESTDIR/etc/udev/rules.d/90-feedbackd.rules"
install -Dm644 "$root/themes/kyf31.json" "$DESTDIR/usr/share/feedbackd/themes/kyf31.json"
