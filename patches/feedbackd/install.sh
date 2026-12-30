#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
dest=${DESTDIR:-/}
set -- "$root"/out/feedbackd_*+kyf31_*.deb "$root"/out/feedbackd-common_*+kyf31_*.deb "$root"/out/libfeedback-0.0-0_*+kyf31_*.deb "$root"/out/gir1.2-lfb-0.0_*+kyf31_*.deb "$root"/out/libfeedback-dev_*+kyf31_*.deb
for package do
  [ -f "$package" ] || { echo '先に build.sh を実行してください。' >&2; exit 1; }
done
# Preserve existing package payloads as well as the two local configuration files. Backups go
# to their own tree: a copy of a .so beside the original would be picked up by ldconfig.
backup="$dest/var/backups/kyf31-feedback"
save() {
  [ -e "$backup/$1" ] || [ -L "$backup/$1" ] || { mkdir -p "$(dirname -- "$backup/$1")" && cp -a "$dest/$1" "$backup/$1"; }
}
mkdir -p "$dest"
for package do
  dpkg-deb --fsys-tarfile "$package" | tar -tf - | while IFS= read -r entry; do
    path=${entry#./}
    if [ -f "$dest/$path" ] || [ -L "$dest/$path" ]; then save "$path"; fi
  done
done
# Install the override before dpkg so the vendor rule cannot claim the LEDs.
dev="$root/../../devices/common"
for item in "$dev/udev/90-feedbackd.rules:etc/udev/rules.d/90-feedbackd.rules" \
    "$dev/feedbackd/theme.json:usr/share/feedbackd/themes/kyocera,kyf31.json" \
    "$root/sound/asound.conf:etc/asound.conf" \
    "$root/sound/org.sigxcpu.Feedback.service:usr/local/share/dbus-1/services/org.sigxcpu.Feedback.service"; do
  source=${item%%:*}
  path=${item#*:}
  if [ -e "$dest/$path" ] || [ -L "$dest/$path" ]; then save "$path"; fi
  install -Dm644 "$source" "$dest/$path"
done
if [ "$dest" = / ]; then
  dpkg -i "$@"
else
  for package do dpkg-deb -x "$package" "$dest"; done
fi
