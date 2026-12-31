#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0
# Run on the host with the trixie armhf libraries, without a privileged chroot.
set -eu
if (( $# < 3 || $# > 4 )); then
    echo "usage: $0 ROOTFS NEW_OUTPUT_DIR PLAYER [UNPATCHED_PLAYER]" >&2
    exit 2
fi
tests=$(cd "$(dirname "$0")" && pwd)
root=$(realpath -e "$1")
out=$(realpath -m "$2")
player=$(realpath -e "$3")
qemu=$(command -v qemu-arm-static || command -v qemu-arm)
test -f "$root/usr/lib/arm-linux-gnueabihf/libasound.so.2"
mkdir "$out"
# Only redirect library and system paths. In particular, don't let -L
# substitute the rootfs device nodes for our private /dev.
mkdir "$out/prefix"
ln -s "$root/lib" "$root/usr" "$root/etc" "$out/prefix/"
python3 -B "$tests/../../flashlite-standby/make_sound_corpus.py" "$out"
ulimit -c 0

run_player() {
    local name=$1
    # The null PCM opens /dev/null for polling. If the sandbox has no
    # /dev/snd mount point, create both paths on a private tmpfs.
    unshare -Urm --propagation private sh -ec '
        if [ ! -d /dev/snd ]; then
            mount -t tmpfs tmpfs /dev
            mkdir /dev/snd
            touch /dev/null
        fi
        mount -t tmpfs -o mode=755 tmpfs /dev/snd
        test -z "$(ls -A /dev/snd)"
        exec "$@"
    ' _ env -i PATH="$PATH" HOME="$out" LC_ALL=C.UTF-8 \
        DBUS_SESSION_BUS_ADDRESS="unix:path=$out/no-bus" \
        DBUS_SYSTEM_BUS_ADDRESS="unix:path=$out/no-bus" \
        ALSA_CONFIG_PATH="$tests/asound-file.conf" FLASHLITE_TEST_WAV="$out/$name.wav" \
        timeout 60 "$qemu" -L "$out/prefix" "$2" --display none --renderer cpu \
        --audio alsa --frames 40 "$out/snd_event.swf" >"$out/$name.log" 2>&1
}

if (( $# == 4 )); then
    status=0
    original=$(realpath -e "$4")
    run_player original "$original" 2>"$out/original-runner.log" || status=$?
    # An unrelated crash before the file PCM opened is not a reproduction.
    if [[ $status != 139 || ! -f "$out/original.wav" ]]; then
        echo "Expected SIGSEGV after PCM open, got $status. See $out/original.log" >&2
        exit 1
    fi
    echo "Original player: SIGSEGV after PCM open"
fi
run_player fixed "$player"
grep -F 'PCM 開始' "$out/fixed.log"
python3 -B "$tests/wavcheck.py" "$out/fixed.wav" >"$out/fixed.txt"
cat "$out/fixed.txt"
grep -q '^48000 Hz, 2 ch, S16,' "$out/fixed.txt"
grep -Eq ' audio, ~4[34][0-9]\.[0-9] Hz' "$out/fixed.txt"
