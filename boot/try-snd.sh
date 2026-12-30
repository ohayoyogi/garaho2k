#!/bin/bash
# SPDX-License-Identifier: MIT
# Bisect the KYF31 sound nodes: boot the mainline image with only the listed nodes enabled
# and report whether Linux comes up (USB network) or resets back to lk2nd.
#   try-snd.sh [lpass] [codec] [analog] [sound]
set -u
M=$(cd "$(dirname "$0")" && pwd)
FULL=$M/out/kyf31-snd-full.dtb
D=$M/build/arch/arm/boot/dts/qcom/qcom-msm8909-kyocera-kyf31.dtb
declare -A P=(
	[lpass]=/soc@0/audio-controller@7708000
	[codec]=/soc@0/audio-codec@771c000
	[analog]=/soc@0/spmi@200f000/pmic@1/audio-codec@f000
	[sound]=/soc@0/sound@7702000
)
cp $FULL $D
for k in "${!P[@]}"; do
	st=disabled
	for want in "$@"; do [ "$want" = "$k" ] && st=okay; done
	fdtput -t s $D ${P[$k]} status $st
done
$M/../tools/scripts/mm_chroot.sh "KYF31_EXTRA=\"${KYF31_EXTRA:-}\" $M/mk-boot.sh" >/dev/null 2>&1
cp $FULL $D

# A Linux from the previous try may still be running: send it back to lk2nd first.
if ping -c1 -W1 172.16.42.1 >/dev/null 2>&1; then
	$M/../tools/scripts/kyf31_mlsh.py -t 5 'sync; (sleep 1; reboot -f) &' >/dev/null 2>&1
	sleep 3
fi
for i in $(seq 1 30); do timeout 3 fastboot devices | grep -q fastboot && break; sleep 2; done
if ! timeout 20 fastboot boot $M/out/boot-mainline.img >/dev/null 2>&1; then
	echo "[$*] fastboot boot failed"; exit 3
fi
for i in $(seq 1 30); do
	sleep 2
	if ping -c1 -W1 172.16.42.1 >/dev/null 2>&1; then echo "[$*] UP"; exit 0; fi
	if timeout 3 fastboot devices 2>/dev/null | grep -q fastboot; then echo "[$*] RESET to lk2nd"; exit 1; fi
done
echo "[$*] neither up nor back in lk2nd"
exit 2
