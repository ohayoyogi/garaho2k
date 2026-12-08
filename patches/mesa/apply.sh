#!/bin/sh
# Clone (if missing) Mesa at MESA_BASE_COMMIT and apply Garaho2k A304 patches.
# Usage: apply.sh [--check] [--experimental] TARGET_DIR
set -eu
P=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$P/../../versions.lock"

CHECK=0
EXP=0
while [ $# -gt 0 ]; do
	case "$1" in
		--check) CHECK=1; shift ;;
		--experimental) EXP=1; shift ;;
		*) break ;;
	esac
done
[ $# -eq 1 ] || { echo "usage: $0 [--check] [--experimental] TARGET_DIR" >&2; exit 2; }
DEST=$1

if [ ! -e "$DEST/.git" ]; then
	git clone --branch "$MESA_BASE_TAG" "$MESA_UPSTREAM_REPO" "$DEST"
	git -C "$DEST" checkout -B garaho2k "$MESA_BASE_COMMIT"
fi

if [ "$CHECK" -eq 1 ]; then
	git -C "$DEST" apply --check "$P"/*.patch
	[ "$EXP" -eq 0 ] || echo "Note: --check validates core patches; use git am for sequential experimental patches."
else
	git -C "$DEST" -c user.name=garaho2k -c user.email=noreply@localhost am "$P"/*.patch
	if [ "$EXP" -eq 1 ]; then
		git -C "$DEST" -c user.name=garaho2k -c user.email=noreply@localhost am "$P"/experimental/*.patch
	fi
fi
