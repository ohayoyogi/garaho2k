#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Put garaho2k on a phone for the first time, and take it off again (docs/PHONE-INSTALL.md,
docs/PHONE-RESTORE.md).

  first-install.py backup DIR            KEDL: read the whole eMMC into DIR and check it
  first-install.py write-boot DIR LK2ND  KEDL: replace the stock boot with lk2nd
  first-install.py install               installer image: the rootfs, the ssh key, /cache
  first-install.py setup-ssh             first normal start: let install-cache.sh reach the phone
  first-install.py remove                installer image: delete garaho2k from the phone
  first-install.py restore-boot DIR [LK2ND]  KEDL: put the stock boot back

--device kyf31|kyf39 comes before the step. This is a helper: everything it does can be done by hand,
and the documents above give those commands. Each step prints them before it runs them:
  [PC]     runs on this computer, in the repository's top directory
  [phone]  runs on the phone, over the USB telnet, by boot/first-install/phone.sh
With --dry-run a step only prints them; it needs no phone and changes nothing.

Every step that writes to the phone first says what it is going to change and waits for the
phone's model name to be typed; there is no option to skip that. DIR holds the phone's own data (IMEI, calibration, messages): never share it.
"""
import argparse
import hashlib
import os
import re
import shlex
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
from pathlib import Path

G2K = Path(__file__).resolve().parents[1]
WORK = Path(os.environ.get("G2K_WORKSPACE") or G2K.parent)
TOOLS = G2K / "tools/scripts"
sys.path.insert(0, str(TOOLS))
import kyf31_mlsh  # noqa: E402

EMMC_BYTES = 15269888 * 512
MARGIN_KIB = 300 * 1024		# for the first start: logs, settings, the modem's EFS copy
PORT = 9100
WRITTEN = "lk2nd-written.img"	# in the backup: what write-boot put in boot
# What a freshly built tree does not have: keys and settings of a phone or a person. UI data in
# /root would also make the phone run the UI as root.
PRIVATE = re.compile(r"(etc/dropbear|root/\.ssh|var/lib/(kyf31-wifi|modem-efs))/.|etc/ssh/ssh_host_|root/\.bash_history"
                     r"|root/\.config/bananui|root/\.local/share/bananui-utils|home/(?!phone(/|$)).")
# Without these the phone would start into nothing, or could not be reached
NEEDED = ["./usr/local/libexec/bananui-shell", "./usr/sbin/dropbear", "./usr/bin/rmtfs",
          "./usr/sbin/wpa_supplicant", "./etc/bananui/shell.ini", "./usr/bin/labwc"]


DRY = False


def die(text):
    sys.stdout.flush()
    sys.exit("first-install: " + text)


def note(text):
    print(text, flush=True)


def rel(path):
    """As it is typed in the repository's top directory, where every command runs"""
    p = Path(path).absolute()
    return str(p.relative_to(G2K)) if p.is_relative_to(G2K) else str(p)


def show(cmd):
    note("[PC] " + (cmd if isinstance(cmd, str) else shlex.join(map(str, cmd))))


def run(cmd, quiet=False):
    """Print a command, then run it (not in a dry run)"""
    if not quiet:
        show(cmd)
    if DRY:
        return 0
    cmd = [sys.executable if c == "python3" else str(c) for c in cmd]
    return subprocess.run(cmd, cwd=G2K).returncode


def need(good, text):
    """An input that has to be right; a dry run only mentions it"""
    if not good:
        if not DRY:
            die(text)
        note("  (not ready yet: " + text + ")")
    return good


def confirm(device, lines):
    """The only way past this is a person typing the model name at a terminal."""
    note("\n" + "\n".join(lines))
    if DRY:
        note(f"\n(dry run: here it waits for {device.upper()} to be typed)")
        return
    try:
        with open("/dev/tty", "r+b", buffering=0) as tty:
            tty.write(f"\nType {device.upper()} to continue, anything else to stop without changes: ".encode())
            answer = tty.readline().decode(errors="replace").strip()
    except OSError:
        die("this question needs a terminal. Nothing was changed")
    if answer != device.upper():
        die("stopped. Nothing was changed")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------- KEDL

def kedl(*args):
    """A KEDL tool, as root: a normal user may not open the USB device."""
    need((G2K / "tools/kedl/kedl.py").is_file(), "tools/kedl is missing: run 'make kedl' first")
    paths = [rel(a) if isinstance(a, Path) else a for a in args]
    return run(([] if os.geteuid() == 0 else ["sudo"]) + ["python3", *paths])


def wait_kedl(what):
    note("\n" + what)
    if DRY:
        return
    print("Put the phone into KEDL mode (devices/msm8909/LK2ND.md, step 2), connect USB, then press Enter: ",
          end="", flush=True)
    try:
        input()
    except EOFError:
        die("this needs a terminal")


def own(path):
    if os.geteuid() != 0 and run(["sudo", "chown", "-R", f"{os.getuid()}:{os.getgid()}", rel(path)]):
        die(f"cannot take over the files in {path}")


def model_of(backup):
    """The model that the saved Android names"""
    pat = re.compile(rb"ro\.product\.model=([A-Za-z0-9]+)")
    tail = b""
    with open(backup / "parts/system.img", "rb") as f:
        while chunk := f.read(1 << 22):
            m = pat.search(tail + chunk + (b"" if len(chunk) == 1 << 22 else b"\n"))
            if m and m.end() < len(tail) + len(chunk):
                return m[1].decode().lower()
            tail = chunk[-64:]
    return None


def check_backup(backup, device):
    if not (backup / "OK").is_file():
        die(f"{backup} is not a checked backup: run the backup step first")
    want = (backup / "OK").read_text().split()
    if want[2:] == ["installed"]:
        die(f"{backup} was made after garaho2k was installed: it does not hold the stock boot")
    if len(want) != 2 or want[0] != device:
        die(f"{backup} is not a backup of a {device.upper()}")
    if sha256(backup / "parts/boot.img") != want[1]:
        die(f"{backup}/parts/boot.img has changed since the backup")


def judge_verify(rows):
    """verify.txt's rows: only SBL1's log, which every start changes, may differ."""
    bad = [r.split()[1] for r in rows if r.strip() and not r.rstrip().endswith(" OK")]
    return [b for b in bad if b != "bootwork"]


def backup(a):
    d = Path(a.dir).absolute()
    if (d / "OK").exists() and not DRY:
        die(f"{d} already holds a checked backup")
    if d.is_relative_to(G2K):
        die("the backup holds personal data: choose a directory outside the repository")
    image = d / "full_emmc.img"
    show(["mkdir", "-p", "-m", "700", d])
    if not DRY:
        d.mkdir(mode=0o700, parents=True, exist_ok=True)
        d.chmod(0o700)
        have = image.stat().st_size if image.exists() else 0
        free = shutil.disk_usage(d).free
        if free < 2 * EMMC_BYTES - have + (1 << 30):
            die(f"not enough disk space: about 17 GB needed, {free >> 30} GB free")
    else:
        have = 0
    if have < EMMC_BYTES:
        wait_kedl("Read the whole eMMC. This does not write to the phone. It takes about 3 hours.\n"
                  "Do not unplug USB, and keep this computer from going to sleep.")
        if have:
            kedl(TOOLS / "kyf31_resume_dump.py", image)
        else:
            kedl(G2K / "tools/kedl/kedl.py", "dump", "--full", "-o", image)
        own(d)
        have = image.stat().st_size if image.exists() else 0
        if have != EMMC_BYTES and not DRY:
            die(f"stopped at {have} of {EMMC_BYTES} bytes. Put the phone into KEDL mode again and "
                "run the same command: it continues from there")
    wait_kedl("Compare each partition with the checksum the phone computes. This does not write to the phone.")
    kedl(TOOLS / "kyf31_verify_dump.py", image, d / "parts")
    own(d)
    if DRY:
        show(f"grep -v ' OK$' {shlex.quote(str(d / 'parts/verify.txt'))}    # only the heading and bootwork may be left")
        show(f"cd {shlex.quote(str(d))} && sha256sum full_emmc.img > full_emmc.img.sha256")
        show(f"cd {shlex.quote(str(d))} && chmod 400 full_emmc.img parts/*.img")
        return
    report = d / "parts/verify.txt"
    rows = report.read_text().splitlines()[1:] if report.is_file() else []
    bad = judge_verify(rows)
    if len(rows) < 41 or bad:
        die(f"the backup differs from the phone: {' '.join(bad) or 'no result'}. "
            "Starting Android after the reading causes this. Make a new backup in another directory")
    model = model_of(d)
    if model != a.device:
        die(f"the saved Android is of a {(model or 'unknown model').upper()}, not {a.device.upper()}")
    show(f"cd {shlex.quote(str(d))} && sha256sum full_emmc.img > full_emmc.img.sha256 && chmod 400 full_emmc.img parts/*.img")
    (d / "full_emmc.img.sha256").write_text(f"{sha256(image)}  full_emmc.img\n")
    # A phone that already runs garaho2k has lk2nd in boot: good for its data, not as "stock"
    installed = b"lk2nd" in (d / "parts/boot.img").read_bytes()
    (d / "OK").write_text(f"{model} {sha256(d / 'parts/boot.img')}{' installed' if installed else ''}\n")
    for f in [image, *(d / "parts").glob("*.img")]:
        f.chmod(0o400)
    note(f"\nThe backup is complete and checked: {d}\n"
         "Copy it to another disk as well. It holds data of this phone alone (IMEI, calibration, messages): never share it.")
    if installed:
        note("Note: this phone already has garaho2k (lk2nd). write-boot and restore-boot cannot use this backup.")


def check_lk2nd(path, device):
    data = Path(path).read_bytes()
    if not data.startswith(b"ANDROID!") or b"lk2nd" not in data or b"kyocera," + device.encode() not in data:
        die(f"{path} is not an lk2nd for the {device.upper()}")
    # The KYF39's lk2nd also holds the KYF31's device tree; the KYF31's holds only its own.
    if device == "kyf31" and b"kyocera,kyf39" in data:
        die(f"{path} is for the KYF39")


def flash_boot(d, image, expect):
    if kedl(TOOLS / "kyf31_flash_part.py", "boot", Path(image).absolute(), "--expect", Path(expect).absolute(),
            "--device-id", d / "parts/device-id", "--write"):
        die("the writing is not complete. Read the messages above, then devices/msm8909/LK2ND.md: "
            "the troubleshooting table")


def write_boot(a):
    d = Path(a.dir).absolute()
    if not DRY:
        check_backup(d, a.device)
        check_lk2nd(a.lk2nd, a.device)
    confirm(a.device, [
        "This will write to the phone:",
        "  boot: replaced by lk2nd. Android no longer starts (restore-boot puts it back).",
        "Android's data, the modem's areas and all other partitions stay as they are.",
        "Do not unplug USB or the battery until it is done."])
    wait_kedl("Write lk2nd to boot, only if this is the phone of the backup and its boot is the saved one.")
    flash_boot(d, a.lk2nd, d / "parts/boot.img")
    # Another build of the same lk2nd differs: restore-boot needs this very file.
    show(["cp", rel(a.lk2nd), d / WRITTEN])
    if not DRY:
        shutil.copyfile(a.lk2nd, d / WRITTEN)
        note(f"Kept a copy of what was written, {d / WRITTEN}: going back to Android needs it.")


def restore_boot(a):
    d = Path(a.dir).absolute()
    a.lk2nd = a.lk2nd or d / WRITTEN
    if not DRY:
        check_backup(d, a.device)
        if not Path(a.lk2nd).is_file():
            die(f"{a.lk2nd} is missing. Name the lk2nd file that is in the phone's boot now")
        check_lk2nd(a.lk2nd, a.device)
    confirm(a.device, [
        "This will write to the phone:",
        "  boot: replaced by the saved stock one. Android starts again, garaho2k no longer does.",
        "garaho2k's files and data stay (to delete them, run the remove step before this one).",
        "Do not unplug USB or the battery until it is done."])
    wait_kedl("Write the stock boot, only if this is the phone of the backup and its boot is that lk2nd.")
    flash_boot(d, d / "parts/boot.img", a.lk2nd)


# --------------------------------------------------------------- the archive

def archive_needs(path):
    """What the archive lacks and should not have, the KiB and the inodes it takes on ext4"""
    names, kib, inodes, phone_user = set(), 0, 0, False
    with tarfile.open(path) as t:
        for m in t:
            names.add(m.name if m.name.startswith("./") else "./" + m.name)
            if m.islnk():
                continue
            inodes += 1
            kib += (m.size + 4095) // 4096 * 4 if m.isreg() else 4 if m.isdir() else 0
            if m.name.removeprefix("./") == "etc/passwd":
                phone_user = b"\nphone:" in b"\n" + t.extractfile(m).read()
    missing = [n for n in NEEDED if n not in names] + ([] if phone_user else ["kyf31-config (the user \"phone\")"])
    private = sorted(n for n in names if PRIVATE.match(n.removeprefix("./")))
    return missing, private, kib, inodes


# ------------------------------------------------------------- the installer

def mlsh(host, *args, quiet=False):
    cmd = ["python3", "tools/scripts/kyf31_mlsh.py", *(["--host", host] if host != kyf31_mlsh.HOST else []), *map(str, args)]
    return run(cmd, quiet)


def remote(host, cmd, timeout=60):
    return mlsh(host, *(["-t", timeout] if timeout != 60 else []), cmd)


def push(host, local, path):
    if mlsh(host, "--push", rel(local), path):
        die(f"could not send {Path(local).name}")


def plan(*args):
    """Print the commands of a phone.sh step: the script itself does, without running them"""
    env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "FI_DRY": "1",
           # what phone.sh finds by the partitions' names; the same on both models
           "FI_DATA_DEV": "/dev/mmcblk0p18", "FI_CACHE_DEV": "/dev/mmcblk0p17"}
    sys.stdout.flush()
    subprocess.run(["sh", str(G2K / "boot/first-install/phone.sh"), *map(str, args)], env=env, check=True)


def step(host, stage, *args, timeout=60, shown=False):
    """One step of phone.sh, on the phone"""
    if not shown:
        plan(*args)
    return remote(host, shlex.join(["sh", f"{stage}/phone.sh", *map(str, args)]), timeout)


def stage_phone(host):
    """Copy phone.sh into the phone's RAM"""
    if not DRY:
        try:
            socket.create_connection((host, 23), timeout=5).close()
        except OSError:
            die(f"cannot reach {host}. Start the installer image on the phone (fastboot boot boot-install*.img) "
                "and connect USB")
    stage = "/run/fi-stage" if DRY else f"/run/fi-{os.getpid()}"
    if remote(host, f"mkdir -m 700 {stage}"):
        die("cannot create a working directory on the phone")
    script = G2K / "boot/first-install/phone.sh"
    push(host, script, f"{stage}/phone.sh")
    if remote(host, f'echo "{sha256(script)}  {stage}/phone.sh" | sha256sum -c'):
        die("phone.sh arrived damaged")
    return stage


def send_archive(host, tar, result):
    """Connect once the phone listens, then stream the archive"""
    for _ in range(300):
        if result:
            return
        try:
            s = socket.create_connection((host, PORT), timeout=5)
            break
        except OSError:
            time.sleep(0.2)
    else:
        return
    total, sent, shown = tar.stat().st_size, 0, -1
    try:
        s.settimeout(120)
        with s, open(tar, "rb") as f:
            while chunk := f.read(1 << 18):
                s.sendall(chunk)
                sent += len(chunk)
                if sent * 100 // total != shown:
                    shown = sent * 100 // total
                    print(f"\r  sending the rootfs: {shown} %", end="", flush=True)
            s.shutdown(socket.SHUT_WR)
            while s.recv(4096):
                pass
    except OSError as e:
        print(f"\n  the transfer stopped ({e})", file=sys.stderr)
    print()


def payload_model(path):
    with tarfile.open(path) as t:
        names = set(t.getnames())
    for m in ("kyf31", "kyf39"):
        if {f"extlinux/{m}.dtb", "extlinux/extlinux.conf", "extlinux/zImage-dtb",
                "extlinux/initramfs.cpio.gz", "SHA256SUMS"} <= names:
            return m
    return None


def install(a):
    note("== 1. Check the files on this computer")
    tar = Path(a.rootfs or G2K / f"out/phone-rootfs-{a.device}.tar").absolute()
    sums = tar.with_name(tar.name + ".sha256")
    built = need(tar.is_file() and sums.is_file(),
                 f"{rel(tar)} or its .sha256 is missing: the pack stage of scripts/build-all.sh makes them")
    payload = Path(a.payload or G2K / f"boot/out/extlinux-{a.device}.tar.gz").absolute()
    have_payload = need(payload.is_file() and payload_model(payload) == a.device,
                        f"{rel(payload)} is not a boot payload for the {a.device.upper()}: run 'make cache-payload'")
    subdisplay = Path(a.subdisplay or G2K / "out/kyf31-subdisplay").absolute()
    need(subdisplay.is_file(), f"{rel(subdisplay)} is missing: run system/subdisplay/build.sh")
    key = Path(a.key).expanduser().absolute()
    need(key.is_file() and re.match(r"(ssh-|ecdsa-|sk-)\S+ [A-Za-z0-9+/=]+", key.read_text()),
         f"{key} is not an SSH public key ('ssh-keygen -t ed25519' makes one)")
    show(["sha256sum", rel(tar)])
    show(["cat", rel(sums)])
    show(["tar", "-tvf", rel(tar)])
    digest, kib, inodes, cache_kib = "SHA256", 0, 0, 0
    if built:
        note("  (the two sums have to agree; the list may hold no keys or personal settings)")
        digest = sums.read_text().split()[0]
        if sha256(tar) != digest:
            die(f"{rel(tar)} is not the file that was built: run 'ONLY=pack scripts/build-all.sh' again")
        missing, private, kib, inodes = archive_needs(tar)
        if missing:
            die("the rootfs is not complete: " + " ".join(missing))
        if private:
            die("the rootfs holds keys or personal settings. Use a newly built one: " + " ".join(private[:10]))
        note(f"  {kib >> 10} MiB in {inodes} files: good")
    if have_payload:
        cache_kib = payload.stat().st_size // 1024 + 1024

    note("\n== 2. Look at the phone (reads only)")
    stage = stage_phone(a.host)
    try:
        if step(a.host, stage, "check", a.device, kib + MARGIN_KIB, inodes + 2000, cache_kib):
            die("this phone cannot take it; the reason is above. Nothing was written to the phone")

        note("\n== 3. What will run on the phone next")
        plan("receive", digest)
        plan("finish", stage)
        plan("cache", stage)
        confirm(a.device, [
            "This will write to the phone:",
            f"  userdata (mmcblk0p18): add /data/local/trixie ({f'{kib >> 10} MiB' if kib else 'the rootfs'}) and /data/local/kyf31",
            "  cache    (mmcblk0p17): add /cache/extlinux; the next start boots garaho2k",
            "Nothing is formatted. Android's apps and data stay.",
            "Do not unplug USB or the battery until it is done."])

        note("\n== 4. Send and unpack the rootfs")
        # nc does the same; this one shows the progress and stops when the phone does
        show(f"nc -N {a.host} {PORT} < {shlex.quote(rel(tar))}    # as soon as the phone listens")
        done = []
        if not DRY:
            threading.Thread(target=send_archive, args=(a.host, tar, done), daemon=True).start()
        rc = step(a.host, stage, "receive", digest, timeout=3600, shown=True)
        done.append(rc)
        if rc:
            die("the rootfs was not installed. Run the install step again: it deletes the unfinished copy and starts over")

        note("\n== 5. The small files, then /cache (last: until then the phone still waits in lk2nd)")
        note("(SUMS: the sha256sum of the three files before it)")
        with tempfile.TemporaryDirectory() as tmp:
            files = {"authorized_keys": key, "kyf31-subdisplay": subdisplay, "payload.tar.gz": payload}
            listing = Path(tmp) / "SUMS"
            if not DRY:
                listing.write_text("".join(f"{sha256(p)}  {n}\n" for n, p in files.items()))
            for n, p in {**files, "SUMS": listing}.items():
                push(a.host, p, f"{stage}/{n}")
        for name in ("finish", "cache"):
            rc = step(a.host, stage, name, stage, timeout=300, shown=True)
            if rc:
                die(f"stopped in \"{name}\" (exit {rc}). " +
                    ("DO NOT REBOOT the phone: see docs/PHONE-INSTALL.md" if rc == 17
                     else "See the troubleshooting table in docs/PHONE-INSTALL.md"))
    finally:
        remote(a.host, f"rm -rf {stage}")
    if DRY:
        return
    note("\nInstalled. Take the battery out and put it back, then turn the phone on: garaho2k starts.\n"
         "After that, run the setup-ssh step.\n"
         "Note: anyone who connects this phone to a computer over USB controls all of it, without a password.")


def remove(a):
    stage = stage_phone(a.host)
    try:
        if step(a.host, stage, "model", a.device):
            die(f"this phone is not a {a.device.upper()}. Nothing was changed")
        note("\nWhat will run on the phone next:")
        plan("remove")
        confirm(a.device, [
            "This will delete garaho2k from the phone. It cannot be undone.",
            "  userdata: /data/local/trixie and /data/local/kyf31, with garaho2k's photos, videos, notes,",
            "            SMS, contacts and settings",
            "  cache:    the boot files",
            "Android's apps and data stay, and so does lk2nd in boot (restore-boot brings Android back)."])
        rc = step(a.host, stage, "remove", timeout=900, shown=True)
        if rc:
            die("not everything was deleted. " + ("DO NOT REBOOT the phone: see docs/PHONE-INSTALL.md" if rc == 17
                                                  else "Run the remove step again"))
    finally:
        remote(a.host, f"rm -rf {stage}")


def setup_ssh(a):
    d = G2K / "boot/standalone/out"
    known, addr = d / "known_hosts", d / "phone-addr"
    show(f"ssh-keyscan -T 10 {a.host} > {rel(known)}")
    show(f"echo {a.host} > {rel(addr)}")
    if DRY:
        return
    r = subprocess.run(["ssh-keyscan", "-T", "10", a.host], capture_output=True, text=True)
    lines = [l for l in r.stdout.splitlines() if l and not l.startswith("#")]
    if not lines:
        die(f"no SSH at {a.host}. Wait about a minute after garaho2k has started")
    for f in (known, addr):
        if f.exists():
            note(f"(the file from before is now {rel(f)}.old)")
            f.replace(f.with_name(f.name + ".old"))
    known.write_text("\n".join(lines) + "\n")
    addr.write_text(a.host + "\n")
    note("Stored the phone's SSH key. From now on boot/standalone/out/install-cache.sh can update it.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--device", choices=("kyf31", "kyf39"), required=True)
    ap.add_argument("--host", default=kyf31_mlsh.HOST, help=argparse.SUPPRESS)
    ap.add_argument("--dry-run", action="store_true", help="only print the commands; no phone needed")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("backup").add_argument("dir")
    for name in ("write-boot", "restore-boot"):
        p = sub.add_parser(name)
        p.add_argument("dir")
        p.add_argument("lk2nd", nargs="?" if name == "restore-boot" else None)
    p = sub.add_parser("install")
    p.add_argument("--key", default="~/.ssh/id_ed25519.pub")
    p.add_argument("--rootfs")
    p.add_argument("--payload")
    p.add_argument("--subdisplay")
    sub.add_parser("setup-ssh")
    sub.add_parser("remove")
    for p in sub.choices.values():		# also after the step's name
        p.add_argument("--dry-run", action="store_true", default=argparse.SUPPRESS, help="only print the commands")
    a = ap.parse_args()
    global DRY
    DRY = a.dry_run
    {"backup": backup, "write-boot": write_boot, "restore-boot": restore_boot,
     "install": install, "setup-ssh": setup_ssh, "remove": remove}[a.cmd](a)


if __name__ == "__main__":
    main()
