#!/bin/sh
# SPDX-License-Identifier: MIT
# Check out one of the external repositories pinned in versions.lock at its commit.
#   fetch-pinned.sh linux-kyf31|linux-kyf39|lk2nd-kyf31|lk2nd-kyf39|micromidp|settings-daemons|kedl DEST
# DEST is created (shallow, only that commit) or, if it is already a checkout, moved to the
# commit. Private repositories need git credentials for github.com.
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$G2K/versions.lock"
[ $# -eq 2 ] || { echo "usage: $0 NAME DEST" >&2; exit 2; }
case $1 in
	linux-kyf31) url=$LINUX_REPO; rev=$LINUX_KYF31_COMMIT ;;
	linux-kyf39) url=$LINUX_REPO; rev=$LINUX_KYF39_COMMIT ;;
	lk2nd-kyf31) url=$LK2ND_REPO; rev=$LK2ND_KYF31_COMMIT ;;
	lk2nd-kyf39) url=$LK2ND_REPO; rev=$LK2ND_KYF39_COMMIT ;;
	micromidp) url=$MICROMIDP_REPO; rev=$MICROMIDP_COMMIT ;;
	settings-daemons) url=$SETTINGS_DAEMONS_REPO; rev=$SETTINGS_DAEMONS_COMMIT ;;
	kedl) url=$KEDL_REPO; rev=$KEDL_COMMIT ;;
	*) echo "unknown repository $1" >&2; exit 2 ;;
esac
D=$2
if [ "$(git -C "$D" rev-parse HEAD 2>/dev/null || true)" = "$rev" ]; then
	echo "$1: $D already at $rev"; exit 0
fi
mkdir -p "$D"
[ -e "$D/.git" ] || git init -q "$D"
git -C "$D" fetch -q --depth 1 "$url" "$rev"
git -C "$D" -c advice.detachedHead=false checkout -q --force FETCH_HEAD
echo "$1: $D at $(git -C "$D" rev-parse --short HEAD)"
