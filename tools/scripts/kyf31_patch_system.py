#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Apply a sector-level patch to the KYF31 system partition over KEDL.

Usage: kyf31_patch_system.py ORIG_IMG NEW_IMG RANGES_JSON [--write] [--revert]
Each sector listed in RANGES_JSON (partition-relative [start, end] pairs) must
read back equal to ORIG_IMG (or NEW_IMG with --revert) before anything is
written. After writing, the sectors are read back and the whole partition is
checked with the device-side 0xA7 dword sum.
"""
import argparse
import json
import sys
from pathlib import Path

KEDL_DIR = Path(__file__).resolve().parents[1] / "kedl"
sys.path.insert(0, str(KEDL_DIR))
from kedl import Qdl  # noqa: E402

PART = "system"
EXPECT_LBA = 290816
EXPECT_SECTORS = 3149824
SECTOR = 512


def dword_sum(path):
    total = 0
    with open(path, "rb") as f:
        while buf := f.read(1 << 24):
            total = (total + sum(memoryview(buf).cast("I"))) & 0xFFFFFFFF
    return total


def sectors(path, nums):
    with open(path, "rb") as f:
        out = {}
        for n in nums:
            f.seek(n * SECTOR)
            out[n] = f.read(SECTOR)
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("orig")
    ap.add_argument("new")
    ap.add_argument("ranges")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--revert", action="store_true")
    args = ap.parse_args()

    src, dst = (args.new, args.orig) if args.revert else (args.orig, args.new)
    nums = [n for s, e in json.load(open(args.ranges)) for n in range(s, e + 1)]
    before, after = sectors(src, nums), sectors(dst, nums)
    want = dword_sum(dst)
    print(f"{len(nums)} sectors {nums}; expected partition sum after: {want:08x}", flush=True)

    qdl = Qdl(0x0482, 0x0A7F)
    if not qdl.connect():
        sys.exit("KEDL handshake failed; nothing written")
    try:
        qdl.read_gpt()
        p = qdl.partitions.get(PART)
        if not p or p["first_lba"] != EXPECT_LBA or p["sectors"] != EXPECT_SECTORS:
            sys.exit(f"unexpected GPT entry for {PART}: {p}; nothing written")
        base = p["first_lba"]
        for n in nums:
            cur = qdl._sahara.vendor_cmd_b9_read_raw(base + n, 1)
            if cur == after[n]:
                print(f"sector {n}: already patched", flush=True)
            elif cur != before[n]:
                sys.exit(f"sector {n}: device content differs from expected; nothing written")
        print("pre-check OK", flush=True)
        if not args.write:
            print("dry run: not writing", flush=True)
            return
        for n in nums:
            if not qdl._sahara.vendor_cmd_ba_write_raw(base + n, after[n]):
                sys.exit(f"write failed at sector {n}")
            if qdl._sahara.vendor_cmd_b9_read_raw(base + n, 1) != after[n]:
                sys.exit(f"read-back mismatch at sector {n}")
            print(f"sector {n}: written and read back OK", flush=True)
        got = qdl.partition_checksum(PART)
        print(f"partition checksum {got:08x} vs expected {want:08x}: "
              f"{'VERIFIED' if got == want else 'MISMATCH'}", flush=True)
        if got != want:
            sys.exit(1)
    finally:
        qdl.disconnect()


if __name__ == "__main__":
    main()
