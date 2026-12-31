#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write (or clear) the bootloader control block in the KYF31 misc partition
over KEDL so that aboot boots into recovery on the next power-on.

Usage: kyf31_set_bcb.py recovery|clear
Only the first sector of misc (expected LBA 15022080, 2048 sectors) is written.
"""
import sys
from pathlib import Path

KEDL_DIR = Path(__file__).resolve().parents[1] / "kedl"
sys.path.insert(0, str(KEDL_DIR))
from kedl import Qdl  # noqa: E402

PART = "misc"
EXPECT_LBA = 15022080
EXPECT_SECTORS = 2048


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode == "recovery":
        # struct bootloader_message: command[32], status[32], recovery[768]
        sector = b"boot-recovery".ljust(32, b"\0") + b"\0" * 32 + b"recovery\n"
    elif mode == "clear":
        sector = b""
    else:
        sys.exit(__doc__)
    sector = sector.ljust(512, b"\0")
    # Rest of misc is all zeros on this device, so the partition sum equals this sector's.
    want = sum(memoryview(sector).cast("I")) & 0xFFFFFFFF

    qdl = Qdl(0x0482, 0x0A7F)
    if not qdl.connect():
        sys.exit("KEDL handshake failed; nothing written")
    try:
        qdl.read_gpt()
        p = qdl.partitions.get(PART)
        if not p or p["first_lba"] != EXPECT_LBA or p["sectors"] != EXPECT_SECTORS:
            sys.exit(f"unexpected GPT entry for {PART}: {p}; nothing written")
        if not qdl._sahara.vendor_cmd_ba_write_raw(p["first_lba"], sector):
            sys.exit("write failed")
        got = qdl.partition_checksum(PART)
        print(f"misc checksum {got:08x} vs expected {want:08x}: "
              f"{'VERIFIED' if got == want else 'MISMATCH'}", flush=True)
        if got != want:
            sys.exit(1)
    finally:
        qdl.disconnect()


if __name__ == "__main__":
    main()
