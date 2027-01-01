#!/usr/bin/env python3
"""Optional independent desktop SSTV checks. No sockets, radio, or audio output."""
import argparse
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
from scipy.signal import resample_poly

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/"firmware/tools"))
import test_fusion_codec as f  # noqa: E402


REV = "d411bcfdc2e2cef0ca376d21c677d8a267a1b671"
MM_REV = "bf37b7afb256361f2a0837992f80793ca1ec4c3e"
FIELDS = ["OnAir宽度", "OnAir行数", "OnAir发本收PSNR_dB", "本发OnAir收PSNR_dB", "OnAir自测PSNR_dB",
          "外部互测汇总", "对照说明"]
LIMIT = 25.0


def compile_external(checkout, exe):
    """Compile the external application only. No local firmware headers or objects."""
    head = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
    if head != REV:
        raise ValueError(f"expected OnAir revision {REV}, got {head}")
    subprocess.run(["git", "-C", checkout, "diff", "--quiet", "HEAD", "--", "core"], check=True)
    src = checkout/"core/src"
    files = ["hfdig/hfdig_sstv.cpp", "hfdig/hfdig_sstv_gen.cpp", "dsp/dsp_compat.cpp", "common/diag.cpp"]
    subprocess.run(["g++", "-std=c++20", "-DDECT2_PORTABLE", "-I", checkout/"core/include",
                    "-Wall", "-O2", "-ffunction-sections", "-fdata-sections",
                    Path(__file__).with_name("onair_audio.cpp"), *(src/s for s in files),
                    "-Wl,--gc-sections", "-lpthread", "-o", exe], check=True)
    subprocess.run([exe, "--credits"], check=True)


def run(exe, action, k, buf):
    return subprocess.run([exe, action, str(k)], input=buf.tobytes(),
                          stdout=subprocess.PIPE, timeout=180, check=True).stdout


def score(out, source):
    decoded = np.frombuffer(out, dtype=np.uint8).reshape(source.shape)
    return f"{f.score(source, decoded):.2f}"


def check_avt(checkout, codec, exe):
    head = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
    if head != MM_REV:
        raise ValueError(f"expected mmsstv-portable revision {MM_REV}, got {head}")
    subprocess.run(["git", "-C", checkout, "diff", "--quiet", "HEAD", "--", "src", "include"], check=True)
    sources = ["modes", "dsp_filters", "encoder", "vco", "vis", "decoder"]
    subprocess.run(["g++", "-std=c++11", "-I", checkout/"include", "-Wall", "-O2",
                    Path(__file__).with_name("avt_audio.cpp"),
                    *(checkout/"src"/(s+".cpp") for s in sources), "-lm", "-o", exe], check=True)
    native, peer = f.pattern(256, 240, False), f.pattern(320, 240, False)
    samples = np.frombuffer(run(codec, "tx3", 28, native), dtype="<i2")
    if len(samples) != 1176510 or any(f.read_vis(samples[i*10920:]) != 68 for i in range(3)):
        raise ValueError("AVT 90 duration or repeated VIS changed")
    answers = []
    for rate in (12000, 48000):
        scale = rate//12000
        outgoing = resample_poly(f.pad(samples).astype("d"), scale, 1).astype("<f4")
        generated = np.frombuffer(run(exe, "tx", rate, peer), dtype="<f4")
        incoming = np.pad(generated, (rate//5, rate//4))
        normal = resample_poly(incoming.astype("d"), 1, scale)
        quantized = np.clip(np.round(normal), -32768, 32767).astype("<i2")
        scores = [score(run(codec, "rx", 28, quantized), native),
                  score(run(exe, "rx", rate, outgoing), peer),
                  score(run(exe, "rx", rate, incoming), peer)]
        if min(map(float, scores)) <= LIMIT:
            raise ValueError(f"AVT 90 triple VIS failed at {rate} Hz")
        print("AVT 90 VIS x3", rate, *scores, flush=True)
        answers.append(scores)
    return answers


def measure(sstv, external, row, reference):
    code, _, w, h, vis, _ = row
    w1, h1 = reference
    original = f.pattern(w, h, code in (21, 22, 23))
    alt = f.pattern(w1, h1, code in (21, 22, 23))
    # Draw the same normalized test chart at each implementation's native
    # pixel count. No registration, colour correction or cropping after RX.
    pcm = np.frombuffer(run(sstv, "tx", code, original), dtype="<i2")
    if f.read_vis(pcm) != vis:
        raise ValueError(f"wrong VIS, expected {vis}")
    outgoing = np.pad(resample_poly(pcm.astype("f")/32768, 2, 3), (4000, 16000)).astype("<f4")
    ext_pcm = np.frombuffer(run(external, "tx", vis, alt), dtype="<f4")
    radio = np.clip(np.round(resample_poly(ext_pcm.astype("d"), 3, 2)*32767), -32768, 32767)
    incoming = np.pad(radio, (6000, 24000)).astype("<i2")
    return [w1, h1, score(run(sstv, "rx", code, incoming), original),
            score(run(external, "rx", vis, outgoing), alt),
            score(run(external, "rx", vis, np.pad(ext_pcm, (4000, 16000))), alt)]


def compare(args, exe, avt=None, r12=None, bw=None):
    rows = subprocess.check_output([exe], text=True).splitlines()
    ext = {int(v): (int(w), int(h)) for v, w, h, _ in (line.split(" ", 3) for line in rows)}
    with args.baseline.open(encoding="utf-8-sig") as src:
        reader = csv.DictReader(src)
        table = list(reader)
        header = reader.fieldnames + FIELDS
    summaries, weaker, tested = [], [], 0
    for row, base in zip(f.profiles(), table, strict=True):
        code, name, w, h, vis, _ = row
        if [name, str(code), str(w), str(h), str(vis)] != [
            base[k] for k in ("模式", "内部编号", "宽度", "行数", "VIS")
        ]:
            raise ValueError("baseline does not match the current profile list")
        if (code in f.REF or code in (21, 23)) and not base["外发本收PSNR_dB"]:
            raise ValueError("run fusion-check with FUSION_REFERENCE=1 first")
        if base["外部对照"] == "仅内部回环":
            base["外部对照"] = ""
        result = [""]*5
        note = ""
        if code == 28 and avt:
            base["外部对照"] = "mmsstv-portable bf37b7af / VIS x3"
            base["外发本收PSNR_dB"], base["本发外收PSNR_dB"], base["外部自测PSNR_dB"] = avt[0]
            note = ("时间列为默认 VIS x1。外部测试使用 VIS x3（98043 ms，99 秒），对端 320×240。"
                    "主列采样率 12 kHz，48 kHz 三项为 " + " / ".join(avt[1]) + " dB")
        if vis in ext:
            result = measure(args.codec, exe, row, ext[vis])
            tested += 1
            if (w, h) != ext[vis]:
                note = "宽度不同，分别按本机与对端原始宽度评分"
            if min(map(float, result[2:4])) <= LIMIT:
                weaker.append(vis)
                note = "与 OnAir 行时序不同" if vis in (0, 2, 10) else "本机发给 OnAir 低于评分门槛"
        separate = bw and code in bw
        if separate:
            base["外部对照"] = "外发 PySSTV 0.5.10 / 外收 slowrx 0.9.0"
            base["本发外收PSNR_dB"] = bw[code][0]
            note += ("。本发 slowrx 收，主列为 12 kHz，44.1 和 48 kHz 为 " +
                     " / ".join(bw[code][1:]) + " dB。对端按 320×240 显示")
        if code == 19 and r12:
            base["外部对照"] = "nSSTV 098ce727 / 3 ms 前置"
            base["外发本收PSNR_dB"], base["本发外收PSNR_dB"], base["外部自测PSNR_dB"] = r12[0]
            note = ("OnAir 对照使用默认 B-ICAT 时序，未达标。nSSTV 对照用 7/3/60/30 ms。"
                    "主列采样率 12 kHz，48 kHz 三项为 " + " / ".join(r12[1]) + " dB")
        def passed(*values):
            return any(v and float(v) > LIMIT for v in values)
        # Both directions must pass with the same external implementation.
        rx, tx = base["外发本收PSNR_dB"], base["本发外收PSNR_dB"]
        if separate and passed(rx) and passed(tx):
            summary = "外部收发分别达标"
        elif (passed(rx) and passed(tx)) or (passed(result[2]) and passed(result[3])):
            summary = "外部双向达标"
        elif passed(rx, result[2]):
            summary = "外发本收达标"
        elif vis in ext:
            summary = "外部帧完整，画质未达标"
        else:
            summary, note = "仅内部回环", "数字引导按 B-ICAT 公开说明"
        summaries.append(summary)
        base.update(zip(FIELDS, result+[summary, note]))
        print(name, *result, summary, flush=True)
    expected = 24 + int(bool(avt)) + int(bool(r12))
    if (tested != 24 or sorted(weaker) != [0, 2, 8, 10] or summaries.count("外部双向达标") != expected
            or summaries.count("外部收发分别达标") != (2 if bw else 0)):
        raise ValueError("changes in interoperability require review before replacing the published CSV")
    with args.out.open("x", encoding="utf-8-sig", newline="") as dest:
        writer = csv.DictWriter(dest, fieldnames=header, lineterminator="\n")
        writer.writeheader()
        writer.writerows(table)
    print("External checks", {s: summaries.count(s) for s in sorted(set(summaries))})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--onair", required=True, type=Path, help="trusted, unmodified OnAir source checkout")
    parser.add_argument("--mmsstv", type=Path, help="optional mmsstv-portable checkout for AVT 90 VIS x3")
    parser.add_argument("--nsstv", type=Path, help="optional nSSTV checkout for Robot 12 colour")
    parser.add_argument("--slowrx", type=Path, help="optional slowrx.rs checkout for Robot 8/24 monochrome")
    parser.add_argument("--codec", type=Path, default=ROOT/"firmware/src/build/fusion/codec")
    parser.add_argument("--baseline", type=Path, default=ROOT/"firmware/src/build/fusion/interop.csv")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    import robot
    r12 = robot.robot12(args.nsstv.resolve(), args.codec, LIMIT) if args.nsstv else None
    bw = robot.black_white(args.slowrx.resolve(), args.codec, LIMIT) if args.slowrx else None
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/"onair-audio"
        avt = check_avt(args.mmsstv.resolve(), args.codec, Path(tmp)/"avt-audio") if args.mmsstv else None
        compile_external(args.onair.resolve(), exe)
        compare(args, exe, avt, r12, bw)


if __name__ == "__main__":
    main()
