#!/bin/sh
# Build everything the KYF31 runs from this repository and versions.lock, in order, into a
# workspace (G2K_WORKSPACE, default: the directory above garaho2k), then compare the result
# with the phone's manifest. Each step logs to out/logs/NN-step.log; a step that fails stops
# the run. Run again with FROM=step to continue from a step, or ONLY="step ..." to run some.
#   build-all.sh            steps: env rootfs ui wroomd flashlite mesa micromidp libcamera
#                                  kernel install initramfs payload lk2nd compare
# Takes hours under qemu (rootfs with feedbackd, labwc and ModemManager, the UI, wroomd and
# Mesa build natively).
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$G2K"
L=$G2K/out/logs
mkdir -p "$L"
STEPS="env rootfs ui wroomd flashlite mesa micromidp libcamera kernel install initramfs payload lk2nd compare"
run() {
	case $1 in
		env) tools/scripts/mk-build-env.sh ;;
		rootfs) make rootfs BUILD_TREE=1 && tools/scripts/unpack-rootfs.sh ;;
		ui) make ui ;;
		wroomd) make wroomd ;;
		flashlite) make flashlite ;;
		mesa) make mesa ;;
		micromidp) make micromidp ;;
		libcamera) make libcamera ;;
		install) scripts/install-rootfs.sh ;;
		kernel) make kernel ;;
		initramfs) make rootfs-init initramfs ;;
		payload) make cache-payload ;;
		lk2nd) make lk2nd ;;
		compare) scripts/compare-deployed.sh ;;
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
