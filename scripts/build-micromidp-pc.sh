#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the phone's Java runtime (micromidp, as scripts/build-micromidp.sh builds it) for the
# emulator on a PC: its 32-bit x86 variant, since the VM is a 32-bit program. Runs in the
# Ubuntu tree of scripts/build-emulator-deb.sh.
#   build-micromidp-pc.sh SOURCE JDK8 PREFIX OUT WORKDIR
# SOURCE is the pinned micromidp with micro-smaf-synth, OUT the directory to make, PREFIX its
# place when installed. The 32-bit libraries are put into OUT/lib32, with their loader, so
# that the PC needs no packages of another architecture.
set -eu
src=$1; jdk8=$2; prefix=$3; out=$4; work=$5
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$src"
export RUNNER_ARCH=i386 LINUX_BUILD_ROOT="$work/linux" USE_KDDIP=true JDK8="$jdk8"
scripts/build-phoneme-linux.sh
export PKG_CONFIG_LIBDIR=/usr/lib/i386-linux-gnu/pkgconfig:/usr/share/pkgconfig
make -C targets/linuxdev RUNNER_ARCH=i386 LINUX_BUILD_ROOT="$work/linux" \
	LINUXDEV_BUILD_ROOT="$work/linuxdev" WAYLAND=1 VKVM_SYNTH=mss \
	LDFLAGS="-Wl,--disable-new-dtags,-rpath,$prefix/lib32,--dynamic-linker,$prefix/lib32/ld-linux.so.2" \
	runtime
mkdir -p "$out"
cp -a "$work/linuxdev/i386/runtime/." "$out/"
# As on the phone: Japanese glyphs, and the launcher that the shell and the manager use.
install -m 644 /usr/share/unifont/unifont_jp.hex "$out/lib/unifont.hex"
install -m 755 "$here/ui/shell/data/micromidp/micromidp-launch" "$out/micromidp-launch"
strip "$out/micromidp-linuxdev"
mv "$out/micromidp-linuxdev" "$out/micromidp-linuxdev.i386"
install -m 755 "$here/emulator/java/micromidp-linuxdev" "$out/micromidp-linuxdev"
cat "$here/emulator/java/pc.keymap" >> "$out/keymaps/kyf31.keymap"
mkdir "$out/lib32"
for lib in ld-linux.so.2 libc.so.6 libm.so.6 libwayland-client.so.0 libffi.so.8; do
	cp -L "/usr/lib/i386-linux-gnu/$lib" "$out/lib32/"
done
# Nothing else may be needed
objdump -p "$out/micromidp-linuxdev.i386" "$out"/lib32/* | sed -n 's/^ *NEEDED *//p' | sort -u |
	while read -r lib; do
		[ -e "$out/lib32/$lib" ] || { echo "not in lib32: $lib" >&2; exit 1; }
	done
mkdir "$out/licenses"
cp legal/* "$out/licenses/"
for f in LICENSE THIRD_PARTY_NOTICES.md; do
	cp "third_party/micro-smaf-synth/$f" "$out/licenses/micro-smaf-synth-$f"
done
for p in libc6:i386 libwayland-client0:i386 libffi8:i386 unifont; do
	cp "/usr/share/doc/${p%:*}/copyright" "$out/licenses/${p%:*}-copyright"
done
