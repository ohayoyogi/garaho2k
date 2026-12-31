#!/bin/sh
# SPDX-License-Identifier: MIT
# Clone (if missing) Mesa at MESA_BASE_COMMIT and apply the garaho2k A304 patch series.
# Usage: apply.sh [--check] TARGET_DIR
#   --check  apply the series to MESA_BASE_COMMIT in a temporary worktree of TARGET_DIR and
#            remove it again (the patches depend on each other, so `git apply --check` of
#            them all against the base does not work).
set -eu
P=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$P/../../versions.lock"

CHECK=0
while [ $# -gt 0 ]; do
	case "$1" in
		--check) CHECK=1; shift ;;
		--experimental) echo "apply.sh: --experimental is gone; all patches are applied" >&2; shift ;;
		*) break ;;
	esac
done
[ $# -eq 1 ] || { echo "usage: $0 [--check] TARGET_DIR" >&2; exit 2; }
DEST=$1
AM="-c user.name=garaho2k -c user.email=noreply@localhost am --quiet"

if [ ! -e "$DEST/.git" ]; then
	git clone --depth 1 --branch "$MESA_BASE_TAG" "$MESA_UPSTREAM_REPO" "$DEST"
	git -C "$DEST" checkout -B garaho2k "$MESA_BASE_COMMIT"
fi

if [ "$CHECK" -eq 1 ]; then
	tmp=$(mktemp -d)
	trap 'git -C "$DEST" worktree remove --force "$tmp/wt" >/dev/null 2>&1 || true; rm -rf "$tmp"' EXIT
	git -C "$DEST" worktree add --quiet --detach "$tmp/wt" "$MESA_BASE_COMMIT"
	git -C "$tmp/wt" $AM "$P"/0*.patch
	echo "apply.sh: all $(ls "$P"/0*.patch | wc -l) patches apply to $MESA_BASE_COMMIT"
else
	git -C "$DEST" $AM "$P"/0*.patch
fi
