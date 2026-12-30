#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Screenshot of the KYF31 under mainline Linux (simpledrm fb0) as PNG.

Usage: kyf31_mlshot.py OUT.png
lk2nd hands over an r8g8b8 framebuffer: 24 bpp, little endian, so B G R in memory.
The size and stride are read from sysfs; the pixels come over nc (kyf31_mlsh.py --pull).
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

MLSH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "kyf31_mlsh.py")


def sh(cmd):
    return subprocess.run([MLSH, cmd], capture_output=True, text=True, check=True).stdout.strip()


def main():
    out = sys.argv[1]
    w, h = (int(v) for v in sh("cat /sys/class/graphics/fb0/virtual_size").split(","))
    stride = int(sh("cat /sys/class/graphics/fb0/stride"))
    with tempfile.NamedTemporaryFile() as t:
        subprocess.run([MLSH, "--pull", "/dev/fb0", t.name], check=True)
        raw = open(t.name, "rb").read()
    if len(raw) < h * stride:
        sys.exit(f"short framebuffer read: {len(raw)} bytes, need {h * stride}")
    rows = bytearray()
    for y in range(h):
        line = raw[y * stride:y * stride + w * 3]
        px = bytearray(len(line))
        px[0::3], px[1::3], px[2::3] = line[2::3], line[1::3], line[0::3]
        rows += b"\0" + px

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(bytes(rows), 6))
           + chunk(b"IEND", b""))
    open(out, "wb").write(png)
    print(f"{out}: {w}x{h}")


if __name__ == "__main__":
    main()
