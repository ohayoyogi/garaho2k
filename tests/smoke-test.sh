#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Smoke test: start the browser on a local page inside a headless weston and
# drive it with --run-actions. Exit 77 (skipped) when weston is missing.
#
# With KB_SMOKE_DISPLAY=1 the test uses the Wayland display that is already
# in the environment (e.g. on a device) instead of starting weston.
set -eu
BROWSER=$1
PAGE=$2
HOMEDIR=$(mktemp -d)
RT=$HOMEDIR/run
mkdir -m 700 "$RT"
WPID=
trap '[ -n "$WPID" ] && kill $WPID 2>/dev/null; rm -rf "$HOMEDIR"' EXIT
if [ "${KB_SMOKE_DISPLAY:-0}" != 1 ]; then
  command -v weston >/dev/null 2>&1 || { echo "weston not found: skipped"; exit 77; }
  export XDG_RUNTIME_DIR=$RT
  weston --backend=headless --socket=kb-test --width=240 --height=320 --idle-time=0 >"$RT/weston.log" 2>&1 &
  WPID=$!
  for _ in $(seq 50); do [ -S "$RT/kb-test" ] && break; sleep 0.2; done
  export WAYLAND_DISPLAY=kb-test GDK_BACKEND=wayland
fi
# A fresh profile, so bookmarks/state of the user do not matter.
export HOME=$HOMEDIR XDG_CONFIG_HOME=$HOMEDIR/config XDG_DATA_HOME=$HOMEDIR/data \
       XDG_CACHE_HOME=$HOMEDIR/cache XDG_STATE_HOME=$HOMEDIR/state GTK_A11Y=none

OUT=$("$BROWSER" --new-instance --action-delay=1500 --print-focus \
  --run-actions=down,down,down,down,up,right,left "file://$PAGE" 2>"$RT/browser.log" || true)
echo "$OUT"
# Expected focus after each action, in order.
# Right from "three" has no neighbour on its line, so it goes to the nearest
# item on the right ("two", up-right); Left then follows the line back.
EXPECT="l1 l2 l3 t1 l3 l2 l1"
GOT=$(echo "$OUT" | sed -n 's/^focus: //p' | tr '\n' ' ' | sed 's/ $//')
if [ "$GOT" != "$EXPECT" ]; then
  echo "expected: $EXPECT"
  echo "got:      $GOT"
  cat "$RT/browser.log"
  exit 1
fi
echo "smoke test passed"
