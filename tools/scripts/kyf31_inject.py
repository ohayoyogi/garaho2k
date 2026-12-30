#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Inject input on the KYF31 (root/TWRP) by writing input_event structs over adb.

Usage:
  kyf31_inject.py swipe X0 Y0 X1 Y1 [STEPS]   touch-sensor stroke (event2, sensor units)
  kyf31_inject.py key CODE 1|0                 keypad key down/up (event1)
"""
import struct
import subprocess
import sys
import tempfile

TOUCH_DEV = "/dev/input/event2"
KEY_DEV = "/dev/input/event1"
EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
BTN_TOUCH, ABS_MT_X, ABS_MT_Y, ABS_MT_TRACKING_ID, ABS_MT_PRESSURE = 0x14A, 0x35, 0x36, 0x39, 0x3A


def ev(t, c, v):
    return struct.pack("<IIHHi", 0, 0, t, c, v)


def syn():
    return ev(EV_SYN, 0, 0)


def write(dev, frames, delay_ms=0):
    """Write each frame (bytes) to dev, sleeping delay_ms between frames on the device."""
    script = []
    for i, frame in enumerate(frames):
        hexs = "".join(f"\\x{b:02x}" for b in frame)
        script.append(f"printf '{hexs}' > {dev}")
        if delay_ms and i + 1 < len(frames):
            script.append(f"usleep {delay_ms * 1000}")
    # Push as a script file: a long stroke exceeds adb's command-line limit
    with tempfile.NamedTemporaryFile("w", suffix=".sh") as f:
        f.write("\n".join(script) + "\n")
        f.flush()
        subprocess.run(["adb", "push", f.name, "/tmp/kyf31_inject.sh"], check=True, capture_output=True)
    subprocess.run(["adb", "shell", "sh /tmp/kyf31_inject.sh"], check=True)


def swipe(x0, y0, x1, y1, steps=12):
    frames = [ev(EV_ABS, ABS_MT_TRACKING_ID, 1) + ev(EV_ABS, ABS_MT_X, x0) + ev(EV_ABS, ABS_MT_Y, y0)
              + ev(EV_ABS, ABS_MT_PRESSURE, 1000) + ev(EV_KEY, BTN_TOUCH, 1) + syn()]
    for i in range(1, steps + 1):
        frames.append(ev(EV_ABS, ABS_MT_X, x0 + (x1 - x0) * i // steps)
                      + ev(EV_ABS, ABS_MT_Y, y0 + (y1 - y0) * i // steps) + syn())
    frames.append(ev(EV_ABS, ABS_MT_TRACKING_ID, -1) + ev(EV_KEY, BTN_TOUCH, 0) + syn())
    write(TOUCH_DEV, frames, delay_ms=20)


def main():
    cmd = sys.argv[1]
    if cmd == "swipe":
        args = [int(a) for a in sys.argv[2:]]
        swipe(*args)
    elif cmd == "key":
        write(KEY_DEV, [ev(EV_KEY, int(sys.argv[2]), int(sys.argv[3])) + syn()])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
