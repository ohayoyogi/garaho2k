#!/bin/sh
# SPDX-License-Identifier: MIT
# Rebuild the path dependency from the exact crates.io archive: ARCHIVE, else the one in
# the cargo cache, else (a new workspace) the one fetch.sh downloaded.   prepare.sh [ARCHIVE]
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cache=${CARGO_HOME:-$HOME/.cargo}/registry/cache
. "$here/crate"
archive=${1:-$cache/index.crates.io-1949cf8c6b5b557f/$crate.crate}
if [ $# = 0 ] && [ ! -f "$archive" ]; then
    archive=$here/dl/$crate.crate
    [ -f "$archive" ] || { echo "no $crate.crate: run patches/alsa/fetch.sh on the host" >&2; exit 1; }
fi
mkdir -p "$here/src"
tmp=$(mktemp -d "$here/src/build.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
printf '%s  %s\n' "$sha" "$archive" | sha256sum -c -
tar -xzf "$archive" -C "$tmp"
if command -v git > /dev/null; then
    (cd "$tmp/$crate" && GIT_CEILING_DIRECTORIES="$tmp" git apply "$here/0001-armhf-time64.patch")
else
    # The build tree of the emulator's package has none.
    patch -s -d "$tmp/$crate" -p1 < "$here/0001-armhf-time64.patch"
fi
dest=$here/src/$crate
if [ -d "$dest" ]; then
    diff -qr "$dest" "$tmp/$crate" || {
        echo "Move the old $dest aside and retry." >&2
        exit 1
    }
else
    mv "$tmp/$crate" "$dest"
fi
