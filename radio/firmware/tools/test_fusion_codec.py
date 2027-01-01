#!/usr/bin/env python3
"""Check all profiles through the real Q15 TX and allocator-based RX.
Requires numpy. Optional --reference uses PyPI sstv 0.2.0 and PySSTV 0.5.10
as black boxes. Neither package is linked to or shipped on the radio.
No physical audio device, transceiver or network connection is used.
"""
import argparse
import csv
from pathlib import Path
import re
import subprocess
import sys
import wave

import numpy as np

TABLE = Path(__file__).resolve().parents[1] / "src/app/sstv_profiles.inc"
RATE = 12000
# Independent profile identifiers and VIS codes (Dayton/OK2MNM conventions).
VIS = [44, 40, 60, 56, 76, 8, 12, 99, 95, 96, 36, 32, 52, 48, 55, 93, 98, 97,
       0, 4, 2, 6, 10, 94, 113, 114, 115, 68]
REF = {1: "MARTIN_1", 2: "MARTIN_2", 3: "SCOTTIE_1", 4: "SCOTTIE_2", 5: "SCOTTIE_DX",
       6: "ROBOT_36", 7: "ROBOT_72", 8: "PD_90", 9: "PD_120", 10: "PD_180",
       15: "WRASSE_SC2_180", 16: "PD_50", 17: "PD_160", 18: "PD_240", 24: "PD_290",
       25: "PASOKON_P3", 26: "PASOKON_P5", 27: "PASOKON_P7"}


def profiles():
    seen = set()
    for line in TABLE.read_text().splitlines():
        if line.strip().startswith("{"):
            code, _, w, h, vis, ms = map(int, re.findall(r"\d+", line.split('"')[0]))
            assert 1 <= code <= 28 and code not in seen and vis == VIS[code-1]
            seen.add(code)
            yield code, line.split('"')[1], w, h, vis, ms
    assert seen == set(range(1, 29))


def pattern(w, h, mono):
    y, x = np.indices((h, w))
    u, v = x / (w-1), y / (h-1)
    r = 28 + 193*u
    g = 21 + 209*v
    b = 115 + 84*np.cos(u*11) * np.sin(v*7)
    field = np.stack((r, g, b), axis=2)
    if mono:
        field = np.repeat(field.mean(axis=2, keepdims=True), 3, axis=2)
    # A row of grey steps and a contrasting disk reveal missing lines,
    # horizontal displacement and component order errors in a visual check.
    field[v < .12] = ((x * 8 // w)*32+12)[v < .12, None]
    field[(u-.37)**2 + (v-.48)**2 < .009] = 234
    return np.ascontiguousarray(field.round().astype(np.uint8))


def score(a, b):
    delta = a.astype(float) - np.asarray(b, dtype=float)
    return float(10*np.log10(255**2/max(1e-8, np.mean(delta*delta))))


def read_vis(samples):
    # There is no dependency on the decoder's VIS lookup here.
    peaks = []
    for i in range(10):
        offset = 610 * 12 + i * 360
        block = samples[offset:offset+360]
        power = np.square(np.abs(np.fft.rfft(block)))  # exactly 30 ms
        peaks.append(int(power.argmax()))
    assert peaks[0] == peaks[9] == 36 and all(v in (33, 39) for v in peaks[1:9]), peaks
    bits = [int(v == 33) for v in peaks[1:9]]
    assert sum(bits) % 2 == 0
    return sum(bit << i for i, bit in enumerate(bits[:7]))


def pad(audio):
    return np.pad(audio, (RATE // 5, RATE // 4))


def check(args, row):
    code, name, w, h, vis, ms = row
    def execute(command, inputs):
        return subprocess.run([args.bridge, command, str(code)], input=inputs.tobytes(),
                              stdout=subprocess.PIPE, check=True).stdout
    def receive(samples):
        return np.frombuffer(execute("rx", samples), dtype=np.uint8).reshape((h, w, 3))
    original = pattern(w, h, code in (21, 22, 23))
    pcm = np.frombuffer(execute("tx", original), dtype=np.int16)
    assert read_vis(pcm) == vis and abs(len(pcm) - ms*12) <= 12
    signal = pad(pcm)
    decoded = receive(signal)
    loop = score(original, decoded)
    if args.samples and code in (1, 6, 16, 19, 21, 28):
        from PIL import Image
        args.samples.mkdir(exist_ok=True, parents=True)
        def write_sample(suffix, samples, rgb):
            prefix = args.samples / f"vis-{vis:03}{suffix}"
            with wave.open(str(prefix.with_suffix(".wav")), "wb") as file:
                file.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
                file.writeframes(samples.astype("<i2").tobytes())
            Image.fromarray(rgb).save(prefix.with_suffix(".png"))
        write_sample("", signal, decoded)
        if code == 19:
            porch = np.frombuffer(execute("txp", original), dtype=np.int16)
            assert len(porch) == len(pcm) and read_vis(porch) == 0
            decoded_porch = receive(pad(porch))
            assert score(original, decoded_porch) > 27, "Robot 12 porch PSNR too low"
            write_sample("-porch", pad(porch), decoded_porch)
        if code == 28:
            triple = np.frombuffer(execute("tx3", original), dtype=np.int16)
            leader = 910*RATE//1000
            assert len(triple) == len(pcm) + 2*leader
            assert all(read_vis(triple[i*leader:]) == vis for i in range(3))
            rx3 = receive(pad(triple))
            assert score(original, rx3) > 27, "AVT 90 triple VIS PSNR too low"
            write_sample("-x3", pad(triple), rx3)
    ours_rx = ours_tx = baseline = ""
    if args.reference and code in REF:
        import sstv
        mode = getattr(sstv.Mode, REF[code])
        assert (w, h) == (mode.image_width, mode.image_height)
        def external(audio):
            images = sstv.decode(audio, RATE)
            if len(images) != 1 or images[0].info["sstv_mode"] != mode or not images[0].info["sstv_complete"]:
                raise RuntimeError(f"external decoder incomplete: {[i.info for i in images]}")
            return f"{score(original, images[0]):.2f}"
        source = pad(sstv.encode(original, mode, RATE))
        ours_rx = f"{score(original, receive(source)):.2f}"
        ours_tx = external(signal)
        baseline = external(source)
    if args.reference and code in (21, 23):
        from PIL import Image
        from pysstv.grayscale import Robot8BW, Robot24BW
        mode = Robot8BW if code == 21 else Robot24BW
        assert (w, h, vis) == (mode.WIDTH, mode.HEIGHT, mode.VIS_CODE)
        sender = mode(Image.fromarray(original), RATE, 16)
        source = pad(np.fromiter(sender.gen_samples(), np.int16))
        ours_rx = f"{score(original, receive(source)):.2f}"
    result = (name, code, vis, w, h, ms, (ms+999)//1000, ((ms+999)//1000+62)//60,
              f"{loop:.2f}", ours_rx, ours_tx, baseline,
              "sstv 0.2.0" if ours_tx else "PySSTV 0.5.10" if ours_rx else "仅内部回环")
    print(" | ".join(str(x) for x in result), flush=True)
    assert loop > 27, "loopback PSNR too low"
    if ours_rx:
        assert float(ours_rx) > 25, "external RX PSNR too low"
    if ours_tx:
        assert float(ours_tx) > 25, "external TX PSNR too low"
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bridge", type=Path)
    parser.add_argument("--reference", action="store_true")
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--samples", type=Path)
    parser.add_argument("--code", type=int, action="append")
    args = parser.parse_args()
    args.bridge = args.bridge.resolve()
    rows, bad = [], []
    for row in profiles():
        if args.code and row[0] not in args.code:
            continue
        try:
            rows.append(check(args, row))
        except (ValueError, AssertionError, RuntimeError, subprocess.CalledProcessError) as e:
            bad.append(row[1])
            print(f"{row[1]} failed: {e}", file=sys.stderr, flush=True)
    if args.csv:
        with args.csv.open("w", newline="", encoding="utf-8-sig") as file:
            writer = csv.writer(file)
            writer.writerow(("模式", "内部编号", "VIS", "宽度", "行数", "时长毫秒含前导", "显示秒数", "最少TOT分钟",
                             "本机回环PSNR_dB", "外发本收PSNR_dB", "本发外收PSNR_dB", "外部自测PSNR_dB", "外部对照"))
            writer.writerows(rows)
    print(f"fusion_codec {len(rows)+len(bad)} checks, {len(bad)} failed", bad)
    if bad or not rows:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
