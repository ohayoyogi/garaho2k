#!/bin/sh
# Run labwc with this directory's configuration and start.sh, and end it with the shell.
# For a session outside the phone (emulator, screenshots); the settings are start.sh's.
# As on the phone (boot/initramfs/kyf31-bananui), labwc needs -S: older ones also lack the
# input method protocol that the shell uses.
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
# No mouse pointer until a mouse moves there, as on the phone. Only labwc with
# patches/labwc knows this.
export LABWC_HIDE_CURSOR_AT_START=1
# The directory may have spaces, which -S would split.
export BANANUI_LABWC_START="$dir/start.sh"
exec labwc -C "$dir" -S "sh -c 'exec \"\$BANANUI_LABWC_START\"'"
