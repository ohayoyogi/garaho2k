#!/bin/sh
# Apply output settings before the shell maps any surfaces.
#   BANANUI_LABWC_OUTPUT        the output's name (default: every output there is now)
#   BANANUI_LABWC_SCALE         its scale
#   BANANUI_LABWC_CUSTOM_MODE   its size, for an output without a screen
#   BANANUI_LABWC_SHELL         the shell
set -eu
scale=${BANANUI_LABWC_SCALE:?Set BANANUI_LABWC_SCALE}
outputs=${BANANUI_LABWC_OUTPUT:-$(wlr-randr | sed -n 's/^\([^ ][^ ]*\) .*/\1/p')} || outputs=
[ -n "$outputs" ] || echo "bananui labwc: no output to configure" >&2
for output in $outputs; do
    set -- --output "$output" --scale "$scale"
    if [ -n "${BANANUI_LABWC_CUSTOM_MODE:-}" ]; then
        set -- "$@" --custom-mode "$BANANUI_LABWC_CUSTOM_MODE"
    fi
    if ! wlr-randr "$@"; then
        echo "bananui labwc: could not configure $output" >&2
    fi
done
exec "${BANANUI_LABWC_SHELL:-/usr/local/libexec/bananui-shell}"
