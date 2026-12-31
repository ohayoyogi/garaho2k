#!/bin/bash
# SPDX-License-Identifier: MIT
# Usage: install-cache.sh PAYLOAD.tar.gz | status | rollback
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
remote() { python3 "$here/../../../tools/scripts/kyf31_mlsh.py" "$@"; }
# Concurrent uploads must not truncate a script or payload already in use.
stage=/data/local/kyf31/deploy/run-$$-$RANDOM-$RANDOM
case ${1:-} in
	status|rollback) action=$1 ;;
	'') echo "expected payload, status or rollback" >&2; exit 2 ;;
	*) sum=$(sha256sum < "$1"); action="update payload.tar.gz ${sum%% *}" ;;
esac
remote "mkdir -p /data/local/kyf31/deploy && mkdir $stage"
if [[ $action == update* ]]; then
	ssh -o BatchMode=yes -o UserKnownHostsFile="$here/known_hosts" -i "$HOME/.ssh/id_ed25519" \
		"root@${PHONE_WIFI_ADDR:-$(cat "$here/phone-addr")}" "cat > /initrd$stage/payload.tar.gz" < "$1"
fi
remote --push "$here/cache-update.sh" "$stage/cache-update.sh"
hash=$(sha256sum < "$here/cache-update.sh")
remote -t 180 "cd $stage && echo '${hash%% *}  cache-update.sh' | sha256sum -c && sh cache-update.sh $action
rc=\$?
cd / && rm -rf $stage
exit \$rc"
