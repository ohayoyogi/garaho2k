#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a short PCM alarm without external audio-generation dependencies."""
import math
import struct
import sys
import wave

with wave.open(sys.argv[1], 'wb') as output:
    output.setparams((1, 2, 16000, 0, 'NONE', 'not compressed'))
    frames = []
    for i in range(32000):
        phase = i % 8000
        envelope = min(1, phase / 160, max(0, (5600 - phase) / 160))
        sample = int(14000 * envelope * math.sin(2 * math.pi * 880 * i / 16000))
        frames.append(struct.pack('<h', sample))
    output.writeframes(b''.join(frames))
