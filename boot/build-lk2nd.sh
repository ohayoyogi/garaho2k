#!/bin/bash
# SPDX-License-Identifier: MIT
# Fetch the pinned lk2nd (versions.lock), build it in the Debian build chroot and sign it
# with AVB1 (tools/scripts/avb1_sign.py; the AOSP test key that lk2nd ships in
# lk2nd/certs, which is what the phones' stock aboot accepts).
#   build-lk2nd.sh [kyf31|kyf39]       (default kyf31)
# Output: boot/out/lk2nd-DEV/lk2nd-DEV-signed.img, for writing to the boot partition with
# KEDL once (docs/development/build-and-deploy.md).
# The same settings as the build on the KYF31: 5 s escape window, charger-only starts
# power off again (PON policy 1).
set -eu
M=$(cd "$(dirname "$0")" && pwd)
G2K=$(cd "$M/.." && pwd)
DEV=${1:-kyf31}
S=$M/src/lk2nd-$DEV
O=$M/out/lk2nd-$DEV
"$G2K/scripts/fetch-pinned.sh" "lk2nd-$DEV" "$S"
mkdir -p "$O"
# QCDT input-list changes are not tracked by upstream make dependencies.
rm -f "$O/build-lk2nd-msm8909/qcdt.img"
"$G2K/tools/scripts/mm_chroot.sh" "cd '$S' && make -j$(nproc) TOOLCHAIN_PREFIX=arm-none-eabi- \
	BOOTLOADER_OUT='$O' LK2ND_BOOT_ESCAPE_MS=5000 LK2ND_KYF31_PON_POLICY=${LK2ND_KYF31_PON_POLICY:-1} \
	LK2ND_FORCE_FASTBOOT=${LK2ND_FORCE_FASTBOOT:-0} lk2nd-msm8909" > "$O/build.log" 2>&1 ||
	{ tail -20 "$O/build.log" >&2; exit 1; }
cp "$O/build-lk2nd-msm8909/lk2nd.img" "$O/lk2nd-$DEV.img"
python3 "$G2K/tools/scripts/avb1_sign.py" "$O/lk2nd-$DEV.img" /boot \
	"$S/lk2nd/certs/verity.pk8" "$S/lk2nd/certs/verity.x509.pem" "$O/lk2nd-$DEV-signed.img"
[ ! -f "$S/tools/kyf31/verify-signature.py" ] || python3 "$S/tools/kyf31/verify-signature.py" "$O/lk2nd-$DEV-signed.img"
sha256sum "$O/lk2nd-$DEV-signed.img"
