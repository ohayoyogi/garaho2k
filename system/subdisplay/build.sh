#!/bin/sh
# Build static armhf kyf31-subdisplay binary inside mm_chroot.sh.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
G2K=$(cd "$D/../.." && pwd)
mkdir -p "$G2K/out"
exec "$G2K/tools/scripts/mm_chroot.sh" "cd /work/garaho2k/system/subdisplay && arm-linux-gnueabihf-gcc -std=c11 -Os -Wall -Wextra -Werror -static -Iinclude subdisplay.c -o /work/garaho2k/out/kyf31-subdisplay"
