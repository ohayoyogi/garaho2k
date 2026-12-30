#!/bin/bash
# SPDX-License-Identifier: MIT
# Install apps.tar.gz (make-apps-tar.sh) into the phone's UI rootfs /data/local/trixie over
# WiFi ssh. Each replaced file is kept once as FILE.prev (the first install's original is
# never overwritten). Files are renamed into place, so a running shell keeps its old binary
# until the UI restarts. Also sets shell.ini: side key -> camera, micromidp end-key dialog.
# Rollback: for each path in FILES, mv FILE.prev FILE (or rm FILE if there is no .prev).
set -euo pipefail
O=$(cd "$(dirname "$0")" && pwd)
K=$(cd "$O/../../../.." && pwd)
SSH="ssh -o BatchMode=yes -o UserKnownHostsFile=$K/boot/standalone/out/known_hosts -i $HOME/.ssh/id_ed25519 root@${PHONE_WIFI_ADDR:-$(cat "$K/boot/standalone/out/phone-addr")}"
T=/initrd/data/local/trixie
stage=/initrd/data/local/kyf31/deploy/apps
sum=$(cat "$O/apps.sha256")
$SSH "rm -rf $stage && mkdir -p $stage && cat > $stage/apps.tar.gz" < "$O/apps.tar.gz"
$SSH "set -e
cd $stage
echo '$sum  apps.tar.gz' | sha256sum -c
mkdir x && tar xzf apps.tar.gz -C x && cd x && sha256sum -c --quiet SHA256SUMS
while read -r f; do
	d=$T/\$f
	mkdir -p \"\${d%/*}\"
	[ -e \"\$d\" ] && [ ! -e \"\$d.prev\" ] && cp -a \"\$d\" \"\$d.prev\"
	cp \"\$f\" \"\$d.new\" && chmod --reference=\"\$f\" \"\$d.new\" && mv \"\$d.new\" \"\$d\"
	echo \"installed \$f\"
done < FILES
ini=$T/etc/bananui/shell.ini
[ -e \$ini.prev ] || cp -a \$ini \$ini.prev
sed -i 's/^side=none\$/side=launch:kyf31-camera.desktop/' \$ini
grep -q '^micromidp-dialog=' \$ini || sed -i '/^\\[power\\]/a micromidp-dialog=true' \$ini
cat \$ini
cd / && rm -rf $stage
sync"
