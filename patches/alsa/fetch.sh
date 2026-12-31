#!/bin/sh
# SPDX-License-Identifier: MIT
# Download the crates.io archive prepare.sh starts from to patches/alsa/dl/ and check it.
# Runs on the host (the build chroot, where prepare.sh runs, has no curl/wget).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$here/crate"
f=$here/dl/$crate.crate
check() { printf '%s  %s\n' "$sha" "$1" | sha256sum -c -; }
if [ ! -f "$f" ]; then
    mkdir -p "$here/dl"
    curl -fL --retry 3 -o "$f.part" "https://static.crates.io/crates/alsa/$crate.crate"
    check "$f.part"
    mv "$f.part" "$f"
fi
check "$f"
