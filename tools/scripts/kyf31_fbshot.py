#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Grab the KYF31 framebuffer over adb (TWRP/root) and save the visible page as PNG.

Usage: kyf31_fbshot.py OUT.png
Assumes RGBX_8888, 480 px wide, stride 1920 and a double-buffered 480x1708
virtual screen; the visible page is chosen from /sys/class/graphics/fb0/pan.
"""
import struct
import subprocess
import sys
import zlib

W, H, STRIDE = 480, 854, 1920


def main():
    out = sys.argv[1]
    pan = subprocess.run(["adb", "shell", "cat /sys/class/graphics/fb0/pan"],
                         capture_output=True, text=True).stdout.strip()
    yoff = int(pan.split(",")[1]) if "," in pan else 0
    raw = subprocess.run(["adb", "exec-out", "cat /dev/graphics/fb0"], capture_output=True).stdout
    page = raw[yoff * STRIDE:(yoff + H) * STRIDE]
    if len(page) < H * STRIDE:
        sys.exit(f"short framebuffer read: {len(raw)} bytes")
    rows = b"".join(
        b"\0" + bytes(b for px in range(W) for b in page[y * STRIDE + px * 4:y * STRIDE + px * 4 + 3])
        for y in range(H))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))
    open(out, "wb").write(png)
    print(f"saved {out} (pan y={yoff})")


if __name__ == "__main__":
    main()
