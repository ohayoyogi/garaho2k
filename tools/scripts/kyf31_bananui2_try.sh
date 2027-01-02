#!/bin/bash
# SPDX-License-Identifier: MIT
# Deploy the prepared bundle into userdata and run it for this RAM-boot session.
# Run only when device testing is allowed. Never called by the offline task.
set -euo pipefail
K=$(cd "$(dirname "$0")/../.." && pwd)
M=$K/tools/scripts/kyf31_mlsh.py
B=$K/boot/standalone/out/bananui2/device.tar.gz
[ -f "$B" ]
python3 "$M" --push "$B" /data/local/bananui2.tar.gz
python3 "$M" 'set -eu
# Stop UI supervisors before replacing their child compositor.
for proc in /proc/[0-9]*; do
  if tr "\000" "\n" < "$proc/cmdline" 2>/dev/null | grep -Fxq -e /bin/kyf31-ui -e /data/local/kyf31/bananui2/kyf31-ui; then
    kill "${proc##*/}" 2>/dev/null || true
  fi
done
chroot /data/local/trixie /usr/bin/pkill -x labwc || true
sleep 2
mkdir -p /data/local/kyf31/bananui2
tar xzf /data/local/bananui2.tar.gz -C /data/local/kyf31/bananui2
if [ ! -f /data/local/kyf31/bananui2/bananui-shell.previous ]; then
  cp /data/local/trixie/usr/local/libexec/bananui-shell /data/local/kyf31/bananui2/bananui-shell.previous
fi
cp /data/local/kyf31/bananui2/bananui-shell /data/local/trixie/usr/local/libexec/bananui-shell.new
chmod 755 /data/local/trixie/usr/local/libexec/bananui-shell.new
mv /data/local/trixie/usr/local/libexec/bananui-shell.new /data/local/trixie/usr/local/libexec/bananui-shell
(trap "" HUP; exec sh /data/local/kyf31/bananui2/kyf31-ui) </dev/null >/data/local/kyf31/bananui2/start.log 2>&1 &'
printf '%s\n' 'Started test UI. Wait for home, test power key and physical lid, then run kyf31_bshot.py.'
