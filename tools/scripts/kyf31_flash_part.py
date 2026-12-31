#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Flash an image to the KYF31 boot or recovery partition over KEDL, with checks.

Usage: kyf31_flash_part.py PART IMAGE [--expect CURRENT.img] [--device-id FILE] [--write]

  PART            boot or recovery (nothing else is allowed)
  IMAGE           what to write; padded with zeros to the partition size
  --expect FILE   refuse to write unless the partition currently holds FILE
                  (compared by the device-side 0xA7 dword sum, zero-padded)
  --device-id F   refuse unless this is the phone that kyf31_verify_dump.py wrote F for
  --write         without it, only connect and run the checks

After writing, the partition is checked with the same device-side sum.
"""
import argparse
import hashlib
import os
import sys
from pathlib import Path

_SCRIPT_DIR = Path(__file__).resolve().parent
KEDL_DIR = Path(
    os.environ.get("KEDL_DIR")
    or (_SCRIPT_DIR.parent / "kedl" if (_SCRIPT_DIR.parent / "kedl").is_dir() else _SCRIPT_DIR.parents[2] / "tools" / "kedl")
)
sys.path.insert(0, str(KEDL_DIR))
from kedl import Qdl  # noqa: E402

# GPT of this handset (dump/info.txt); a mismatch means the wrong device or table.
PARTS = {
    "boot":     (151552, 32768),
    "recovery": (184320, 32768),
}


def padded_sum(path, size):
    data = Path(path).read_bytes()
    if len(data) > size:
        sys.exit(f"{path} is larger than the partition ({len(data)} > {size})")
    return data.ljust(size, b"\0"), sum(memoryview(data.ljust(size, b"\0")).cast("I")) & 0xFFFFFFFF


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("part", choices=sorted(PARTS))
    ap.add_argument("image")
    ap.add_argument("--expect")
    ap.add_argument("--device-id")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()

    device_id = Path(args.device_id).read_text().strip() if args.device_id else None
    lba, sectors = PARTS[args.part]
    size = sectors * 512
    data, want = padded_sum(args.image, size)
    if not data.startswith(b"ANDROID!"):
        sys.exit("not an Android boot image")
    expect = padded_sum(args.expect, size)[1] if args.expect else None
    print(f"{args.part}: write {args.image} (sum {want:08x})"
          + (f", only if it now holds {args.expect} (sum {expect:08x})" if args.expect else ""),
          flush=True)

    qdl = Qdl(0x0482, 0x0A7F)
    if not qdl.connect():
        sys.exit("KEDL handshake failed; nothing written")
    try:
        if device_id and hashlib.sha256(str(qdl._sahara._serial).encode()).hexdigest() != device_id:
            sys.exit("this is another phone than the backup's; nothing written")
        qdl.read_gpt()
        p = qdl.partitions.get(args.part)
        if not p or p["first_lba"] != lba or p["sectors"] != sectors:
            sys.exit(f"unexpected GPT entry for {args.part}: {p}; nothing written")
        now = qdl.partition_checksum(args.part)
        print(f"{args.part} now: sum {now:08x}", flush=True)
        if now == want:
            print("already holds the image; nothing to do", flush=True)
            return
        if expect is not None and now != expect:
            sys.exit("the partition does not hold the expected image; nothing written")
        if not args.write:
            print("checks passed; dry run, not writing", flush=True)
            return
        if not qdl.write_partition(args.part, data):
            sys.exit("write failed")
        got = qdl.partition_checksum(args.part)
        print(f"{args.part} after: sum {got:08x} vs {want:08x}: "
              f"{'VERIFIED' if got == want else 'MISMATCH'}", flush=True)
        if got != want:
            sys.exit(1)
    finally:
        qdl.disconnect()


if __name__ == "__main__":
    main()
