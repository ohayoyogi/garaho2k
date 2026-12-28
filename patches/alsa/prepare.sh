#!/bin/sh
# Rebuild the path dependency from the exact crates.io archive: ARCHIVE, else the one in
# the cargo cache, else (a new workspace) downloaded.   prepare.sh [ARCHIVE]
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cache=${CARGO_HOME:-$HOME/.cargo}/registry/cache
crate=alsa-0.9.1
sha=ed7572b7ba83a31e20d1b48970ee402d2e3e0537dcfe0a3ff4d6eb7508617d43
archive=${1:-$cache/index.crates.io-1949cf8c6b5b557f/$crate.crate}
mkdir -p "$here/src"
tmp=$(mktemp -d "$here/src/build.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
if [ $# = 0 ] && [ ! -f "$archive" ]; then
    archive=$tmp/$crate.crate
    curl -fL --retry 3 -o "$archive" "https://static.crates.io/crates/alsa/$crate.crate"
fi
printf '%s  %s\n' "$sha" "$archive" | sha256sum -c -
tar -xzf "$archive" -C "$tmp"
(cd "$tmp/$crate" && GIT_CEILING_DIRECTORIES="$tmp" git apply "$here/0001-armhf-time64.patch")
dest=$here/src/$crate
if [ -d "$dest" ]; then
    diff -qr "$dest" "$tmp/$crate" || {
        echo "Move the old $dest aside and retry." >&2
        exit 1
    }
else
    mv "$tmp/$crate" "$dest"
fi
