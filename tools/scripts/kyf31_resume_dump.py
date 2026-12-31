#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Resume a kedl full eMMC dump: re-read an overlap before the end of the
existing file, check it matches, then append the remaining sectors.

Usage: kyf31_resume_dump.py FULL_IMG
Read-only on the device (Sahara hello/serial, 0xB9 raw reads, final reset).
"""
import sys
import time
from pathlib import Path

KEDL_DIR = Path(__file__).resolve().parents[1] / "kedl"
sys.path.insert(0, str(KEDL_DIR))
from kedl import Qdl  # noqa: E402

SECTOR = 512
CHUNK = 256
OVERLAP = 1024


def read_chunk(qdl, lba, n):
    for attempt in range(3):
        data = qdl._sahara.vendor_cmd_b9_read_raw(lba, n)
        if data is not None and len(data) == n * SECTOR:
            return data
        print(f"\nretry {attempt + 1} at LBA {lba}", flush=True)
        time.sleep(1)
    sys.exit(f"read failed at LBA {lba}")


def main():
    path = Path(sys.argv[1])
    have = path.stat().st_size // SECTOR
    qdl = Qdl(0x0482, 0x0A7F)
    if not qdl.connect():
        sys.exit("KEDL device not found or handshake failed")
    try:
        total = qdl.read_gpt()
        start = max(0, have - OVERLAP)
        with open(path, "r+b") as f:
            f.seek(start * SECTOR)
            for lba in range(start, have, CHUNK):
                n = min(CHUNK, have - lba)
                if read_chunk(qdl, lba, n) != f.read(n * SECTOR):
                    sys.exit(f"overlap mismatch at LBA {lba}; not appending")
            print(f"overlap {start}-{have} OK, resuming at {have}/{total}", flush=True)
            f.seek(have * SECTOR)
            f.truncate()
            lba = have
            while lba < total:
                n = min(CHUNK, total - lba)
                f.write(read_chunk(qdl, lba, n))
                lba += n
                if lba % (CHUNK * 400) == 0 or lba == total:
                    print(f"Progress: {lba * 100 / total:.2f}% ({lba}/{total})", flush=True)
        print("DONE", flush=True)
    finally:
        qdl.disconnect()


if __name__ == "__main__":
    main()
