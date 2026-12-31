#!/bin/sh
# SPDX-License-Identifier: MIT
# Prepare ui/ruffle-player from upstream Ruffle at RUFFLE_BASE_COMMIT + patches/ruffle/*.patch.
# Usage: prepare.sh [--from LOCAL_RUFFLE_GIT] [TARGET_DIR]
set -eu
P=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
G2K=$(CDPATH= cd -- "$P/../.." && pwd)
. "$G2K/versions.lock"

FROM_REPO=""
if [ "${1:-}" = "--from" ]; then
	FROM_REPO=$2
	shift 2
fi
DEST=${1:-$G2K/ui/ruffle-player}

if [ ! -e "$DEST/.git" ]; then
	if [ -n "$FROM_REPO" ]; then
		git clone "$FROM_REPO" "$DEST"
	else
		git init "$DEST"
		git -C "$DEST" remote add origin "$RUFFLE_UPSTREAM_REPO"
		git -C "$DEST" fetch --depth 1 origin "$RUFFLE_BASE_COMMIT"
	fi
fi

if git -C "$DEST" cat-file -e "${RUFFLE_BASE_COMMIT}^{commit}" 2>/dev/null; then
	BASE="$RUFFLE_BASE_COMMIT"
else
	# Support squashed Import root commit from ruffle-kyf31 clones
	BASE=$(git -C "$DEST" log --all --grep="at $RUFFLE_BASE_COMMIT" --format=%H -n 1)
	[ -n "$BASE" ] || { echo "Cannot find Ruffle base $RUFFLE_BASE_COMMIT in $DEST" >&2; exit 1; }
fi

git -C "$DEST" am --abort 2>/dev/null || true
git -C "$DEST" checkout -f -B garaho2k "$BASE"
git -C "$DEST" clean -fd
git -C "$DEST" -c user.name=garaho2k -c user.email=noreply@localhost am "$P"/*.patch
echo "Prepared $DEST (tree $(git -C "$DEST" rev-parse 'HEAD^{tree}'))"
