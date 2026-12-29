#!/bin/sh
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
# The compositor is phoc: labwc, the phone's, is too old in Ubuntu 24.04.
#
# Usage: ./scripts/build-emulator-deb.sh
set -eu
G2K=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

if [ "${1:-}" != --in-chroot ]; then
	K=${G2K_WORKSPACE:-$(cd "$G2K/.." && pwd)}
	tree=$K/rootfs-noble-amd64
	packages="meson ninja-build gcc dpkg-dev pkgconf gettext python3
		libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev
		librsvg2-dev libpango1.0-dev libgdk-pixbuf-2.0-dev libgtk-4-dev
		libgnome-desktop-3-dev libfeedback-dev libanthy-dev libgsound-dev
		libglib2.0-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev
		libswresample-dev libasound2-dev"
	packages=$(echo $packages)
	if [ ! -e "$tree" ]; then
		command -v mmdebstrap >/dev/null || { echo "install mmdebstrap on the host first" >&2; exit 1; }
		m=${UBUNTU_MIRROR:-http://archive.ubuntu.com/ubuntu}
		sudo mmdebstrap --mode=root --variant=minbase --include="$packages" \
			noble "$tree" "deb $m noble main universe" "deb $m noble-updates main universe"
		echo "$packages" | sudo tee "$tree/.garaho2k-packages" >/dev/null
	elif [ "$(cat "$tree/.garaho2k-packages" 2>/dev/null)" != "$packages" ]; then
		echo "$tree is incomplete or older than this script: remove it and run this again" >&2
		exit 1
	fi
	mkdir -p "$G2K/out/debs"
	# The version follows the commit; a later commit is a newer package.
	version=0.1.0+git$(git -C "$G2K" log -1 --format=%cd.%h --date=format:%Y%m%d%H%M%S)
	[ -z "$(git -C "$G2K" status --porcelain)" ] || version=$version+local
	AMD64_ROOTFS=$tree exec "$G2K/tools/scripts/amd64_chroot.sh" --user \
		"/work/garaho2k/scripts/build-emulator-deb.sh --in-chroot '$version~ubuntu24.04'"
fi

version=$2
name=garaho2k-emulator
prefix=/usr/lib/$name
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
stage=$work/stage	# everything, with headers
root=$work/debian/$name	# what goes into the package
mkdir -p "$work/pc" "$root/DEBIAN" "$root$prefix" "$root/usr/bin" "$root/usr/share/doc/$name"

export PKG_CONFIG_PATH=$work/pc LDFLAGS="-Wl,-rpath,$prefix/lib"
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

# Without the headers, the toolkit's examples and the phone's session files.
cp -a "$stage$prefix"/. "$root$prefix/"
cd "$root$prefix"
rm -rf include lib/pkgconfig lib/libigi.a lib/libbananui2.so etc share/wayland-sessions
rm -f bin/bananui-uitest bin/bananui-menutest bin/bananui-session bin/inputdlg-client \
	share/applications/de.abscue.obp.Bananui.UITest.desktop \
	share/applications/de.abscue.obp.Bananui.MenuTest.desktop
# Icons and phoc's GSettings schemas are looked up in XDG_DATA_DIRS too.
ln -s /usr/share/icons share/icons
ln -s /usr/share/glib-2.0 share/glib-2.0
cat > "$root/usr/bin/bananui-emu" <<EOT
#!/bin/sh
# Garaho2k desktop emulator (see bananui-emu --help)
p=$prefix
export PATH="\$p/bin:\$p/libexec:\$PATH" XDG_DATA_DIRS="\$p/share"
exec "\$p/bin/bananui-emu" "\$@"
EOT
chmod 755 "$root/usr/bin/bananui-emu"
ln -s "../lib/$name/bin/bananui-emu-modem-ctl" "$root/usr/bin/bananui-emu-modem-ctl"

{
	echo "Garaho2k desktop emulator, https://github.com/ohayoyogi/garaho2k"
	for comp in ui/libbananui ui/shell ui/apps ui/clock emulator; do
		for f in debian/copyright COPYING.md LICENSE; do
			[ -f "$G2K/$comp/$f" ] || continue
			printf '\n===== %s =====\n\n' "$comp"
			cat "$G2K/$comp/$f"
			break
		done
	done
	printf '\n===== system/sysd =====\n\nGPL-3.0-or-later\n'
} > "$root/usr/share/doc/$name/copyright"

# Library dependencies from the programs themselves.
cd "$work"
printf 'Source: %s\n\nPackage: %s\nArchitecture: amd64\n' "$name" "$name" > debian/control
find "$root$prefix/bin" "$root$prefix/sbin" "$root$prefix/lib" "$root$prefix/libexec" -type f | while read -r f; do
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
Depends: $libs, phoc, dbus-daemon, libglib2.0-bin, python3, xkb-data, anthy, adwaita-icon-theme, fonts-noto-cjk
Recommends: alsa-utils, ffmpeg, wf-recorder
Description: Garaho2k phone interface in a window on a PC
 Runs the interface of Garaho2k, a Linux system for Japanese feature phones, on
 an ordinary desktop: the screen and the phone's keys in one window, with a fake
 modem and battery. It does not use the network, the modem or the power settings
 of the PC. Start it with "bananui-emu".
EOT
deb=$G2K/out/debs/${name}_${version}_amd64.deb
rm -f "$G2K/out/debs/${name}"_*_amd64.deb
dpkg-deb --root-owner-group -Zxz --build "$root" "$deb" >/dev/null
echo "=== $deb ==="
