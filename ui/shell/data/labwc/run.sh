#!/bin/sh
# Run labwc with this directory's configuration and start.sh, and end it with the shell.
# For a session outside the phone (emulator, screenshots); the settings are start.sh's.
# As on the phone (boot/initramfs/kyf31-bananui), labwc needs -S: older ones also lack the
# input method protocol that the shell uses.
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
# The directory may have spaces, which -S would split.
export BANANUI_LABWC_START="$dir/start.sh"
exec labwc -C "$dir" -S "sh -c 'exec \"\$BANANUI_LABWC_START\"'"
