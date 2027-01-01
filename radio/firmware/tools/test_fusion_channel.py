#!/usr/bin/env python3
"""IC-705 Fusion P1 offline SSTV channel checks. No sockets or radio.

After make -C firmware/src fusion-check in the unpacked source tree:
python3 firmware/tools/test_fusion_channel.py --root . --variants --out SSTV-CHANNEL.csv
Python 3.10+, NumPy 2.3.5, SciPy 1.17.0. --root must be a trusted source tree.
Each row reports one native-size synthetic image, without registration,
tone correction, horizontal realignment, interpolation of lost rows or crops.
"""
import argparse
import csv
from pathlib import Path
import subprocess
import sys
import numpy as np
from scipy import signal, fft

FS = 12000
GAIN = 0.45
HEAD, TAIL = FS // 5, FS // 4
H = ['模式', '编号', 'VIS', '条件', '音频信噪比_dB', '调谐偏差_Hz', '采样偏差_ppm',
     '丢失采样数', '噪声种子', '整帧', '图像PSNR_dB', '画质大于25dB', '错误']
BAND = signal.butter(4, [300, 2700], btype='bandpass', fs=FS, output='sos')


def noise(a, db, seed):
    """Band-limited Gaussian noise, RMS measured over the active frame."""
    rng = np.random.default_rng(seed)
    n = signal.sosfilt(BAND, rng.standard_normal(len(a)))
    interior = slice(HEAD, len(a)-TAIL)
    scale = np.sqrt(np.mean(a[interior]**2) / np.mean(n[interior]**2))
    return a + n * (scale * 10**(-db/20))


def clock(a, ppm):
    """Positive ppm adds samples for the same source frame. RMS is preserved."""
    # Guard intervals are zero here. Avoid a large prime-length FFT.
    n = fft.next_fast_len(len(a), real=True)
    m = round(n * (1 + ppm/1_000_000))
    # For exact frequency spacing, use a periodic sinc interpolant with a
    # zero guard. Rounding the requested length costs at most half a sample.
    y = signal.resample(np.pad(a, (0, n-len(a))), m)
    return y[:round(len(a) * m / n)]


def cases(pcm, k):
    # label, audio SNR, carrier error, sample clock error, omission, seed, PCM
    x = np.pad(pcm.astype(float)*GAIN, (HEAD, TAIL))
    yield '原始', '', 0, 0, 0, '', x
    for db in (30, 20, 15, 12):
        for j in range(3 if db == 20 else 1):
            seed = 7050000 + k*10 + j
            yield '带限噪声', db, 0, 0, 0, seed, noise(x, db, seed)
    n = fft.next_fast_len(len(x))
    z = signal.hilbert(x, N=n)[:len(x)]
    for hz in (-30, 30, 15):
        # A SSB tuning error shifts every audio tone by the same frequency.
        p = np.exp(2j*np.pi*hz*np.arange(FS)/FS)
        y = (z*np.resize(p, len(z))).real
        if hz != 15:
            yield '调谐偏差', '', hz, 0, 0, '', y
        else:
            mixed = y.copy()
    del y, z
    for ppm in (-20, 20):
        yield '采样时钟', '', 0, ppm, 0, '', clock(x, ppm)
    at = HEAD + len(pcm)//3
    yield '缺失一块', '', 0, 0, 9, '', np.concatenate((x[:at], x[at+9:]))
    mixed = signal.sosfilt(BAND, clock(mixed, 10))
    for j in range(3):
        seed = 8050000 + k*10 + j
        yield '综合', 25, 15, 10, 0, seed, noise(mixed, 25, seed)


def run(bridge, ref, row, action):
    k, name, w, h, vis, ms = row
    if action == 'tx3':
        name += ' VIS x3'
        ms += 1820
    elif action == 'txp':
        name += ' nSSTV'
    src = ref.pattern(w, h, k in (21, 22, 23))
    raw = subprocess.check_output([bridge, action, str(k)], input=src.tobytes())
    pcm = np.frombuffer(raw, np.int16)
    assert ref.read_vis(pcm) == vis and abs(len(pcm)-ms*12) <= 12
    for label, db, hz, ppm, lost, seed, v in cases(pcm, k):
        assert np.isfinite(v).all() and np.abs(v).max() < 32767, (k, label, 'clipped')
        rx = subprocess.run([bridge, 'rx', str(k)], input=v.round().astype(np.int16).tobytes(),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if rx.returncode == 0:
            dst = np.frombuffer(rx.stdout, np.uint8).reshape((h,w,3))
            score = ref.score(src, dst)
            reading = ['是', f'{score:.3f}', '是' if score > 25 else '否', '']
        else:
            why = rx.stderr.decode(errors='replace').strip()
            if rx.returncode != 1 or not any(msg in why for msg in (
                    'no complete image', 'unexpected VIS', 'missing or duplicate line',
                    'sync lost or incomplete image')):
                raise RuntimeError(f'{name} {label}: {why}')
            reading = ['否', '', '否', why]
        yield [name, k, vis, label, db, hz, ppm, lost, seed, *reading]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path.cwd())
    parser.add_argument('--codec', type=Path, help='optional path to an independently built fusion_codec')
    parser.add_argument('--out', type=Path, required=True, help='new CSV file')
    parser.add_argument('--code', type=int, action='append', choices=range(1,29))
    parser.add_argument('--variants', action='store_true', help='also test AVT 90 x3 and Robot 12 porch')
    args = parser.parse_args()
    fw = args.root.resolve()/'firmware'
    bridge = args.codec.resolve() if args.codec else fw/'src/build/fusion/codec'
    if not bridge.is_file():
        parser.error('run make -C firmware/src fusion-check first')
    sys.path.insert(0, str(fw/'tools'))
    import test_fusion_codec as ref
    with args.out.open('x', encoding='utf-8-sig', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(H)
        for row in ref.profiles():
            if args.code and row[0] not in args.code:
                continue
            actions = ['tx']
            if args.variants and row[0] in (19, 28):
                actions.append('txp' if row[0] == 19 else 'tx3')
            for action in actions:
                result = list(run(bridge, ref, row, action))
                assert len(result) == 15
                writer.writerows(result)
                stream.flush()
                complete = sum(r[-4] == '是' for r in result)
                quality = sum(r[-2] == '是' for r in result)
                print(result[0][0], 'full', complete, 'PSNR > 25 dB', quality, 'of', len(result), flush=True)


if __name__ == '__main__':
    main()
