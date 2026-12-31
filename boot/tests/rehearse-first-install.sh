#!/bin/bash
# SPDX-License-Identifier: MIT
# Rehearse scripts/first-install.py against a stand-in phone: the initramfs's own armhf
# busybox under qemu, with telnetd on 172.16.42.1. Runs as a normal user, in user, mount and
# network namespaces of its own (newuidmap: package uidmap), so nothing outside them
# can change. Directories stand in for the userdata and cache partitions: that the
# kernel mounts a stock phone's ext4, and leaves it clean, is NOT tested here.
#   boot/tests/rehearse-first-install.sh BUSYBOX [kyf31|kyf39]      (boot/rootfs-init/bin/busybox)
set -euo pipefail
[ "${FI_INNER:-}" ] || exec env FI_INNER=1 unshare -Umnpf --kill-child --map-auto --map-root-user --mount-proc bash "$0" "$@"
G2K=$(cd "$(dirname "$0")/../.." && pwd)
BB=$(realpath "$1")
M=${2:-kyf39}; U=${M^^}
case $M in kyf31) O=kyf39 ;; kyf39) O=kyf31 ;; *) exit 2 ;; esac
[ "$(id -u)" = 0 ] && ! grep -qE '^ *0 +0 ' /proc/self/uid_map || { echo "run this as a normal user" >&2; exit 1; }
# Everything lives in a tmpfs that ends with the namespace: nothing here deletes files or
# binds a host directory, so there is no cleanup that could reach outside.
T=/mnt
mount -t tmpfs -o size=2500M tmpfs "$T"
ip link set lo up
ip addr add 172.16.42.1/32 dev lo

# a copy of the repository without its outputs, as the script finds its inputs beside itself
R=$T/g2k
mkdir -p "$R/out" "$R/boot/out"
cp -a "$G2K/scripts" "$G2K/tools" "$R/"
cp -a "$G2K/boot/first-install" "$G2K/boot/standalone" "$R/boot/"

# the phone
P=$T/phone
mkdir -p "$P"/{bin,dev,proc,sys,run,tmp,etc}
cp "$BB" "$P/bin/busybox"
for a in $(qemu-arm-static "$BB" --list); do [ "$a" = busybox ] || ln -s busybox "$P/bin/$a"; done
cp "$(command -v qemu-arm-static)" "$P/bin/"
for f in null zero urandom tty; do : > "$P/dev/$f"; mount --bind "/dev/$f" "$P/dev/$f"; done
mkdir "$P/dev/pts"
mount -t devpts -o newinstance,ptmxmode=0666,mode=620 devpts "$P/dev/pts"
ln -s pts/ptmx "$P/dev/ptmx"
mount -t proc proc "$P/proc"
mount -t tmpfs tmpfs "$P/run"
printf 'kyocera,%s\0qcom,msm8909\0' $M > "$P/etc/compatible"
# mount and umount of a "partition": its directory, bound
for d in data cache; do mkdir -p "$P/parts/$d"; truncate -s 16M "$P/parts/$d.dev"; mkfs.ext4 -q -F "$P/parts/$d.dev"; done
D=$P/parts/data C=$P/parts/cache
# (by path: the busybox shell runs its own applets before anything in PATH)
cat > "$P/bin/fakemount" <<'M'
#!/bin/sh
opts=
while [ $# -gt 2 ]; do [ "$1" != -o ] || opts=$2; shift; done
busybox mount -o bind "${1%.dev}" "$2" || exit 1
case ,$opts, in *,ro,*) busybox mount -o remount,bind,ro "$2" ;; esac
M
chmod +x "$P/bin/fakemount"
mkdir -p "$D/app" "$D/local"
echo android > "$D/app/keep"
env -i PATH=/bin FI_DATA_DEV=/parts/data.dev FI_CACHE_DEV=/parts/cache.dev FI_COMPATIBLE=/etc/compatible FI_MOUNT=/bin/fakemount \
	"$(command -v chroot)" "$P" /bin/busybox telnetd -F -l /bin/sh -b 172.16.42.1:23 &
sleep 1

# a small rootfs with what a real one has: hard links, setuid, owners, a machine's identity
S=$T/tree
mkdir -p "$S"/{etc/bananui,etc/dropbear,usr/{bin,sbin,local/libexec},root/.ssh,proc,dev,home/phone}
for f in usr/local/libexec/bananui-shell usr/sbin/dropbear usr/bin/rmtfs usr/sbin/wpa_supplicant \
	etc/bananui/shell.ini usr/bin/labwc; do echo x > "$S/$f"; done
printf 'root:x:0:0::/root:/bin/sh\nphone:x:1100:1100::/home/phone:/bin/sh\n' > "$S/etc/passwd"
: > "$S/etc/machine-id"
head -c 40000000 /dev/urandom > "$S/usr/bin/su"
chmod 4755 "$S/usr/bin/su"
ln "$S/usr/bin/su" "$S/usr/bin/su2"
ln -s /usr/bin/su "$S/usr/bin/link"
chown 1100:1100 "$S/home/phone"
echo secret > "$S/etc/dropbear/host_key"
echo secret > "$S/root/.ssh/authorized_keys"
mkdir -p "$S/root/.config/bananui" "$S/home/builder/x"
mkdir -p "$T/pl/extlinux"
for f in zImage-dtb initramfs.cpio.gz $M.dtb; do head -c 3000000 /dev/urandom > "$T/pl/extlinux/$f"; done
printf 'default mainline\nlabel mainline\n linux zImage-dtb\n initrd initramfs.cpio.gz\n fdt %s.dtb\n append x\n' $M > "$T/pl/extlinux/extlinux.conf"
(cd "$T/pl" && sha256sum extlinux/* > SHA256SUMS && tar -czf "$R/boot/out/extlinux-$M.tar.gz" extlinux SHA256SUMS)
echo subdisplay > "$R/out/kyf31-subdisplay"
echo "ssh-ed25519 AAAA rehearsal" > "$T/key.pub"

# run with a terminal that answers $1
answer() {
	a=$1; shift
	python3 -I - "$a" "$@" <<'PY'
import os, pty, sys
answer, cmd = sys.argv[1], sys.argv[2:]
pid, fd = pty.fork()
if pid == 0:
    os.execvp(cmd[0], cmd)
buf = b""
sent = False
seen = 0
while True:
    try:
        d = os.read(fd, 65536)
    except OSError:
        break
    if not d:
        break
    buf += d
    if b"press Enter" in buf[seen:]:
        os.write(fd, b"\n")
        seen = len(buf)
    if not sent and b" to continue, anything else" in buf:
        os.write(fd, answer.encode() + b"\n")
        sent = True
open(os.environ.get("LOG", "/dev/null"), "wb").write(buf)
sys.exit(os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]))
PY
}
FI=("$R/scripts/first-install.py" --device "$M")
export LOG=$T/log
shown() { grep -qF "$1" "$LOG" || { echo "missing: $1"; cat "$LOG"; exit 1; }; }
ok() { echo "ok: $*"; }
sums() { tar -C "$P/parts" --sort=name -cf - . | sha256sum; }

# KEDL: a stand-in for the tool, with a small eMMC in a file
mkdir -p "$R/tools/kedl"
cat > "$R/tools/kedl/kedl.py" <<'PY'
import os, struct, sys
IMG = os.environ["FAKE_EMMC"]
class Sahara:
    _serial = int(os.environ.get("FAKE_SERIAL", "1"))
    def vendor_cmd_b9_read_raw(self, lba, n):
        with open(IMG, "rb") as f:
            f.seek(lba * 512)
            return f.read(n * 512)
class Qdl:
    def __init__(self, vid, pid):
        self._sahara, self.partitions = Sahara(), {}
    def connect(self):
        return True
    def disconnect(self):
        pass
    def read_gpt(self):
        e = self._sahara.vendor_cmd_b9_read_raw(2, 32)
        for i in range(0, len(e), 128):
            a, b = struct.unpack_from("<QQ", e, i + 32)
            if b:
                name = e[i + 56:i + 128].decode("utf-16le").rstrip("\0")
                self.partitions[name] = {"first_lba": a, "sectors": b - a + 1}
        return os.path.getsize(IMG) // 512
    def partition_checksum(self, name):
        p = self.partitions[name]
        d = self._sahara.vendor_cmd_b9_read_raw(p["first_lba"], p["sectors"])
        return (sum(memoryview(d).cast("I")) + (name == "bootwork")) & 0xffffffff
    def write_partition(self, name, data):
        with open(IMG, "r+b") as f:
            f.seek(self.partitions[name]["first_lba"] * 512)
            f.write(data)
        return True
if __name__ == "__main__":
    assert sys.argv[1:4] == ["dump", "--full", "-o"]
    # stops halfway, as an unplugged cable does
    with open(IMG, "rb") as f, open(sys.argv[4], "wb") as o:
        o.write(f.read(os.path.getsize(IMG) // 1024 * 512))
PY
export FAKE_EMMC=$T/emmc.img
python3 -I - "$FAKE_EMMC" "$T/lk2nd.img" "$M" <<'PY'
import binascii, os, struct, sys
names = {"boot": (151552, 32768), "recovery": (184320, 32768), "system": (217088, 8192), "bootwork": (225280, 8)}
names.update({f"p{i}": (225288 + 8 * i, 8) for i in range(37)})
e = b"".join(b"\1" * 32 + struct.pack("<QQQ", a, a + n - 1, 0) + k.encode("utf-16le").ljust(72, b"\0")
             for k, (a, n) in names.items()).ljust(128 * 128, b"\0")
total = 226304
h = bytearray(512)
h[:8] = b"EFI PART"
struct.pack_into("<Q", h, 0x20, total - 1)
struct.pack_into("<QIII", h, 72, 2, 128, 128, binascii.crc32(e))
with open(sys.argv[1], "wb") as f:
    f.truncate(total * 512)
    f.seek(512); f.write(h + e)
    f.seek(151552 * 512); f.write(b"ANDROID!" + os.urandom(100000))
    f.seek(217088 * 512 + 5000); f.write(b"\nro.product.model=" + sys.argv[3].upper().encode() + b"\n")
open(sys.argv[2], "wb").write(b"ANDROID!" + os.urandom(50000) + b"lk2nd kyocera," + sys.argv[3].encode() + b"\0")
PY
sed -i 's/^EMMC_BYTES = .*/EMMC_BYTES = 226304 * 512/' "$R/scripts/first-install.py"
B=$T/backup
emmc() { sha256sum < "$FAKE_EMMC"; }
stock=$(emmc)
! answer $U "${FI[@]}" backup "$B"; shown "it continues from there"
answer $U "${FI[@]}" backup "$B" || { cat "$LOG"; exit 1; }
shown "The backup is complete and checked"; cmp "$FAKE_EMMC" "$B/full_emmc.img"; [ "$(stat -c %a "$B")" = 700 ]
[ "$(emmc)" = "$stock" ]; ok "backup: continues after a break, checked, nothing written"
! answer no "${FI[@]}" write-boot "$B" "$T/lk2nd.img"; shown "stopped. Nothing was changed"
! FAKE_SERIAL=2 answer $U "${FI[@]}" write-boot "$B" "$T/lk2nd.img"; shown "another phone"
[ "$(emmc)" = "$stock" ]; ok "write-boot: a refusal or another phone writes nothing"
answer $U "${FI[@]}" write-boot "$B" "$T/lk2nd.img" || { cat "$LOG"; exit 1; }
shown VERIFIED; [ "$(emmc)" != "$stock" ]
answer $U "${FI[@]}" backup "$T/later" || true
answer $U "${FI[@]}" backup "$T/later" || { cat "$LOG"; exit 1; }
! answer $U "${FI[@]}" restore-boot "$T/later" "$T/lk2nd.img"; shown "after garaho2k was installed"
ok "a backup of an installed phone is not taken for the stock one"
cmp "$T/lk2nd.img" "$B/lk2nd-written.img"
answer $U "${FI[@]}" restore-boot "$B" || { cat "$LOG"; exit 1; }
shown VERIFIED; [ "$(emmc)" = "$stock" ]; ok "write-boot, then restore-boot: the eMMC is as before"

# as tools/scripts/pack-rootfs.sh does
pack() {
	tar -C "$S" --one-file-system --numeric-owner --xattrs --sort=name -cf "$R/out/phone-rootfs-$M.tar" .
	(cd "$R/out" && sha256sum phone-rootfs-$M.tar > phone-rootfs-$M.tar.sha256)
}
pack
before=$(sums)
! answer $U "${FI[@]}" install --key "$T/key.pub"; shown "keys or personal settings"; shown home/builder
rm -r "$S/etc/dropbear/host_key" "$S/root/.ssh/authorized_keys" "$S/root/.config" "$S/home/builder"
pack
[ "$(sums)" = "$before" ]; ok "a rootfs with keys or a person's files is refused"
# a dry run needs no phone, asks nothing, touches nothing, and names what a real run does
for step in "backup $T/none" "write-boot $B $T/lk2nd.img" "restore-boot $B" install remove setup-ssh; do
	"${FI[@]}" --dry-run --host 127.0.0.9 $step < /dev/null > "$T/dry-${step%% *}" 2>&1 || { cat "$T/dry-${step%% *}"; exit 1; }
done
[ "$(sums)" = "$before" ] && [ "$(emmc)" = "$stock" ] && [ ! -e "$T/none" ]
grep -q 'kyf31_flash_part.py boot .* --expect .* --write' "$T/dry-write-boot"
ok "--dry-run: no phone needed, nothing changed"
! answer no "${FI[@]}" install --key "$T/key.pub"; shown "stopped. Nothing was changed"
[ "$(sums)" = "$before" ]; ok "a refusal leaves both partitions as they were"
! answer ${O^^} "$R/scripts/first-install.py" --device $O install --key "$T/key.pub" --payload "$R/boot/out/extlinux-$M.tar.gz"
printf 'kyocera,%s\0' $O > "$P/etc/compatible"
! answer $U "${FI[@]}" install --key "$T/key.pub"; shown "not a $M"
printf 'kyocera,%s\0' $M > "$P/etc/compatible"
[ "$(sums)" = "$before" ]; ok "another model is refused"

# the archive changes on its way: stop, then a second run replaces the unfinished one
cp "$R/scripts/first-install.py" "$T/fi.py"
sed -i 's/s.sendall(chunk)/s.sendall(chunk[:-1] + b"?")/' "$R/scripts/first-install.py"
! answer $U "${FI[@]}" install --key "$T/key.pub"; shown "arrived damaged"; shown "100 %"
cp "$T/fi.py" "$R/scripts/first-install.py"
[ ! -e "$C/extlinux/extlinux.conf" ]
[ ! -e "$D/local/trixie" ] && [ -d "$D/local/trixie.installing" ]
ok "a damaged transfer is not used"

answer $U "${FI[@]}" install --key "$T/key.pub" || { cat "$LOG"; exit 1; }
shown "Installed. Take the battery out"
[ "$(cat "$D/app/keep")" = android ]
r=$D/local/trixie
[ ! -e "$D/local/trixie.installing" ]
cmp "$S/usr/bin/su" "$r/usr/bin/su"
[ "$(stat -c '%a %h' "$r/usr/bin/su")" = "4755 2" ]
[ "$(stat -c %u "$r/home/phone")" = 1100 ]
[ "$(readlink "$r/usr/bin/link")" = /usr/bin/su ]
cmp "$T/key.pub" "$r/root/.ssh/authorized_keys"
[ "$(stat -c %a "$r/root/.ssh/authorized_keys")" = 600 ]
grep -qxE '[0-9a-f]{32}' "$r/etc/machine-id"
[ -x "$D/local/kyf31/kyf31-subdisplay" ]
(cd "$C" && sha256sum -c --quiet "$T/pl/SHA256SUMS")
! grep -q " $P/run/fi-" /proc/mounts
ok "installed: owners, modes and links kept, Android's file kept, everything unmounted"

before=$(sums)
! answer $U "${FI[@]}" install --key "$T/key.pub"; shown "installed already"
! answer no "${FI[@]}" remove; shown "stopped. Nothing was changed"
[ "$(sums)" = "$before" ]; ok "an installed phone is not touched again"

# the usual update works on what was installed
cp "$R/boot/out/extlinux-$M.tar.gz" "$P/run/p.tar.gz"
cp "$R/boot/standalone/out/cache-update.sh" "$P/run/"
s=$(sha256sum < "$P/run/p.tar.gz")
env -i PATH=/bin CACHE_DEV=/parts/cache.dev CACHE_COMPATIBLE=/etc/compatible "$(command -v chroot)" "$P" /bin/sh -c 'mount() { /bin/fakemount "$@"; }; . /run/cache-update.sh' \
	cache-update update /run/p.tar.gz "${s%% *}" > "$LOG" 2>&1 || { cat "$LOG"; exit 1; }
ok "cache-update.sh takes over from here"

answer $U "${FI[@]}" remove || { cat "$LOG"; exit 1; }
shown "removed"
[ -z "$(ls "$D/local")" ] && [ -e "$D/app/keep" ] && [ ! -e "$C/extlinux" ]
ok "removed: only garaho2k is gone"

# lk2nd cannot read a cache that was not unmounted cleanly
printf '\106' | dd of="$P/parts/cache.dev" bs=1 seek=1120 conv=notrunc 2>/dev/null
! answer $U "${FI[@]}" install --key "$T/key.pub"; shown "DO NOT REBOOT"; shown "DO NOT REBOOT the phone"
ok "a cache left unclean is reported"
echo "first-install rehearsal passed"
