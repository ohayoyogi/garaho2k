#!/bin/bash
# SPDX-License-Identifier: MIT
# Compare a rootfs tree (unpacked mk-rootfs.sh output, or a copy of the phone's) with the
# record from the phone in rootfs/reference/. Versions are not compared: they are a record of what
# the phone was tested with, not a requirement.
# Needs dpkg and python3 on the host; reads the tree only.
#
# Usage: compare-rootfs.sh TREE [OUTDIR]
#   OUTDIR gets packages.tsv, manual.txt, unowned.txt for TREE (default: a temporary dir).
set -eu
[ $# -ge 1 ] || { echo "usage: $0 TREE [OUTDIR]" >&2; exit 2; }
R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
DOC=$R/reference
T=$(CDPATH= cd -- "$1" && pwd)
O=${2:-$(mktemp -d)}
mkdir -p "$O"

dpkg-query --admindir="$T/var/lib/dpkg" -W \
	-f '${db:Status-Abbrev}\t${Package}:${Architecture}\t${Version}\n' | LC_ALL=C sort -t "$(printf '\t')" -k2 > "$O/packages.tsv"
python3 -I - "$T" "$O" <<'EOF'
import os, sys, glob, re
T, O = sys.argv[1], sys.argv[2]
# manual = installed minus apt's Auto-Installed
auto, pkg = set(), None
try:
    for l in open(T + "/var/lib/apt/extended_states"):
        if l.startswith("Package:"): pkg = l.split()[1]
        elif l.startswith("Auto-Installed: 1") and pkg: auto.add(pkg)
except FileNotFoundError: pass
inst = [l.split("\t")[1].split(":")[0] for l in open(O + "/packages.tsv") if l.startswith("ii")]
open(O + "/manual.txt", "w").write("".join(p + "\n" for p in sorted(set(inst) - auto)))
# files no package owns (same rules as rootfs/reference/unowned-*.txt)
owned = set()
for f in glob.glob(T + "/var/lib/dpkg/info/*.list"):
    owned.update(l.rstrip("\n") for l in open(f, errors="replace"))
for f in glob.glob(T + "/var/lib/dpkg/info/*.conffiles"):
    owned.update(l.split()[0] for l in open(f, errors="replace") if l.strip())
div = T + "/var/lib/dpkg/diversions"
if os.path.exists(div):
    owned.update(l.rstrip("\n") for l in open(div))
skip = ("/usr/local", "/proc", "/sys", "/dev", "/run", "/tmp", "/var/lib/dpkg", "/var/lib/apt",
        "/var/cache", "/var/log", "/root", "/home", "/data", "/initrd", "/opt", "/var/lib/systemd",
        "/var/tmp", "/usr/lib/firmware", "/usr/lib/locale/locale-archive", "/etc/ssl/certs",
        "/usr/share/mime")
out = []
for top in ("/etc", "/usr", "/var", "/srv"):
    for d, ds, fs in os.walk(T + top):
        rel = d[len(T):]
        if rel.startswith(skip): ds[:] = []; continue
        for n in fs + [x for x in ds if os.path.islink(os.path.join(d, x))]:
            p = os.path.join(rel, n)
            if p not in owned and not p.endswith((".pyc", ".cache")) and "__pycache__" not in p:
                out.append(p)
open(O + "/unowned.txt", "w").write("".join(p + "\n" for p in sorted(out)))
EOF

names() { grep -v '^#' "$1" | cut -f2 | cut -d: -f1 | LC_ALL=C sort -u; }
echo "== packages: only on the phone (<) / only in $1 (>)"
diff <(names "$DOC/packages-20261207.tsv") <(names "$O/packages.tsv") | grep '^[<>]' || echo "(none)"
echo "== our own files (the 'own' section of the phone's record) missing from $1"
sed -n '/^## own/,/^## /p' "$DOC"/unowned-20261207.txt | grep '^/' | grep -vE '\.(prev|lock)$|\.pre-|before-switcher' |
	while read -r p; do
		[ -e "$T$p" ] || [ -L "$T$p" ] && continue
		case $p in
		/etc/bananui/phoc-kyf31.ini)
			echo "$p  (for phoc, which is no longer used)";;
		/etc/default/wroomd|/etc/udev/rules.d/77-wroomd-net-qcom.rules|/etc/dbus-1/system.d/de.abscue.obp.Wroomd.conf)
			echo "$p  (for wroomd, which is no longer used)";;
		/etc/xkb/*|/usr/share/X11/xkb/symbols/kyf31)
			echo "$p  (written by the initramfs at every UI start)";;
		/etc/bananui/touchpad-off|/etc/bananui/audio.ini)
			echo "$p  (state the shell or the audio bridge writes)";;
		/etc/dbus-1/system.d/*|/etc/bananui/audio.ini.example|/usr/share/icons/*|/usr/share/feedbackd/themes/kyf31.json)
			echo "$p  (installed with our programs, not the rootfs)";;
		*) echo "$p  ** not provided by mk-rootfs.sh **";;
		esac
	done
echo "== lists for $1 are in $O"
