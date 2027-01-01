"""Independent, optional Robot tests with unmodified desktop peers.

All PCM stays in memory or a temporary directory. No audio devices or radio.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image
from scipy.io import wavfile
from scipy.signal import resample_poly

import test_fusion_codec as f

NS = "098ce727595ce1bbadcff76ee65f0899fac19667"
SLOW = "82bb1c2d5f141c802f51f27768d4825b1382eeb7"


def check_tree(folder, revision, paths):
    head = subprocess.check_output(["git", "-C", folder, "rev-parse", "HEAD"], text=True).strip()
    if head != revision:
        raise ValueError(f"{folder}: expected {revision}, got {head}")
    subprocess.run(["git", "-C", folder, "diff", "--quiet", "HEAD", "--", *paths], check=True)


def call(codec, action, code, data):
    return subprocess.check_output([codec, action, str(code)], input=data.tobytes(), timeout=120)


def radio_frame(codec, action, code, chart, vis):
    buf = np.frombuffer(call(codec, action, code, chart), dtype="<i2")
    if f.read_vis(buf) != vis:
        raise ValueError("unexpected VIS in radio audio")
    return buf


def convert(data, in_rate, out_rate):
    floating = resample_poly(data.astype("d"), out_rate, in_rate)
    return np.clip(np.round(floating), -32768, 32767).astype("<i2")


def recording(path, pcm, rate, trail):
    body = convert(pcm, 12000, rate)
    wavfile.write(path, rate, np.pad(body, (rate//2, trail)))


def compare_png(path, original):
    with Image.open(path) as image:
        pixels = np.array(image.convert("RGB"))
    if pixels.shape != original.shape:
        raise ValueError(f"unexpected picture size {pixels.shape}")
    return f"{f.score(original, pixels):.2f}"


def robot12(folder, codec, limit):
    check_tree(folder, NS, ["nSSTV"])
    sys.path.insert(0, str(folder))
    try:
        import nSSTV
        if Path(nSSTV.__file__).resolve() != folder/"nSSTV/__init__.py":
            raise ValueError("nSSTV must be imported from the pinned checkout")
    finally:
        sys.path.pop(0)
    chart = f.pattern(160, 120, False)
    pcm = radio_frame(codec, "txp", 19, chart, 0)
    results = []
    for rate in (12000, 48000):
        with tempfile.TemporaryDirectory() as work:
            stage = Path(work)
            source, peer, radio = stage/"src.png", stage/"peer.wav", stage/"radio.wav"
            Image.fromarray(chart).save(source)
            nSSTV.encode(str(source), str(peer), mode="Robot 12 Color", sample_rate=rate)
            hz, audio = wavfile.read(peer)
            if hz != rate or audio.dtype != np.int16 or audio.ndim != 1:
                raise ValueError("unexpected nSSTV sample format")
            local = call(codec, "rx", 19, convert(audio, rate, 12000))
            received = np.frombuffer(local, np.uint8).reshape(chart.shape)
            recording(radio, pcm, rate, rate//2)

            def decode(path):
                out = stage/(path.stem + "-decoded")
                r = nSSTV.decode(str(path), out=str(out), fmt="png", styles="raw",
                                 levels=False, sidecar=False)
                info = r["decode_image"]
                if (r["mode"] != "Robot 12 Color" or r["detect_mode"]["vis_value"] != 0
                        or info["partial"] or info["lines_decoded"] != info["lines_expected"]
                        or info["lines_decoded"] != 120):
                    raise ValueError(f"nSSTV: incomplete picture or incorrect mode: {info}")
                return compare_png(out.with_suffix(".png"), chart)

            scores = [f"{f.score(chart, received):.2f}", decode(radio), decode(peer)]
            print("Robot 12 nSSTV", rate, *scores, flush=True)
            if min(map(float, scores)) <= limit:
                raise ValueError(f"Robot 12 cross-check failed at {rate} Hz")
            results.append(scores)
    return results


def black_white(folder, codec, limit):
    check_tree(folder, SLOW, ["Cargo.toml", "Cargo.lock", "src"])
    subprocess.run(["cargo", "build", "--release", "--locked", "--features", "cli", "--bin",
                    "slowrx-cli", "--target-dir", folder/"target"], cwd=folder, check=True)
    exe = folder/"target/release/slowrx-cli"
    result = {}
    for code, vis, w, h, tag in ((21, 2, 160, 120, "robot8bw"), (23, 10, 320, 240, "robot24bw")):
        pcm = radio_frame(codec, "tx", code, f.pattern(w, h, True), vis)
        results = []
        # The decoder renders even the 120-line mode as 320x240. Compare
        # against a chart drawn at that rendering resolution, with no crop.
        chart = f.pattern(320, 240, True)
        for rate in (12000, 44100, 48000):
            with tempfile.TemporaryDirectory() as work:
                stage = Path(work)
                wav = stage/"frame.wav"
                recording(wav, pcm, rate, rate*2)
                r = subprocess.run([exe, "--input", wav, "--output", stage],
                                   capture_output=True, timeout=120, check=True, text=True)
                files = list(stage.glob("*.png"))
                if (len(files) != 1 or files[0].name != f"frame-001-{tag}.png" or
                        f"1 VIS (0 assumed), 0 sync start(s), {h} lines, 1 image(s), 0 dropped" not in r.stderr):
                    raise ValueError(f"slowrx: incomplete picture or incorrect mode: {r.stderr}")
                value = compare_png(files[0], chart)
                if float(value) <= limit:
                    raise ValueError(f"slowrx failed for {tag} at {rate} Hz")
                print("slowrx", tag, rate, value, flush=True)
                results.append(value)
        result[code] = results
    return result
