#!/bin/bash
# Start Codex (the host's static x86_64 build) inside the Debian 13 armhf rootfs that
# bananui is built in, as the invoking user (uid 1000). Commands Codex runs there are armhf and go
# through the host's qemu-arm binfmt; builds install into the rootfs's /usr/local, which
# that user owns, and headless screenshots work as in bananui-src/tools/shot.sh.
# Only bananui-src (read-write, at /work/bananui-src) and ~/.codex are mounted in.
# Mounts live in a private mount namespace (unshare -m) and vanish on exit.
#
# Usage: trixie_codex.sh [codex args...]
set -eu
K=$(cd "$(dirname "$0")/../.." && pwd)
C=$K/rootfs-trixie-armhf
args=$(printf ' %q' "$@")

exec sudo unshare -m --propagation private bash -c '
set -eu
C="$1"; K="$2"; ARGS="$3"; T="$4"; H="$5"; N="$6"
mount --make-rprivate /
for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
mount -t tmpfs tmpfs "$C/tmp"
mkdir -p "$C/work/bananui-src" "$C$H/.codex"
mount --bind "$K/bananui-src" "$C/work/bananui-src"
mount --bind "$H/.codex" "$C$H/.codex"
cp /etc/resolv.conf "$C/etc/resolv.conf"
chroot --userspec=1000:1000 "$C" env -i HOME="$H" USER="$N" TERM="$T" LANG=C.UTF-8 LC_ALL=C.UTF-8 \
    PATH=/usr/local/bin:/usr/bin:/bin bash -c "cd /work/bananui-src && exec $H/.codex/packages/standalone/current/bin/codex$ARGS"
' _ "$C" "$K" "$args" "${TERM:-xterm-256color}" "$HOME" "$(id -un)"
