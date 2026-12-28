#!/bin/sh
# Fetch the pinned micromidp and micro-smaf-synth (versions.lock), build the Linux phoneME
# stack with the KDDI profile and the Wayland frontend with the FM synth (VKVM_SYNTH=mss) in
# the Debian build chroot, and install the runtime as /opt/micromidp in the trixie rootfs,
# where ui/shell's micromidp-launch looks for it. planetjump.jar, the sample MIDlet that
# micromidp.desktop starts, goes with it.
#   build-micromidp.sh [--no-install]     source: work/micromidp, build: work/micromidp/build-kyf31
# Needs JDK 8 at $G2K_WORKSPACE/tools/jdk8 (tools/scripts/mk-build-env.sh jdk8).
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
. "$G2K/versions.lock"
S=$G2K/work/micromidp
"$G2K/scripts/fetch-pinned.sh" micromidp "$S"
MSS_REV=$MICRO_SMAF_SYNTH_COMMIT MSS_REPO=$MICRO_SMAF_SYNTH_REPO "$S/scripts/fetch-micro-smaf-synth.sh"
B=$S/build-kyf31
"$G2K/tools/scripts/mm_chroot.sh" "set -e; cd '$S'
export RUNNER_ARCH=armhf LINUX_BUILD_ROOT='$B/linux' USE_KDDIP=true JDK8='$K/tools/jdk8'
scripts/build-phoneme-linux.sh
# exported, not a make argument: make 4.3 does not pass command-line variables to \$(shell)
export PKG_CONFIG_LIBDIR=/usr/lib/arm-linux-gnueabihf/pkgconfig:/usr/share/pkgconfig
make -C targets/linuxdev RUNNER_ARCH=armhf LINUX_BUILD_ROOT='$B/linux' LINUXDEV_BUILD_ROOT='$B/linuxdev' \
	WAYLAND=1 VKVM_SYNTH=mss runtime
# micromidp does not ship a Japanese font; without lib/unifont.hex only Latin text is drawn.
# unifont_jp.hex has the Japanese glyph shapes, unifont.hex the Chinese ones.
install -m 644 /usr/share/unifont/unifont_jp.hex '$B/linuxdev/armhf/runtime/lib/unifont.hex'
scripts/build-content.sh"
ls -l "$S/out/planetjump.jar"
RT=$B/linuxdev/armhf/runtime
ls -l "$RT/micromidp-linuxdev"
[ "${1:-}" != --no-install ] || exit 0
R=$K/rootfs-trixie-armhf
sudo rm -rf "$R/opt/micromidp.new"
sudo mkdir -p "$R/opt"
sudo cp -a "$RT" "$R/opt/micromidp.new"
sudo install -m 755 "$G2K/ui/shell/data/micromidp/micromidp-launch" "$R/opt/micromidp.new/micromidp-launch"
sudo install -m 644 "$S/out/planetjump.jar" "$R/opt/micromidp.new/planetjump.jar"
sudo chown -R 0:0 "$R/opt/micromidp.new"
sudo rm -rf "$R/opt/micromidp"
sudo mv "$R/opt/micromidp.new" "$R/opt/micromidp"
echo "installed $R/opt/micromidp"
