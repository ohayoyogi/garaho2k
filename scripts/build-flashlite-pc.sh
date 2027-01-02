#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the Flash Lite player for the emulator's Ubuntu package, inside the package's build
# tree (scripts/build-emulator-deb.sh runs this).
#   build-flashlite-pc.sh RUSTUP_INIT RUST JDK8 OUT
# RUST: where the toolchain is, or goes with the help of RUSTUP_INIT. JDK8: Ruffle compiles its
# ActionScript classes with it. OUT gets flashlite-player, its LICENSES and
# Ruffle's (RUFFLE-LICENSE.md).
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
init=$1 rust=$2 jdk=$3 out=$4
. "$G2K/versions.lock"
export RUSTUP_HOME="$rust/rustup" CARGO_HOME="$rust/cargo"
export SSL_CERT_FILE="$rust/ca-certificates.crt" CARGO_HTTP_CAINFO="$rust/ca-certificates.crt"
if [ ! -x "$CARGO_HOME/bin/cargo" ]; then
	"$init" -y --no-modify-path --profile minimal --default-toolchain "$RUST_VERSION"
fi
export PATH="$CARGO_HOME/bin:$jdk/bin:$PATH"
target=x86_64-unknown-linux-gnu
# No directory of the PC that built it in the program
export RUSTFLAGS="--remap-path-prefix=$CARGO_HOME=/rust/cargo --remap-path-prefix=$G2K=/garaho2k"
make -C "$G2K/ui/flashlite" TARGET=$target
mkdir -p "$out"
strip -o "$out/flashlite-player" "$G2K/ui/flashlite/target/$target/release/flashlite-player"
cd "$G2K/ui/flashlite"
python3 "$G2K/scripts/rust-licenses.py" $target > "$out/LICENSES"
cp "$G2K/ui/ruffle-player/LICENSE.md" "$out/RUFFLE-LICENSE.md"
