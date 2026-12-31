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

--device kyf31|kyf39 comes before the step. Every step that writes to the phone first says what it
is going to change and waits for the phone's model name to be typed; there is no option to
skip that. DIR holds the phone's own data (IMEI, calibration, messages): never share it.
"""
import argparse
import hashlib
import os
import re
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


def die(text):
    sys.exit("first-install: " + text)


def confirm(device, lines):
    """The only way past this is a person typing the model name at a terminal."""
    print("\n" + "\n".join(lines), flush=True)
    try:
        with open("/dev/tty", "r+b", buffering=0) as tty:
            tty.write(f"\n続けるなら {device.upper()} と入力してください（ほかの入力なら何もせずに終わります）: ".encode())
            answer = tty.readline().decode(errors="replace").strip()
    except OSError:
        die("確認の入力に端末が必要です。何も変更していません")
    if answer != device.upper():
        die("中止しました。何も変更していません")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------- KEDL

def kedl(*args):
    """A KEDL tool, as root: a normal user may not open the USB device."""
    if not (G2K / "tools/kedl/kedl.py").is_file():
        die("tools/kedl がありません。scripts/fetch-pinned.sh kedl tools/kedl を実行してください")
    cmd = [] if os.geteuid() == 0 else ["sudo"]
    cmd += ["env", f"KEDL_DIR={G2K / 'tools/kedl'}", sys.executable, *map(str, args)]
    return subprocess.run(cmd).returncode


def wait_kedl(what):
    print(f"\n{what}\n携帯を書き込みモードにして USB でつなぎ、Enter を押してください（入り方は docs/PHONE-INSTALL.md）。")
    try:
        input()
    except EOFError:
        die("端末から実行してください")


def own(path):
    if os.geteuid() != 0:
        subprocess.run(["sudo", "chown", "-R", f"{os.getuid()}:{os.getgid()}", str(path)], check=True)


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
        die(f"{backup} は、照合まで終わった保存ではありません（backup を先に）")
    want = (backup / "OK").read_text().split()
    if want[2:] == ["installed"]:
        die(f"{backup} は、garaho2k を入れたあとの保存です。元の Android の boot が入っていないので、ここでは使えません")
    if len(want) != 2 or want[0] != device:
        die(f"{backup} は {device.upper()} の保存ではありません")
    if sha256(backup / "parts/boot.img") != want[1]:
        die(f"{backup}/parts/boot.img が、保存したときと違います")


def judge_verify(rows):
    """verify.txt's rows: only SBL1's log, which every start changes, may differ."""
    bad = [r.split()[1] for r in rows if r.strip() and not r.rstrip().endswith(" OK")]
    return [b for b in bad if b != "bootwork"]


def backup(a):
    d = Path(a.dir).absolute()
    if (d / "OK").exists():
        die(f"{d} には、照合済みの保存がもうあります")
    if d.is_relative_to(G2K):
        die("個人の情報が入るので、リポジトリの外を指定してください")
    d.mkdir(mode=0o700, parents=True, exist_ok=True)
    d.chmod(0o700)
    image = d / "full_emmc.img"
    have = image.stat().st_size if image.exists() else 0
    free = shutil.disk_usage(d).free
    if free < 2 * EMMC_BYTES - have + (1 << 30):
        die(f"空き容量が足りません（約 17 GB 必要、空き {free >> 30} GB）")
    if have < EMMC_BYTES:
        wait_kedl("携帯の中身をすべて読み出します。携帯には書き込みません。3 時間ほどかかります。\n"
                  "途中で USB を抜いたり、PC をスリープさせたりしないでください。")
        if have:
            kedl(TOOLS / "kyf31_resume_dump.py", image)
        else:
            kedl(G2K / "tools/kedl/kedl.py", "dump", "--full", "-o", image)
        own(d)
        have = image.stat().st_size if image.exists() else 0
        if have != EMMC_BYTES:
            die(f"途中で止まりました（{have} / {EMMC_BYTES} バイト）。携帯を書き込みモードに入れ直し、"
                "同じコマンドをもう一度実行すると続きから読みます")
    wait_kedl("読み出した内容を、携帯の側で計算した値と比べます。携帯には書き込みません。")
    kedl(TOOLS / "kyf31_verify_dump.py", image, d / "parts")
    own(d)
    report = d / "parts/verify.txt"
    rows = report.read_text().splitlines()[1:] if report.is_file() else []
    bad = judge_verify(rows)
    if len(rows) < 41 or bad:
        die(f"照合で違いが見つかりました: {' '.join(bad) or '結果なし'}。"
            "読み出したあとに Android を起動すると違いが出ます。別の場所へ backup をやり直してください")
    model = model_of(d)
    if model != a.device:
        die(f"保存した Android の機種は {(model or '不明').upper()} です（--device {a.device}）")
    (d / "full_emmc.img.sha256").write_text(f"{sha256(image)}  full_emmc.img\n")
    # A phone that already runs garaho2k has lk2nd in boot: good for its data, not as "stock"
    installed = b"lk2nd" in (d / "parts/boot.img").read_bytes()
    (d / "OK").write_text(f"{model} {sha256(d / 'parts/boot.img')}{' installed' if installed else ''}\n")
    for f in [image, *(d / "parts").glob("*.img")]:
        f.chmod(0o400)
    print(f"\n保存と照合が終わりました: {d}\n別のディスクにも写しを取ってください。端末固有の情報が入っているので、人に渡さないでください。")
    if installed:
        print("注意: この携帯には garaho2k（lk2nd）が入っています。write-boot と restore-boot には使えません。")


def check_lk2nd(path, device):
    data = Path(path).read_bytes()
    if not data.startswith(b"ANDROID!") or b"lk2nd" not in data or b"kyocera," + device.encode() not in data:
        die(f"{path} は {device.upper()} 用の lk2nd ではありません")
    # The KYF39's lk2nd also holds the KYF31's device tree; the KYF31's holds only its own.
    if device == "kyf31" and b"kyocera,kyf39" in data:
        die(f"{path} は KYF39 用です")


def write_boot(a):
    d = Path(a.dir).absolute()
    check_backup(d, a.device)
    check_lk2nd(a.lk2nd, a.device)
    confirm(a.device, [
        "boot パーティションを lk2nd に書き換えます。",
        "  変わるもの: 電源を入れても、元の Android は起動しなくなります（restore-boot で戻せます）。",
        "  変わらないもの: Android のデータ、モデムの領域、そのほかのパーティション。",
        "  書き終わるまで、USB と電池を外さないでください。"])
    wait_kedl("boot を書き換えます。携帯の boot が保存したものと同じで、同じ携帯のときだけ書きます。")
    if kedl(TOOLS / "kyf31_flash_part.py", "boot", Path(a.lk2nd).absolute(), "--expect", d / "parts/boot.img",
            "--device-id", d / "parts/device-id", "--write"):
        die("書き込みは完了していません。上の表示を確認してください（docs の「うまくいかないとき」）")
    # Another build of the same lk2nd differs: restore-boot needs this very file.
    shutil.copyfile(a.lk2nd, d / WRITTEN)
    print(f"書き込んだ lk2nd の写しを {d / WRITTEN} に残しました。Android に戻すときに使います。")


def restore_boot(a):
    d = Path(a.dir).absolute()
    check_backup(d, a.device)
    a.lk2nd = a.lk2nd or d / WRITTEN
    if not Path(a.lk2nd).is_file():
        die(f"{a.lk2nd} がありません。いま boot に入っている lk2nd のファイルを指定してください")
    check_lk2nd(a.lk2nd, a.device)
    confirm(a.device, [
        "boot パーティションを、保存しておいた元の Android のものに戻します。",
        "  変わるもの: 電源を入れると Android が起動します。garaho2k は起動しなくなります。",
        "  変わらないもの: garaho2k のファイルとデータ（消すなら、この前に remove を実行します）。"])
    wait_kedl("boot を戻します。携帯の boot が指定した lk2nd で、保存したときと同じ携帯のときだけ書きます。")
    if kedl(TOOLS / "kyf31_flash_part.py", "boot", d / "parts/boot.img", "--expect", Path(a.lk2nd).absolute(),
            "--device-id", d / "parts/device-id", "--write"):
        die("書き込みは完了していません。上の表示を確認してください（docs の「うまくいかないとき」）")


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
    missing = [n for n in NEEDED if n not in names] + ([] if phone_user else ["kyf31-config（phone ユーザー）"])
    private = sorted(n for n in names if PRIVATE.match(n.removeprefix("./")))
    return missing, private, kib, inodes


# ------------------------------------------------------------- the installer

def remote(host, cmd, timeout=60):
    return subprocess.run([sys.executable, str(TOOLS / "kyf31_mlsh.py"), "--host", host, "-t", str(timeout), cmd]).returncode


def push(host, local, path):
    if subprocess.run([sys.executable, str(TOOLS / "kyf31_mlsh.py"), "--host", host, "--push",
                       str(local), path]).returncode:
        die(f"{Path(local).name} を送れませんでした")


def stage_phone(host):
    try:
        socket.create_connection((host, 23), timeout=5).close()
    except OSError:
        die(f"{host} につながりません。携帯でインストール用のイメージを起動し、USB でつないでください")
    stage = f"/run/fi-{os.getpid()}"
    if remote(host, f"mkdir -m 700 {stage}"):
        die("携帯の上に作業用の場所を作れません")
    script = G2K / "boot/first-install/phone.sh"
    push(host, script, f"{stage}/phone.sh")
    if remote(host, f"echo '{sha256(script)}  {stage}/phone.sh' | sha256sum -c"):
        die("phone.sh が正しく届きませんでした")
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
                    print(f"\r  rootfs を送っています: {shown} %", end="", flush=True)
            s.shutdown(socket.SHUT_WR)
            while s.recv(4096):
                pass
    except OSError as e:
        print(f"\n  転送が止まりました（{e}）", file=sys.stderr)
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
    tar = Path(a.rootfs or G2K / f"out/phone-rootfs-{a.device}.tar")
    sums = tar.with_name(tar.name + ".sha256")
    if not tar.is_file() or not sums.is_file():
        die(f"{tar} か、その .sha256 がありません（scripts/build-all.sh の pack 段で作ります）")
    digest = sums.read_text().split()[0]
    payload = Path(a.payload or G2K / f"boot/out/extlinux-{a.device}.tar.gz")
    if not payload.is_file() or payload_model(payload) != a.device:
        die(f"{payload} は {a.device.upper()} の起動用の一式ではありません（make cache-payload を先に）")
    subdisplay = Path(a.subdisplay or G2K / "out/kyf31-subdisplay")
    if not subdisplay.is_file():
        die(f"{subdisplay} がありません（system/subdisplay/build.sh を先に）")
    key = Path(a.key).expanduser()
    if not key.is_file() or not re.match(r"(ssh-|ecdsa-|sk-)\S+ [A-Za-z0-9+/=]+", key.read_text()):
        die(f"{key} は SSH の公開鍵ではありません（ssh-keygen -t ed25519 で作れます）")
    print("rootfs を調べています…", flush=True)
    if sha256(tar) != digest:
        die(f"{tar} が作ったときと違います（ONLY=pack scripts/build-all.sh で作り直してください）")
    missing, private, kib, inodes = archive_needs(tar)
    if missing:
        die("rootfs が完成していません: " + " ".join(missing))
    if private:
        die("rootfs に、鍵や個人の設定が入っています。新しく作ったものを使ってください: " + " ".join(private[:10]))
    need = kib + MARGIN_KIB
    cache_kib = payload.stat().st_size // 1024 + 1024

    stage = stage_phone(a.host)
    script = f"sh {stage}/phone.sh"
    try:
        if remote(a.host, f"{script} check {a.device} {need} {inodes + 2000} {cache_kib}"):
            die("この携帯には入れられません。携帯には何も書いていません（理由は上の表示）")
        confirm(a.device, [
            "ここから携帯に書き込みます。",
            f"  userdata: /data/local/trixie（約 {kib >> 10} MiB）と /data/local/kyf31 を追加します。",
            "  cache:    /cache/extlinux を追加します。次から電源を入れると garaho2k が起動します。",
            "  Android のアプリやデータは消しません。初期化もしません。",
            "  終わるまで、USB と電池を外さないでください。"])
        done = []
        t = threading.Thread(target=send_archive, args=(a.host, tar, done), daemon=True)
        t.start()
        rc = remote(a.host, f"{script} receive {digest}", 3600)
        done.append(rc)
        t.join(5)
        if rc:
            die("rootfs を入れられませんでした。もう一度 install を実行すると、途中のものを消してやり直します")
        with tempfile.TemporaryDirectory() as tmp:
            files = {"authorized_keys": key, "kyf31-subdisplay": subdisplay, "payload.tar.gz": payload}
            sums = Path(tmp) / "SUMS"
            sums.write_text("".join(f"{sha256(p)}  {n}\n" for n, p in files.items()))
            for n, p in {**files, "SUMS": sums}.items():
                push(a.host, p, f"{stage}/{n}")
        # /cache comes last: until then the phone still waits in lk2nd
        for step in ("finish", "cache"):
            rc = remote(a.host, f"{script} {step} {stage}", 300)
            if rc:
                die(f"{step} で止まりました（終了値 {rc}）。" +
                    ("再起動しないでください" if rc == 17 else "docs の「うまくいかないとき」を見てください"))
    finally:
        remote(a.host, f"rm -rf {stage}")
    print("\n入れ終わりました。携帯の電源を入れ直すと garaho2k が起動します。そのあと setup-ssh を実行してください。\n"
          "注意: この携帯を USB で PC につなげる人は、パスワード無しで中身を全部操作できます。")


def remove(a):
    stage = stage_phone(a.host)
    try:
        if remote(a.host, f"tr '\\000' '\\n' < ${{FI_COMPATIBLE:-/proc/device-tree/compatible}} | grep -qx kyocera,{a.device}"):
            die(f"この携帯は {a.device.upper()} ではありません。何も変更していません")
        confirm(a.device, [
            "garaho2k を携帯から消します。元に戻せません。",
            "  消えるもの: garaho2k の中の写真、録画、メモ、SMS、連絡先、設定（/data/local/trixie、/data/local/kyf31）と、",
            "              /cache の起動ファイル。",
            "  残るもの: Android のアプリとデータ、boot の lk2nd（Android に戻すには restore-boot）。"])
        rc = remote(a.host, f"sh {stage}/phone.sh remove", 900)
        if rc:
            die("消し終わっていません。" + ("再起動しないでください" if rc == 17 else "もう一度 remove を実行してください"))
    finally:
        remote(a.host, f"rm -rf {stage}")


def setup_ssh(a):
    d = G2K / "boot/standalone/out"
    known, addr = d / "known_hosts", d / "phone-addr"
    r = subprocess.run(["ssh-keyscan", "-T", "10", a.host], capture_output=True, text=True)
    lines = [l for l in r.stdout.splitlines() if l and not l.startswith("#")]
    if not lines:
        die(f"{a.host} の SSH につながりません。garaho2k が起動してから 1 分ほど待ってください")
    for f in (known, addr):
        if f.exists():
            f.replace(f.with_name(f.name + ".old"))
    known.write_text("\n".join(lines) + "\n")
    addr.write_text(a.host + "\n")
    print("USB でつないだ携帯の鍵を登録しました。更新は boot/standalone/out/install-cache.sh で行えます。")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--device", choices=("kyf31", "kyf39"), required=True)
    ap.add_argument("--host", default=kyf31_mlsh.HOST, help=argparse.SUPPRESS)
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
    a = ap.parse_args()
    {"backup": backup, "write-boot": write_boot, "restore-boot": restore_boot,
     "install": install, "setup-ssh": setup_ssh, "remove": remove}[a.cmd](a)


if __name__ == "__main__":
    main()
