#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the desktop emulator as one Debian package for Ubuntu 24.04 (amd64):
#   out/debs/garaho2k-emulator_VERSION_amd64.deb
# Install it with "sudo apt install ./FILE.deb" and start it with "bananui-emu".
#
# The package is built in a Ubuntu 24.04 tree next to the repository
# (rootfs-noble-amd64, about 1.1 GB), which is made on the first run. Needs sudo and
# mmdebstrap on the host.
#
# Everything lives in its own prefix, away from the host's programs. The shell lists every
# application in XDG_DATA_DIRS, so the launcher script shows it only that prefix.
# The phone's labwc and a few libraries are in there too: Ubuntu 24.04's labwc is too old, and
# these packages bring other programs along (docs/development/packaging.md).
#
# The package gets into out/debs only if scripts/check-deb-footprint.py finds that it leaves
# the rest of the PC alone.
#
# Usage: ./scripts/build-emulator-deb.sh
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

if [ "${1:-}" != --in-chroot ]; then
	missing=
	for c in git sudo curl python3 mmdebstrap; do
		command -v $c >/dev/null || missing="$missing $c"
	done
	[ -z "$missing" ] || { echo "install on the host first:$missing" >&2; exit 1; }
	K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
	tree=$K/rootfs-noble-amd64
	packages="meson ninja-build gcc dpkg-dev pkgconf gettext python3
		libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev
		librsvg2-dev libpango1.0-dev libgdk-pixbuf-2.0-dev libgtk-4-dev
		libgnome-desktop-3-dev libfeedback-dev libanthy-dev libgsound-dev
		libglib2.0-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev
		libswresample-dev libasound2-dev
		patch libexpat1-dev libffi-dev libdrm-dev libpixman-1-dev libinput-dev libudev-dev
		libseat-dev libdisplay-info-dev hwdata libxml2-dev libpng-dev libxcb1-dev
		libxcb-dri3-dev libxcb-present-dev libxcb-render0-dev libxcb-render-util0-dev
		libxcb-shm0-dev libxcb-xfixes0-dev libxcb-xinput-dev
		gcc-multilib g++-multilib libwayland-dev:i386 libwayland-client0:i386 libffi8:i386
		unifont make zip unzip file"
	packages=$(echo $packages)
	if [ ! -e "$tree" ]; then
		m=${UBUNTU_MIRROR:-http://archive.ubuntu.com/ubuntu}
		sudo mmdebstrap --mode=root --variant=minbase --architectures=amd64,i386 \
			--include="$packages" \
			noble "$tree" "deb $m noble main universe" "deb $m noble-updates main universe"
		echo "$packages" | sudo tee "$tree/.garaho2k-packages" >/dev/null
	elif [ "$(cat "$tree/.garaho2k-packages" 2>/dev/null)" != "$packages" ]; then
		echo "$tree is incomplete or older than this script: remove it and run this again" >&2
		exit 1
	fi
	mkdir -p "$G2K/out/debs"
	# The release's own version for the commit that carries its tag. Before that, versions
	# that follow the commit, a later one being newer, and all older than the release.
	version=$(cat "$G2K/VERSION")
	if [ "$(git -C "$G2K" tag --points-at HEAD "v$version")" != "v$version" ] ||
	   [ -n "$(git -C "$G2K" status --porcelain)" ]; then
		version=$version~git$(git -C "$G2K" log -1 --format=%cd.%h --date=format:%Y%m%d%H%M%S)
		[ -z "$(git -C "$G2K" status --porcelain)" ] || version=$version+local
	fi
	. "$G2K/versions.lock"
	sources=$G2K/out/sources
	unchecked=$G2K/out/emulator-deb
	mkdir -p "$sources" "$unchecked"
	for v in LABWC_ORIG WLROOTS_ORIG WLROOTS_DEBIAN WAYLAND_ORIG; do
		eval "url=\$$v sha=\$${v}_SHA256"
		f=$sources/${url##*/}
		[ -f "$f" ] || { curl -fsSL --retry 3 -o "$f.part" "$url" && mv "$f.part" "$f"; }
		echo "$sha  $f" | sha256sum -c --quiet
	done
	# The Java runtime takes some minutes to build and is kept for its version.
	java=$sources/micromidp-pc-$(cat "$G2K/versions.lock" "$G2K/scripts/build-micromidp-pc.sh" \
		"$G2K"/emulator/java/* "$G2K/ui/shell/data/micromidp/micromidp-launch" |
		sha256sum | cut -c1-16).tar
	if [ ! -f "$java" ]; then
		"$G2K/scripts/fetch-pinned.sh" micromidp "$G2K/work/micromidp"
		MSS_REV=$MICRO_SMAF_SYNTH_COMMIT MSS_REPO=$MICRO_SMAF_SYNTH_REPO \
			"$G2K/work/micromidp/scripts/fetch-micro-smaf-synth.sh"
		[ -x "$K/tools/jdk8/bin/javac" ] || "$G2K/tools/scripts/mk-build-env.sh" jdk8
	fi
	deb=garaho2k-emulator_$version~ubuntu24.04_amd64.deb
	# So is the Flash player, which takes longer.
	flash=$sources/flashlite-pc-$({ grep -E "^(RUFFLE|RUST)" "$G2K/versions.lock"; cat "$G2K"/scripts/build-flashlite-pc.sh \
		"$G2K/scripts/rust-licenses.py" "$G2K"/patches/ruffle/*.patch "$G2K"/patches/alsa/*.patch \
		"$G2K/ui/flashlite/Makefile" "$G2K"/ui/flashlite/Cargo.* "$G2K/ui/flashlite/build.rs" \
		"$G2K"/ui/flashlite/src/*; } | sha256sum | cut -c1-16).tar
	if [ ! -f "$flash" ]; then
		"$G2K/patches/ruffle/prepare.sh"
		"$G2K/patches/alsa/fetch.sh"
		[ -x "$K/tools/jdk8/bin/javac" ] || "$G2K/tools/scripts/mk-build-env.sh" jdk8
		mkdir -p "$K/tools/rust-pc"
		# Cargo fetches from git repositories too, and the build tree knows no certificates.
		cp /etc/ssl/certs/ca-certificates.crt "$K/tools/rust-pc/"
		if [ ! -x "$K/tools/rust-pc/cargo/bin/cargo" ]; then
			curl -fsSL --retry 3 -o "$K/tools/rust-pc/rustup-init" "$RUSTUP_INIT_URL"
			chmod 755 "$K/tools/rust-pc/rustup-init"
		fi
	fi
	AMD64_ROOTFS=$tree "$G2K/tools/scripts/amd64_chroot.sh" --user \
		"/work/garaho2k/scripts/build-emulator-deb.sh --in-chroot '$version~ubuntu24.04' '${java##*/}' '${flash##*/}'"
	echo "=== Checking what it adds to a PC ==="
	python3 "$G2K/scripts/check-deb-footprint.py" "$unchecked/$deb" || {
		echo "not put into out/debs: $unchecked/$deb" >&2
		exit 1
	}
	rm -f "$G2K"/out/debs/garaho2k-emulator_*_amd64.deb
	mv "$unchecked/$deb" "$G2K/out/debs/"
	echo "=== $G2K/out/debs/$deb ==="
	exit 0
fi

version=$2
name=garaho2k-emulator
prefix=/usr/lib/$name
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
stage=$work/stage	# everything, with headers
root=$work/debian/$name	# what goes into the package
mkdir -p "$work/pc" "$root/DEBIAN" "$root$prefix" "$root/usr/bin" "$root/usr/share/doc/$name"

# The old kind of rpath, which also covers what the libraries in there need themselves.
export PKG_CONFIG_PATH=$work/pc LDFLAGS="-Wl,--disable-new-dtags,-rpath,$prefix/lib"
for comp in ui/libbananui ui/shell ui/apps ui/clock system/sysd emulator; do
	echo "=== Building $comp ==="
	opts=
	# The shell's own status icons, which the phone keeps in the Adwaita directory.
	[ "$comp" != ui/shell ] || opts=-Dcellular_icon_dir=$prefix/share/pixmaps
	[ "$comp" != ui/apps ] || opts=-Dvideo=enabled
	# werror: Ubuntu's compiler adds warnings that Debian's does not have.
	{
		meson setup "$work/build/$comp" "$G2K/$comp" --prefix="$prefix" --libdir=lib \
			--sysconfdir="$prefix/etc" --buildtype=release -Dwerror=false $opts &&
		ninja -C "$work/build/$comp" &&
		DESTDIR=$stage meson install -C "$work/build/$comp" --no-rebuild --strip
	} > "$work/log" 2>&1 || { tail -n 40 "$work/log" >&2; exit 1; }
	# Let the next components find the library in the stage.
	for pc in "$stage$prefix"/lib/pkgconfig/*.pc; do
		sed "s|^prefix=.*|prefix=$stage$prefix|" "$pc" > "$work/pc/${pc##*/}"
	done
done

echo "=== Building labwc ==="
mkdir "$work/labwc"
"$G2K/patches/labwc/build-private.sh" "$G2K/out/sources" "$prefix" "$stage" "$work/labwc" \
	> "$work/log" 2>&1 || { tail -n 40 "$work/log" >&2; exit 1; }

java=$G2K/out/sources/$3
if [ ! -f "$java" ]; then
	echo "=== Building the Java runtime ==="
	mkdir "$work/java"
	"$G2K/scripts/build-micromidp-pc.sh" "$G2K/work/micromidp" /work/tools/jdk8 \
		"$prefix/micromidp" "$work/java/micromidp" "$work/java" > "$work/log" 2>&1 ||
		{ tail -n 40 "$work/log" >&2; exit 1; }
	tar -C "$work/java" -cf "$java.part" micromidp
	mv "$java.part" "$java"
fi
tar -C "$stage$prefix" -xf "$java"

flash=$G2K/out/sources/$4
if [ ! -f "$flash" ]; then
	echo "=== Building the Flash player ==="
	"$G2K/scripts/build-flashlite-pc.sh" /work/tools/rust-pc/rustup-init /work/tools/rust-pc \
		/work/tools/jdk8 "$work/flash" > "$work/log" 2>&1 || { tail -n 40 "$work/log" >&2; exit 1; }
	tar -C "$work/flash" -cf "$flash.part" flashlite-player LICENSES RUFFLE-LICENSE.md
	mv "$flash.part" "$flash"
fi
tar -C "$work" -xf "$flash"
fl=$G2K/ui/flashlite
install -D -m 755 "$work/flashlite-player" "$stage$prefix/bin/flashlite-player"
install -D -m 755 "$fl/flashlite-run" "$stage$prefix/bin/flashlite-run"
install -D -m 644 "$fl/org.bananui.FlashLitePlayer.desktop" \
	"$stage$prefix/share/applications/org.bananui.FlashLitePlayer.desktop"
install -D -m 644 "$fl/data/settings.d/flash.ini" "$stage$prefix/share/bananui/settings.d/flash.ini"
# For wallpaper= in home.ini
for f in "$G2K"/ui/flashlite-standby/standby/*.swf; do
	install -D -m 644 "$f" "$stage$prefix/share/bananui/standby/${f##*/}"
done
install -D -m 644 "$G2K/ui/shell/data/micromidp/micromidp.desktop" \
	"$stage$prefix/share/applications/micromidp.desktop"

# Without the headers and the phone's session files.
cp -a "$stage$prefix"/. "$root$prefix/"
cd "$root$prefix"
rm -rf include lib/pkgconfig lib/libigi.a lib/libbananui2.so etc share/wayland-sessions
rm -f bin/bananui-session bin/inputdlg-client
# Ubuntu's own builds of these. Their packages recommend feedbackd (a service and udev rules)
# and, through anthy-common, kasumi (an application in the menu).
lib=/usr/lib/x86_64-linux-gnu
cp -L $lib/libfeedback-0.0.so.0 $lib/libanthy.so.1 $lib/libanthydic.so.1 lib/
mkdir -p share/anthy
cp /usr/share/anthy/anthy.dic share/anthy/
# Icons, GSettings schemas and the types of files (which are pictures) are looked up in
# XDG_DATA_DIRS too.
ln -s /usr/share/mime share/mime
ln -s /usr/share/icons share/icons
ln -s /usr/share/glib-2.0 share/glib-2.0
cat > "$root/usr/bin/bananui-emu" <<EOT
#!/bin/sh
# garaho2k desktop emulator (see bananui-emu --help)
p=$prefix
export PATH="\$p/bin:\$p/libexec:\$PATH" XDG_DATA_DIRS="\$p/share"
exec "\$p/bin/bananui-emu" "\$@"
EOT
chmod 755 "$root/usr/bin/bananui-emu"
ln -s "../lib/$name/bin/bananui-emu-modem-ctl" "$root/usr/bin/bananui-emu-modem-ctl"

{
	echo "garaho2k desktop emulator, https://github.com/ohayoyogi/garaho2k"
	for comp in ui/libbananui ui/shell ui/apps ui/clock emulator; do
		for f in debian/copyright COPYING.md LICENSE; do
			[ -f "$G2K/$comp/$f" ] || continue
			printf '\n===== %s =====\n\n' "$comp"
			cat "$G2K/$comp/$f"
			break
		done
	done
	printf '\n===== system/sysd, ui/clock and bin/bananui-settings =====\n\n'
	echo 'GPL-3.0-or-later. On Debian and Ubuntu: /usr/share/common-licenses/GPL-3'
	. "$G2K/versions.lock"
	printf '\n===== bin/labwc =====\n\nGPL-2.0-only, with wlroots and wayland (MIT) inside. Built from\n'
	printf '%s\n' "$LABWC_ORIG" "$WLROOTS_ORIG" "$WLROOTS_DEBIAN" "$WAYLAND_ORIG"
	echo 'with patches/labwc of the repository above.'
	printf '\n===== micromidp =====\n\n'
	printf '%s %s\n%s %s\n' "$MICROMIDP_REPO" "$MICROMIDP_COMMIT" \
		"$MICRO_SMAF_SYNTH_REPO" "$MICRO_SMAF_SYNTH_COMMIT"
	echo "The licenses are in $prefix/micromidp/licenses."
	printf '\n===== bin/flashlite-player: ui/flashlite (MIT OR Apache-2.0) =====\n\n'
	cat "$G2K/ui/flashlite/LICENSE-MIT"
	printf '\n===== bin/flashlite-player: Ruffle %s, with patches/ruffle =====\n\n' "$RUFFLE_BASE_COMMIT"
	cat "$work/RUFFLE-LICENSE.md"
	printf '\n===== bin/flashlite-player: Noto Sans, a part of it, in Ruffle =====\n\n'
	echo 'Copyright 2022 The Noto Project Authors (https://github.com/notofonts/latin-greek-cyrillic)'
	cat "$G2K/LICENSES/OFL-1.1.txt"
	printf '\n===== bin/flashlite-player: Rust crates =====\n\n'
	cat "$work/LICENSES"
	printf '\n===== share/bananui/standby =====\n\n'
	cat "$G2K/ui/flashlite-standby/LICENSE-MOVIES" "$G2K/LICENSES/CC-BY-4.0.txt"
	for p in libfeedback-0.0-0 libanthy1t64 anthy-common; do
		printf '\n===== %s %s, from Ubuntu 24.04 =====\n\n' "$p" \
			"$(dpkg-query -W -f '${Version}' "$p")"
		cat "/usr/share/doc/$p/copyright"
	done
} > "$root/usr/share/doc/$name/copyright"

# Library dependencies from the programs themselves.
cd "$work"
printf 'Source: %s\n\nPackage: %s\nArchitecture: amd64\n' "$name" "$name" > debian/control
find "$root$prefix/bin" "$root$prefix/sbin" "$root$prefix/lib" "$root$prefix/libexec" -type f | while read -r f; do
	# Not Ubuntu's copies: they need only each other, libc and glib.
	# The Java runtime is 32-bit and has its libraries with it.
	case $f in */libanthy*|*/libfeedback*) continue ;; esac
	[ "$(head -c 4 "$f" | tail -c 3)" != ELF ] || echo "$f"
done > elf
libs=$(xargs dpkg-shlibdeps -O --ignore-missing-info -l"$root$prefix/lib" < elf 2>"$work/log" |
	sed -n 's/^shlibs:Depends=//p')
[ -n "$libs" ] || { cat "$work/log" >&2; exit 1; }
cat > "$root/DEBIAN/control" <<EOT
Package: $name
Version: $version
Architecture: amd64
Maintainer: ohayoyogi <77435669+ohayoyogi@users.noreply.github.com>
Section: utils
Priority: optional
Installed-Size: $(du -sk "$root/usr" | cut -f1)
Depends: $libs, wlr-randr, dbus-daemon, libglib2.0-bin, python3, xkb-data, shared-mime-info, adwaita-icon-theme, fonts-noto-cjk
Recommends: alsa-utils
Suggests: ffmpeg, wf-recorder
Description: garaho2k phone interface in a window on a PC
 Runs the interface of garaho2k, a Linux system for Japanese feature phones, on
 an ordinary desktop: the screen and the phone's keys in one window, with a fake
 modem and battery. It does not use the network, the modem or the power settings
 of the PC. Start it with "bananui-emu".
EOT
dpkg-deb --root-owner-group -Zxz --build "$root" \
	"$G2K/out/emulator-deb/${name}_${version}_amd64.deb" >/dev/null
