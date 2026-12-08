#!/bin/bash
# Install an extlinux payload tarball as /cache/extlinux on the running phone, keeping the
# current one as /cache/extlinux.prev. Needs USB telnet (172.16.42.1) and WiFi ssh.
# Usage: install-cache.sh PAYLOAD.tar.gz
# Rollback on the phone: swap /cache/extlinux and /cache/extlinux.prev the same way.
set -euo pipefail
P=$1
K=$(cd "$(dirname "$0")/../../.." && pwd)
M="python3 $K/tools/scripts/kyf31_mlsh.py"
SSH="ssh -o BatchMode=yes -o UserKnownHostsFile=$K/mainline/standalone/out/known_hosts -i $HOME/.ssh/id_ed25519 root@${PHONE_WIFI_ADDR:-$(cat "$K/mainline/standalone/out/phone-addr")}"
stage=/data/local/kyf31/deploy
sum=$(sha256sum "$P" | cut -d' ' -f1)
$M "mkdir -p $stage"
$SSH "cat > /initrd$stage/payload.tar.gz" < "$P"
$M -t 120 "set -e
cd $stage
echo '$sum  payload.tar.gz' | sha256sum -c
dev=
for d in /sys/class/block/*; do grep -q '^PARTNAME=cache\$' \$d/uevent && dev=/dev/\${d##*/}; done
[ -n \"\$dev\" ]
if grep -q \"^\$dev \" /proc/mounts; then echo 'cache already mounted; abort'; exit 1; fi
mkdir -p /run/kc && mount -t ext4 \$dev /run/kc
ok=1
rm -rf /run/kc/extlinux.new && mkdir /run/kc/extlinux.new
tar xzf payload.tar.gz -C /run/kc/extlinux.new && (cd /run/kc/extlinux.new && sha256sum -c SHA256SUMS) || ok=0
if [ \$ok = 1 ]; then
 rm -rf /run/kc/extlinux.prev
 mv /run/kc/extlinux /run/kc/extlinux.prev
 mv /run/kc/extlinux.new/extlinux /run/kc/extlinux
fi
rm -rf /run/kc/extlinux.new
sync; umount /run/kc; sync
grep -q \"^\$dev \" /proc/mounts && echo STILL-MOUNTED || echo unmounted
[ \$ok = 1 ] && echo INSTALLED || echo FAILED"
