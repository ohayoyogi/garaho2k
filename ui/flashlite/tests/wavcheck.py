#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0
"""Summarize a signed 16-bit PCM WAV, including silent and audible intervals."""
import argparse
from array import array
from dataclasses import dataclass
from itertools import chain, pairwise
import math
import sys
import wave


@dataclass
class ChannelStats:
    power: int = 0
    last_sample: int = 0
    first_rise: int = 0
    last_rise: int = 0
    rises: int = 0

    def add(self, samples, power, position):
        self.power += power
        pairs = pairwise(chain((self.last_sample,), samples))
        for frame, (previous, current) in enumerate(pairs, position):
            if previous <= 0 < current:
                if self.rises == 0:
                    self.first_rise = frame
                self.last_rise = frame
                self.rises += 1
        self.last_sample = samples[-1]


def report(path, silence_db):
    with wave.open(path, 'rb') as source:
        if source.getsampwidth() != 2:
            raise ValueError('expected a 16-bit PCM WAV')
        rate = source.getframerate()
        channels = source.getnchannels()
        window = max(1, round(rate * 0.010))
        threshold = 32768 * 10 ** (silence_db / 20)
        power = peak = position = 0
        regions = []
        while raw := source.readframes(window):
            if len(raw) % (2 * channels):
                raise ValueError('incomplete PCM frame')
            samples = array('h', raw)
            if sys.byteorder == 'big':
                samples.byteswap()
            channel_samples = [samples[ch::channels] for ch in range(channels)]
            channel_power = [sum(s * s for s in values) for values in channel_samples]
            count = len(samples) // channels
            silent = max(channel_power) <= count * threshold ** 2
            if not regions or silent != (regions[-1][1] is None):
                stats = None if silent else [ChannelStats() for _ in range(channels)]
                regions.append((position, stats))
            if not silent:
                for channel, values, energy in zip(regions[-1][1], channel_samples, channel_power):
                    channel.add(values, energy, position)
            power += sum(channel_power)
            peak = max(peak, max(map(abs, samples)))
            position += count
        if position != source.getnframes():
            raise ValueError('truncated WAV sample data')

    rms = math.sqrt(power / (position * channels)) if position else 0
    print(f'{rate} Hz, {channels} ch, S16, {position / rate:.3f} s ({position} frames)')
    print(f'RMS {rms / 32768:.6f}, peak {peak / 32768:.6f} (relative to full scale)')
    print(f'Silence: <= {silence_db:g} dBFS RMS in all channels, 10 ms windows')
    ends = [start for start, _ in regions[1:]] + [position]
    for (start, stats), end in zip(regions, ends):
        label = 'silence' if stats is None else 'audio'
        if stats is not None:
            channel = max(stats, key=lambda ch: ch.power)
            if channel.rises >= 2:
                hz = (channel.rises - 1) * rate / (channel.last_rise - channel.first_rise)
                label += f', ~{hz:.1f} Hz (positive zero crossings)'
        print(f'{start / rate:.3f}–{end / rate:.3f} s  {label}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav')
    parser.add_argument('--silence-db', type=float, default=-60,
                        help='per-channel RMS threshold in dBFS (default: -60)')
    args = parser.parse_args()
    if not math.isfinite(args.silence_db) or args.silence_db > 0:
        parser.error('--silence-db must be finite and no greater than zero')
    try:
        report(args.wav, args.silence_db)
    except (EOFError, OSError, ValueError, wave.Error) as error:
        parser.exit(1, f'{args.wav}: {error}\n')


if __name__ == '__main__':
    main()
