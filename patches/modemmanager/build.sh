#!/bin/sh
# SPDX-License-Identifier: MIT
# Backport Debian's ModemManager 1.24.2-2 (forky/sid) to trixie for the KYF31.
# Run in a trixie armhf chroot with the build dependencies installed and the source package
# in the current directory (apt-get source --download-only modemmanager=1.24.2-2);
# rootfs/mk-modemmanager.sh does all of that. Copies the .deb files to OUT.
#
# Changes from Debian's build:
# - polkit off. Debian's permissive polkit makes the daemon need polkitd, which the phone
#   does not run; the D-Bus policy below decides who may talk to ModemManager instead.
# - no journal logging: the phone has no systemd, MM logs to the file the boot script gives.
# - systemd_suspend_resume stays on: login1-shim (system/login1-shim) stands in for logind,
#   so MM goes quiet (--test-quick-suspend-resume) while the screen is off.
# - plugins: generic and qcom-soc only; the KYF31's modem is the SoC's (QRTR + BAM-DMUX).
# - patches/modemmanager/*.patch are added to debian/patches: the bearer stops asking for
#   WDS dormancy reports, which it never uses and which wake the host during a data call;
#   upstream's fix for manager calls (mmcli -G, --scan-modems) failing with "Cancelled"
#   after the first quick suspend.
# - tests are not run (nocheck, also as a build profile): under qemu they take long and need a bus.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
out=${1:-$root/out}
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)
dpkg-source -x modemmanager_1.24.2-2.dsc
cd modemmanager-1.24.2

plugins=$(sed -n "s/^option('\(plugin_[a-z0-9_]*\)'.*/\1/p" meson_options.txt |
	while read -r p; do
		case $p in
		plugin_generic|plugin_qcom_soc) echo "-D$p=enabled" ;;
		*) echo "-D$p=disabled" ;;
		esac
	done | tr '\n' ' ')
grep -q -- '-Dpolkit=permissive' debian/rules
sed -i "s|-Dpolkit=permissive|-Dpolkit=no -Dsystemd_journal=false -Dsystemd_suspend_resume=true $plugins|" \
	debian/rules
# Without polkit nothing is installed in usr/share/polkit-1, and the daemon needs no polkitd.
sed -i '/^Package: modemmanager$/,/^Description:/{/^ *polkitd,$/d}' debian/control
! awk '/^Package: modemmanager$/,/^Description:/' debian/control | grep -q polkitd
sed -i '\|^usr/share/polkit-1/$|d' debian/modemmanager.install
mkdir -p debian/patches
for patch in "$root"/*.patch; do
	cp "$patch" debian/patches/
	echo "${patch##*/}" >> debian/patches/series
done
cp "$root/org.freedesktop.ModemManager1.conf" debian/kyf31-ModemManager1.conf
printf '\nexecute_after_dh_install:\n\t[ ! -d debian/modemmanager ] || install -m 0644 debian/kyf31-ModemManager1.conf %s\n' \
	'debian/modemmanager/usr/share/dbus-1/system.d/org.freedesktop.ModemManager1.conf' >> debian/rules

DEBEMAIL=noreply@localhost DEBFULLNAME=KYF31 dch -v 1.24.2-2+kyf31.3 --distribution trixie \
	--force-distribution 'KYF31: backport to trixie; no polkit or journal; generic and qcom-soc plugins only; D-Bus access for root and the phone group; no WDS dormancy reports; auth after suspend fix from upstream.'
# Apply the series now and check that our patch is in, rather than trusting the build to do it.
dpkg-source --before-build .
grep -q 'Skip unused dormancy reports' src/mm-bearer-qmi.c
grep -q 'MM_BASE_MANAGER_CLEANUP_EXIT' src/main.c
DEB_BUILD_OPTIONS=nocheck dpkg-buildpackage -B -uc -us -Pnocheck,nodoc
cp ../*.deb "$out/"
