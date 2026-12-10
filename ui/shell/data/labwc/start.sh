#!/bin/sh
# Apply output settings before the shell maps any surfaces.
set -eu
output=${BANANUI_LABWC_OUTPUT:?Set BANANUI_LABWC_OUTPUT}
scale=${BANANUI_LABWC_SCALE:?Set BANANUI_LABWC_SCALE}
set -- --output "$output" --scale "$scale"
if [ -n "${BANANUI_LABWC_CUSTOM_MODE:-}" ]; then
    set -- "$@" --custom-mode "$BANANUI_LABWC_CUSTOM_MODE"
fi
if ! wlr-randr "$@"; then
    echo "bananui labwc: could not configure $output" >&2
fi
exec "${BANANUI_LABWC_SHELL:-/usr/local/libexec/bananui-shell}"
