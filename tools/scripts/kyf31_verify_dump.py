#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Split a KYF31 full eMMC dump into partitions and verify each one against the
device using kedl's read-only 0xA7 (dword-sum) checksum.

Usage: kyf31_verify_dump.py FULL_IMG OUT_DIR [--no-device]
Requires the device in KEDL mode (0482:0a7f) unless --no-device is given. OUT_DIR/device-id
tells later which phone the dump is of (a hash of its serial number).
"""
import argparse
import binascii
import hashlib
import struct
import sys
from pathlib import Path

KEDL_DIR = Path(__file__).resolve().parents[1] / "kedl"
SECTOR = 512
CHUNK = 64 * 1024 * 1024


def parse_gpt(f):
    f.seek(SECTOR)
    hdr = f.read(SECTOR)
    if hdr[:8] != b"EFI PART":
        sys.exit("no GPT signature at LBA1 in dump")
    entries_lba, count, size, crc = struct.unpack_from("<QIII", hdr, 72)
    f.seek(entries_lba * SECTOR)
    entries = f.read(count * size)
    if binascii.crc32(entries) & 0xFFFFFFFF != crc:
        sys.exit("GPT entries CRC mismatch in dump")
    parts = []
    for i in range(count):
        ent = entries[i * size:(i + 1) * size]
        if ent == b"\x00" * size:
            continue
        first, last = struct.unpack_from("<QQ", ent, 32)
        name = ent[56:128].decode("utf-16le").rstrip("\x00")
        parts.append((i, name, first, last - first + 1))
    return parts


def extract(f, out_path, first_lba, sectors):
    """Copy the partition out of the dump; return (sha256, dword sum)."""
    sha = hashlib.sha256()
    dsum = 0
    remaining = sectors * SECTOR
    f.seek(first_lba * SECTOR)
    with open(out_path, "wb") as out:
        while remaining:
            buf = f.read(min(CHUNK, remaining))
            if not buf:
                sys.exit(f"dump truncated while reading {out_path.name}")
            out.write(buf)
            sha.update(buf)
            dsum = (dsum + sum(memoryview(buf).cast("I"))) & 0xFFFFFFFF
            remaining -= len(buf)
    return sha.hexdigest(), dsum


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("outdir")
    ap.add_argument("--no-device", action="store_true")
    args = ap.parse_args()

    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    rows = []
    with open(args.image, "rb") as f:
        parts = parse_gpt(f)
        for idx, name, first, sectors in parts:
            sha, dsum = extract(f, outdir / f"{name}.img", first, sectors)
            rows.append([idx, name, first, sectors, sha, dsum, None])
            print(f"extracted {name:<10} sha256={sha[:16]}.. sum={dsum:08x}", flush=True)

    if not args.no_device:
        sys.path.insert(0, str(KEDL_DIR))
        from kedl import Qdl  # noqa: E402
        qdl = Qdl(0x0482, 0x0A7F)
        if not qdl.connect():
            sys.exit("KEDL device not found")
        try:
            (outdir / "device-id").write_text(
                hashlib.sha256(str(qdl._sahara._serial).encode()).hexdigest() + "\n")
            qdl.read_gpt()
            dev = qdl.partitions
            for row in rows:
                p = dev.get(row[1])
                if not p or p["first_lba"] != row[2] or p["sectors"] != row[3]:
                    row[6] = "GPT-MISMATCH"
                    continue
                remote = qdl.partition_checksum(row[1])
                row[6] = "OK" if remote == row[5] else f"NG(dev={remote})"
                print(f"verify {row[1]:<10} {row[6]}", flush=True)
        finally:
            qdl.disconnect()

    with open(outdir / "SHA256SUMS", "w") as s:
        for r in rows:
            s.write(f"{r[4]}  {r[1]}.img\n")
    with open(outdir / "verify.txt", "w") as v:
        v.write(f"{'idx':<4} {'name':<10} {'first_lba':>10} {'sectors':>9} {'dwordsum':>8}  result\n")
        for r in rows:
            v.write(f"{r[0]:<4} {r[1]:<10} {r[2]:>10} {r[3]:>9} {r[5]:08x}  {r[6] or '-'}\n")
    bad = [r[1] for r in rows if r[6] not in ("OK", None)]
    print("ALL OK" if not bad and not args.no_device else f"problems: {bad}")


if __name__ == "__main__":
    main()
