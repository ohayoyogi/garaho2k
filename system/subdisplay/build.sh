#!/bin/sh
# mm_chroot.sh bind-mounts mainline/ at its host path, so this directory is the same inside.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
K=$(cd "$D/../../.." && pwd)
exec "$K/tools/scripts/mm_chroot.sh" "cd '$D' && arm-linux-gnueabihf-gcc -std=c11 -Os -Wall -Wextra -Werror -static -Iinclude subdisplay.c -o ../../standalone/out/subdisplay/kyf31-subdisplay"
