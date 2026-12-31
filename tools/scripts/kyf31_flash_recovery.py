#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Flash an image to the KYF31 recovery partition over KEDL and verify it.

Usage: kyf31_flash_recovery.py IMAGE [--write]
Without --write only connects, checks the GPT target and prints the plan.
Only the recovery partition (expected LBA 184320, 32768 sectors) is touched.
"""
import argparse
import sys
from pathlib import Path

KEDL_DIR = Path(__file__).resolve().parents[1] / "kedl"
sys.path.insert(0, str(KEDL_DIR))
from kedl import Qdl  # noqa: E402

PART = "recovery"
EXPECT_LBA = 184320
EXPECT_SECTORS = 32768
SIZE = EXPECT_SECTORS * 512


def dword_sum(b):
    return sum(memoryview(b).cast("I")) & 0xFFFFFFFF


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()

    img = Path(args.image).read_bytes()
    if not img.startswith(b"ANDROID!") or len(img) > SIZE:
        sys.exit("not an Android boot image or larger than the partition")
    data = img.ljust(SIZE, b"\x00")
    want = dword_sum(data)
    print(f"image {len(img)} B -> padded {len(data)} B, dword sum {want:08x}", flush=True)

    qdl = Qdl(0x0482, 0x0A7F)
    if not qdl.connect():
        sys.exit("KEDL handshake failed; nothing written")
    try:
        qdl.read_gpt()
        p = qdl.partitions.get(PART)
        if not p or p["first_lba"] != EXPECT_LBA or p["sectors"] != EXPECT_SECTORS:
            sys.exit(f"unexpected GPT entry for {PART}: {p}; nothing written")
        print(f"target {PART}: LBA {p['first_lba']} sectors {p['sectors']} OK", flush=True)
        if not args.write:
            print("dry run: not writing", flush=True)
            return
        print("writing...", flush=True)
        if not qdl.write_partition(PART, data):
            sys.exit("write failed")
        got = qdl.partition_checksum(PART)
        print(f"device checksum {got:08x} vs expected {want:08x}: "
              f"{'VERIFIED' if got == want else 'MISMATCH'}", flush=True)
        if got != want:
            sys.exit(1)
    finally:
        qdl.disconnect()


if __name__ == "__main__":
    main()
