#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate original Flash Lite sound probes using the Python standard library."""
import binascii
import math
from pathlib import Path
import struct
import sys

from swfgen.avm1 import Assembler
from swfgen.core import U16, U32, click_button, movie, place, shape, sprite, tag


# SoundFormat 3 (little-endian PCM), SoundRate 1 (11025 Hz), 16-bit mono.
PCM_FLAGS = 0x36
RATE = 11025
FPS = 15


def pcm(frequency, first, count):
    samples = [round(8192 * math.sin(math.tau * frequency * i / RATE))
               for i in range(first, first + count)]
    return struct.pack(f'<{count}h', *samples)


def define_sound(ident, flags, sample_count, data):
    return tag(14, U16(ident) + bytes([flags]) + U32(sample_count) + data)


def start_sound(ident):
    return tag(15, U16(ident) + b'\0')  # Sync Event, one play.


def action(assembler):
    return tag(12, assembler.assemble())


def event_movie():
    count = RATE // 2
    sound = define_sound(1, PCM_FLAGS, count, pcm(440, 0, count))
    stop = action(Assembler().op('stop'))
    # A jump to the current frame skips its sounds. Go through the silent frame
    # on every key press so even successive presses can fire StartSound.
    keys = Assembler().set_target('effect').op('goto_frame', U16(0)).op('goto_frame', U16(1))
    key_actions = keys.assemble()
    conditions = [(ord(key) << 9, key_actions) for key in '0123456789']
    return movie(4, FPS, 1, [
        sound,
        sprite(2, [stop, tag(1), start_sound(1), tag(1)], frames=2),
        shape(3, 32, (90, 150, 230, 255)),
        click_button(4, 3, conditions),
        place(2, 1, name='effect'),
        place(4, 2, 104, 144),
        start_sound(1),
        stop,
        tag(1),
    ])


def stream_movie():
    block_samples = RATE // FPS
    frames = FPS * 3
    tags = [tag(18, bytes([PCM_FLAGS & 0x0f, PCM_FLAGS]) + U16(block_samples))]
    for frame in range(frames):
        tags.extend((tag(19, pcm(880, frame * block_samples, block_samples)), tag(1)))
    # Leave one silent frame at the end and stop there instead of looping.
    tags.extend((action(Assembler().op('stop')), tag(1)))
    return movie(4, FPS, frames + 1, tags)


def object_movie():
    count = RATE // 2
    sound = define_sound(1, PCM_FLAGS, count, pcm(440, 0, count))
    export = tag(56, U16(1) + U16(1) + b'tone\0')
    code = Assembler().push('probe', 0, 'Sound').op('new_object').op('set_variable')
    for method, args in [('attachSound', ('tone',)), ('setVolume', (50,)), ('start', ())]:
        code.push(*args, len(args), 'probe').op('get_variable').push(method).op('call_method').op('pop')
    return movie(6, FPS, 1, [sound, export, action(code.op('stop')), tag(1)])


def midi_melody():
    # SMF 0, 96 ticks/quarter, 500000 us/quarter. Four quarter-note slots,
    # each with a note held for 72 ticks followed by a 24-tick rest.
    track = bytearray(b'\x00\xff\x51\x03\x07\xa1\x20\x00\xc0\x00')
    delay = 0
    for note in (60, 64, 67, 72):
        track.extend((delay, 0x90, note, 100, 72, 0x80, note, 0))
        delay = 24
    track.extend((delay, 0xff, 0x2f, 0))
    return (b'MThd' + struct.pack('>IHHH', 6, 0, 1, 96)
            + b'MTrk' + struct.pack('>I', len(track)) + track)


def smaf_melody():
    def chunk(name, data):
        return name + struct.pack('>I', len(data)) + data

    # Handy Phone Standard, channel 0, 20 ms duration and gate units.
    # Note bytes encode G4, E4, D4, C4. Each lasts 15 units in a 25-unit slot.
    sequence = bytes([0, 0x27, 15, 25, 0x24, 15, 25, 0x22, 15, 25, 0x1c, 15])
    sequence += b'\x19\xff\x00' + bytes(4)  # Rest via NOP, then End of Sequence.
    contents = chunk(b'CNTI', bytes([0, 1, 1, 0, 0]))
    track = chunk(b'MTR\x00', bytes([0, 0, 0x11, 0x11, 0, 0]) + chunk(b'Mtsq', sequence))
    header = b'MMMD' + struct.pack('>I', len(contents) + len(track) + 2) + contents + track
    return header + struct.pack('>H', binascii.crc_hqx(header, 0xffff) ^ 0xffff)


def device_movie():
    # Compression 15 is the experimental encoding used by patch 0006 and
    # make_corpus.device_sounds; the lower nibble and sample count match that probe.
    tags = [define_sound(1, 0xf2, 0, midi_melody()),
            define_sound(2, 0xf2, 0, smaf_melody()), start_sound(1), tag(1)]
    tags.extend(tag(1) for _ in range(FPS * 2 - 1))
    tags.extend((start_sound(2), action(Assembler().op('stop')), tag(1)))
    return movie(4, FPS, FPS * 2 + 1, tags)


def main(out):
    directory = Path(out)
    directory.mkdir(parents=True, exist_ok=True)
    for name, generate in [('event', event_movie), ('stream', stream_movie),
                           ('object', object_movie), ('device', device_movie)]:
        (directory / f'snd_{name}.swf').write_bytes(generate())


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('Usage: make_sound_corpus.py OUTDIR')
    main(sys.argv[1])
