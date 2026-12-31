#!/bin/sh
# SPDX-License-Identifier: MIT
# Build everything the phone runs from this repository and versions.lock, in order, into a
# workspace (G2K_WORKSPACE, default: the directory above garaho2k), then compare the result
# with the phone's manifest. Each step logs to out/logs/NN-step.log; a step that fails stops
# the run. Run again with FROM=step to continue from a step, or ONLY="step ..." to run some.
# DEVICE=kyf39 builds for the KYF39 (default kyf31): its config package, kernel, /cache
# payload and lk2nd. The rootfs tree is the workspace's only one: use one device per workspace.
#   build-all.sh            steps: env rootfs ui wroomd flashlite micromidp libcamera
#                                  kernel install pack initramfs payload lk2nd compare
# Takes hours under qemu (rootfs with feedbackd, labwc and ModemManager, the UI and wroomd
# build natively).
# GPU=1 adds the step mesa (after flashlite, one to two hours), for trying the Adreno 304 with
# FLASHLITE_GPU=1. The screen and Flash are drawn by the CPU and do not need it.
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$G2K"
L=$G2K/out/logs
mkdir -p "$L"
DEVICE=${DEVICE:-kyf31}
case $DEVICE in
	kyf31) export KBUILD="${KBUILD:-$G2K/boot/build}" ;;
	kyf39) export KBUILD="${KBUILD:-$G2K/boot/build-kyf39}" ;;
	*) echo "unknown device $DEVICE" >&2; exit 2 ;;
esac
export DEVICE
mesa=
[ "${GPU:-0}" != 1 ] || mesa=mesa
STEPS="env rootfs ui wroomd flashlite $mesa micromidp libcamera kernel install pack initramfs payload lk2nd compare"
for s in ${FROM:-} ${ONLY:-}; do
	case " $STEPS " in
		*" $s "*) ;;
		*) echo "no step $s$([ "$s" != mesa ] || echo ' without GPU=1') (steps: $STEPS)" >&2; exit 2 ;;
	esac
done
run() {
	case $1 in
		env) tools/scripts/mk-build-env.sh ;;
		rootfs) make rootfs BUILD_TREE=1 && tools/scripts/unpack-rootfs.sh ;;
		ui) make ui && system/subdisplay/build.sh ;;
		wroomd) make wroomd ;;
		flashlite) make flashlite ;;
		mesa) make mesa ;;
		micromidp) make micromidp ;;
		libcamera) make libcamera ;;
		install) scripts/install-rootfs.sh ;;
		pack) tools/scripts/pack-rootfs.sh ;;
		kernel) make kernel ;;
		initramfs) make rootfs-init initramfs ;;
		payload) make cache-payload && make boot-image ;;
		lk2nd) make lk2nd ;;
		# The manifest was taken from a KYF31.
		compare) if [ $DEVICE = kyf31 ]; then scripts/compare-deployed.sh; else echo "no manifest for $DEVICE"; fi ;;
	esac
}
n=0 started=${FROM:+0}
for s in $STEPS; do
	n=$((n + 1))
	[ "${started:-1}" = 1 ] || { [ "$s" = "$FROM" ] && started=1 || continue; }
	[ -z "${ONLY:-}" ] || case " $ONLY " in *" $s "*) ;; *) continue ;; esac
	log=$L/$(printf %02d $n)-$s.log
	echo "=== $s ($(date '+%F %T')) -> $log"
	if ! run "$s" > "$log" 2>&1; then
		echo "FAILED: $s (see $log)"; tail -20 "$log"; exit 1
	fi
	s_last=$s
done
[ "${s_last:-}" != compare ] || tail -1 "$log"
