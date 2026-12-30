#!/bin/sh
# SPDX-License-Identifier: MIT
# Clone (if missing) libcamera v0.8.0 into TARGET and apply Garaho2k patches.
# Usage: apply.sh [--check] TARGET_DIR
set -eu
P=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$P/../../versions.lock"

CHECK=0
if [ "${1:-}" = "--check" ]; then
	CHECK=1
	shift
fi
[ $# -eq 1 ] || { echo "usage: $0 [--check] TARGET_DIR" >&2; exit 2; }
DEST=$1

if [ ! -e "$DEST/.git" ]; then
	git clone --branch "$LIBCAMERA_BASE_TAG" "$LIBCAMERA_UPSTREAM_REPO" "$DEST"
	git -C "$DEST" checkout -B garaho2k "$LIBCAMERA_BASE_COMMIT"
fi

if [ "$CHECK" -eq 1 ]; then
	git -C "$DEST" apply --check "$P"/*.patch
else
	git -C "$DEST" -c user.name=garaho2k -c user.email=noreply@localhost am "$P"/*.patch
fi
