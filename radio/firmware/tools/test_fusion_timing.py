#!/usr/bin/env python3
"""Measure variant timings from audio, then feed separately synthesized PCM.

Protocol reference: B-ICAT docs/rewrite/sstv24.md, 74609cde, sections on
Robot 12, B/W 8 and 24, and the AVT header. Also test the nSSTV 7/3/60/30 ms\nRobot 12 variant independently of the default profile. No firmware timing tables,
OnAir code, radio, audio devices or network are used in this test.
"""
import math
from pathlib import Path
import subprocess
import sys

import numpy as np

RATE = 12000
# VIS, internal code, width, lines, line period, sync in ms.
PROFILES = [(0, 19, 160, 120, 100, 7), (2, 21, 160, 120, 67, 7),
            (10, 23, 320, 240, 100, 7), (68, 28, 256, 240, 375, 0)]


def segments(vis, period, sync, bars, repeats, porch):
    for _ in range(repeats):
        yield 1900, 300
        yield 1200, 10
        yield 1900, 300
        yield 1200, 30
        bits = [(vis >> i) & 1 for i in range(7)]
        for bit in bits+[sum(bits) % 2]:
            yield 1100 if bit else 1300, 30
        yield 1200, 30

    def level(v):
        return 1500 + v*800/255

    if vis == 68:
        # 32 words, mark + 101, five count bits MSB first, one's complement.
        for count in range(32):
            yield 1900, 1000/102.4
            word = "101"+format(count, "05b")
            for digit in word+word.translate(str.maketrans("01", "10")):
                yield 2200 if digit == "1" else 1600, 1000/102.4
    for line, pixels in enumerate(bars):
        r, g, b = map(float, pixels[0])
        if vis == 68:
            for channel in (r, g, b):
                yield level(channel), 125
            continue
        yield 1200, sync
        if vis in (2, 10):
            yield level(r), period-sync
        else:
            y = .299*r + .587*g + .114*b
            delta = (b-y)/1.772 if line % 2 else (r-y)/1.402
            if porch:
                yield 1500, 3
            yield level(16 + y*219/255), 60
            if not porch:
                yield 2300 if line % 2 else 1500, 3
            yield level(128 + delta*224/255), 30


def tone(audio):
    # For a sinusoid x[n+1] + x[n-1] = 2 cos(omega) x[n].
    a = audio.astype(float)
    c = ((a[2:]+a[:-2])*a[1:-1]).sum() / (2*np.square(a[1:-1]).sum())
    return RATE*math.acos(c)/(2*math.pi)


def check(program, vis, code, w, h, period, sync, repeats=1, porch=False):
    palette = np.array([[228, 32, 54], [44, 225, 75], [14, 54, 242],
                        [34, 178, 212], [215, 72, 179], [210, 192, 34]], dtype=np.uint8)
    if vis in (2, 10):
        palette[:] = np.arange(25, 241, 40)[:, None]
    bars = np.tile(palette.repeat(h//6, 0)[:, None, :], (1, w, 1))
    action = "txp" if porch else "tx3" if repeats == 3 else "tx"
    tx = subprocess.check_output([program, action, str(code)], input=bars.tobytes())
    audio = np.frombuffer(tx, dtype="<i2")
    reference = np.empty(len(audio), dtype=float)
    start, ms, error, count = 0, 0., 0., 0
    for expected, duration in segments(vis, period, sync, bars, repeats, porch):
        ms += duration
        end = round(RATE*ms/1000)
        trim = max(4, int((end-start)*.14))
        measured = tone(audio[start+trim:end-trim])
        error = max(error, abs(measured-expected))
        if abs(measured-expected) >= 5:
            raise ValueError(f"VIS {vis} at {ms} ms: {measured} Hz vs {expected} Hz")
        reference[start:end] = expected
        start = end
        count += 1
    if abs(start-len(audio)) > 1:
        raise ValueError(f"unexpected length for VIS {vis}")
    # Deliberately use a different starting phase and an independent time base.
    freq = reference[:start]
    wave = np.sin(np.cumsum(freq*(2*np.pi/RATE))+.73)
    samples = np.pad(np.rint(wave*16500).astype("<i2"), (3000, 4800))
    rx = subprocess.check_output([program, "rx", str(code)], input=samples.tobytes())
    pixels = np.frombuffer(rx, dtype=np.uint8).reshape((h, w, 3))
    # Edges include filter transitions. Check the centre half of every row.
    diff = np.abs(pixels.astype(float)-bars)[:, w//4:3*w//4].mean(axis=1)
    if diff.max() > 8:
        raise ValueError(f"VIS {vis}: worst central row/component error {diff.max()}")
    print(f"VIS {vis:2} x{repeats} {'porch' if porch else '     '} {count:4} tone intervals, {ms:.1f} ms, "
          f"max error {error:.3f} Hz, RX max row/channel error {diff.max():.2f}", flush=True)


if __name__ == "__main__":
    for profile in PROFILES:
        check(Path(sys.argv[1]).resolve(), *profile)
    check(Path(sys.argv[1]).resolve(), *PROFILES[-1], repeats=3)
    check(Path(sys.argv[1]).resolve(), *PROFILES[0], porch=True)
