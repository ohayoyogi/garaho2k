#!/bin/bash
# SPDX-License-Identifier: MIT
# Create the build environment the chroot wrappers expect, under G2K_WORKSPACE (default:
# the directory above garaho2k). Each part is skipped when it already exists.
#   mm-build/chroot     Debian 12 amd64 cross-build chroot (debootstrap; armhf multiarch;
#                       packages from tools/build-env/packages-bookworm.txt)
#   mm-build/work/rust  rustup + Rust $RUST_VERSION with the armv7 target
#   tools/jdk8          Temurin JDK 8 (micromidp)
# The trixie armhf rootfs (rootfs-trixie-armhf) is made by `make rootfs` and
# tools/scripts/unpack-rootfs.sh, not here.
# Needs on the host: sudo, debootstrap, curl, and qemu-user binfmt for armhf.
#   Usage: mk-build-env.sh [chroot|rust|jdk8]...   (default: all three)
set -eu
G2K=$(cd "$(dirname "$0")/../.." && pwd)
K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
. "$G2K/versions.lock"
parts=${*:-chroot rust jdk8}

mk_chroot() {
	C=$K/mm-build/chroot
	if [ -x "$C/usr/bin/arm-linux-gnueabihf-gcc" ]; then echo "chroot: $C exists"; return; fi
	command -v debootstrap >/dev/null || { echo "install debootstrap on the host first" >&2; exit 1; }
	mkdir -p "$K/mm-build"
	sudo mkdir -p "$C"
	sudo debootstrap --include=ca-certificates "$BUILD_CHROOT_SUITE" "$C" "$BUILD_CHROOT_MIRROR"
	pk=$(tr '\n' ' ' < "$G2K/tools/build-env/packages-bookworm.txt")
	sudo unshare -m --propagation private bash -c '
		set -eu; C=$1; PK=$2
		mount --make-rprivate /
		for d in proc sys dev dev/pts; do mount --bind "/$d" "$C/$d"; done
		cp /etc/resolv.conf "$C/etc/resolv.conf"
		chroot "$C" env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin DEBIAN_FRONTEND=noninteractive sh -eu -c "
			dpkg --add-architecture armhf
			apt-get update
			apt-get install -y --no-install-recommends $PK
			apt-get clean"
	' _ "$C" "$pk"
	# mm_chroot.sh runs builds as uid 1000 with HOME=/tmp
	sudo chmod 1777 "$C/tmp"
	echo "chroot: $C ready"
}

mk_rust() {
	R=$K/mm-build/work/rust
	if [ -x "$R/cargo/bin/cargo" ]; then echo "rust: $R exists"; return; fi
	mkdir -p "$R"
	curl -fL --retry 3 -o "$R/rustup-init" "$RUSTUP_INIT_URL"
	chmod 755 "$R/rustup-init"
	"$G2K/tools/scripts/mm_chroot.sh" "RUSTUP_HOME=$R/rustup CARGO_HOME=$R/cargo $R/rustup-init -y \
		--no-modify-path --profile minimal --default-toolchain $RUST_VERSION \
		--target armv7-unknown-linux-gnueabihf"
	rm -f "$R/rustup-init"
	echo "rust: $RUST_VERSION in $R"
}

mk_jdk8() {
	J=$K/tools/jdk8
	if [ -x "$J/bin/javac" ]; then echo "jdk8: $J exists"; return; fi
	mkdir -p "$K/tools"
	t=$(mktemp -d)
	curl -fL --retry 3 -o "$t/jdk.tar.gz" "$JDK8_URL"
	echo "$JDK8_SHA256  $t/jdk.tar.gz" | sha256sum -c -
	mkdir -p "$J"
	tar -C "$J" --strip-components=1 -xzf "$t/jdk.tar.gz"
	rm -rf "$t"
	echo "jdk8: $J"
}

for p in $parts; do
	case $p in
		chroot) mk_chroot ;;
		rust) mk_rust ;;
		jdk8) mk_jdk8 ;;
		*) echo "unknown part $p" >&2; exit 2 ;;
	esac
done
