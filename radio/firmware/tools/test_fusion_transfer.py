#!/usr/bin/env python3
"""Real TCP loopback, ST-4001-compatible framing and the radio's JPEG decoder.

Uses the production photo socket implementation with a loopback substitute
for SimpleLink and synthetic colour bars. No external network or radio
hardware required. Optionally run a local copy of SQ5T's reference sender
with only its destination changed to 127.0.0.1. No RF functions are linked.
"""
import argparse
import io
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile

from PIL import Image

SRC = Path(__file__).resolve().parents[1] / "src"


def compile_receiver(tmp, sanitize):
    binary = tmp / "peer"
    command = [os.getenv("CC", "cc"), "-O2", "-g", "-Wall", "-Wextra", "-Itests/host",
               "-Iapp", "-Ifs", "-Iapps/kit", "-Igui", "-Ithird_party/lvgl", "-Iinclude",
               "-Iwifi", "-Iwifi/port", "-Ithird_party/simplelink", "-DLV_CONF_INCLUDE_SIMPLE",
               "tests/fusion_peer.c", "wifi/photo_socket.c", "app/st4001.c",
               "apps/kit/kit_photo.c", "app/sstv_pic.c", "app/sstv_jpeg.c",
               "third_party/lvgl/src/libs/tjpgd/tjpgd.c", "-o", str(binary)]
    if sanitize:
        command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    subprocess.run(command, cwd=SRC, check=True)
    return binary


def fixture(w, h=None, progressive=False, grey=False, sub=2):
    """Deterministic codec vector with details down to a single pixel."""
    h = h if h is not None else w * 3 // 4
    bars = [bytes((255 if not k & 2 else 0, 255 if not k & 4 else 0,
                   255 if not k & 1 else 0)) for k in range(8)]
    raw = b"".join(bars[(x*8//w + (y//(h//5) if y >= 4*h//5 else 0)) % 8]
                   if y < 4*h//5 else bytes([(x*(y%7)) & 255])*3
                   for y in range(h) for x in range(w))
    im = Image.frombytes("RGB", (w, h), raw)
    buf = io.BytesIO()
    if grey:
        im = im.convert("L")
    im.save(buf, format="JPEG", quality=86, subsampling=sub, progressive=progressive)
    return buf.getvalue()


def recv_exact(sock, n):
    buf = bytearray()
    while len(buf) < n:
        piece = sock.recv(n - len(buf))
        if not piece:
            raise ConnectionError("premature EOF")
        buf.extend(piece)
    return bytes(buf)


def send(port, data, legacy):
    with socket.create_connection(("127.0.0.1", port), timeout=5) as conn:
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        request = bytes.fromhex("0100000000040000") + struct.pack(">I", len(data))
        for b in request:
            conn.sendall(bytes([b]))
        if recv_exact(conn, 12) != bytes.fromhex("010100000004000000000000"):
            raise ValueError("unexpected command acknowledgement")
        credit = bytes.fromhex("01020000000200000400")
        for off in range(0, len(data), 1024):
            if recv_exact(conn, 10) != credit:
                raise ValueError("unexpected block credit")
            block = data[off:off+1024]
            n = len(block)
            outer = 116 if legacy and n < 1024 else n+3
            header = struct.pack(">BBHHHBH", 1, 3, 0, outer, 0, 1, n)
            conn.sendall(header[:6])
            conn.sendall(header[6:] + block)
        if len(data) % 1024 == 0 and recv_exact(conn, 10) != credit:
            raise ValueError("expected final full-block credit")


def test(tmp, peer, data, width, legacy=False, wit=None):
    f = tmp / "test.jpg"
    f.write_bytes(data)
    proc = subprocess.Popen([str(peer), str(f), str(width), "60000" if wit else "0"],
                            stdout=subprocess.PIPE, text=True)
    try:
        port = int(proc.stdout.readline().strip())
        if wit is not None:
            code = wit.read_text()
            old = "tcp_ip = '10.155.0.157'"
            if code.count(old) != 1:
                raise ValueError("unknown reference client, expected sq5t/wit at 4c3b6eb")
            subprocess.run([sys.executable, "-c", code.replace(old, "tcp_ip = '127.0.0.1'")],
                           cwd=tmp, timeout=10, check=True)
        else:
            send(port, data, legacy)
        result = proc.communicate(timeout=10)[0]
        if proc.returncode:
            raise RuntimeError(f"receiver exited {proc.returncode}, expected width {width}")
        if width:
            samples, result = result.split("\n", 1)
            raw = [int(x, 16) for x in samples.split()]
            assert len(raw) == 16
            with Image.open(io.BytesIO(data)) as original:
                ref = original.convert("RGB")
                for i, pixel in enumerate(raw):
                    expected = ref.getpixel((width * (i // 2 * 2 + 1) // 16, ref.height // 2))
                    actual = (pixel >> 11 << 3, (pixel >> 5 & 63) << 2, (pixel & 31) << 3)
                    assert max(abs(a - b) for a, b in zip(expected, actual)) <= 12, (width, i, expected, actual)
        print(result.strip(), "reference WIT" if wit else "legacy outer" if legacy else "normal outer")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wit", type=Path, help="trusted local SQ5T wit.py, optional")
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        tmp = Path(work)
        peer = compile_receiver(tmp, args.sanitize)
        count = 0
        for w in (160, 320, 640):
            for sub in (0, 1, 2):
                test(tmp, peer, fixture(w, sub=sub), w, sub == 1)
                count += 1
        for w in (160, 320, 640):
            for sub in (0, 1, 2):
                test(tmp, peer, fixture(w, grey=True, sub=sub), w)
                count += 1
        # Mobile JPEGs often have metadata and sizes above the 16-bit
        # boundary. COM is a standard marker. No private EXIF in this test.
        im = fixture(640)
        for target in (65535, 65536, 65537, 200 * 1024):
            remaining = target - len(im)
            comments = bytearray()
            while remaining:
                n = min(32000, remaining)
                assert n >= 5
                comments += b"\xff\xfe"+struct.pack(">H", n-2)+b"a"*(n-4)
                remaining -= n
            padded = im[:2] + comments + im[2:]
            assert len(padded) == target
            test(tmp, peer, padded, 640)
            count += 1
        data = fixture(320)
        pad = (-(len(data) + 4)) % 1024 or 1024
        exact = data[:2] + b"\xff\xfe" + struct.pack(">H", pad+2) + bytes(pad) + data[2:]
        test(tmp, peer, exact, 320)
        count += 1
        for blob in (fixture(320, progressive=True), fixture(480), fixture(320, 180),
                     data[:-2], data[:32]+data[-2:], data+b"tail", b"broken JPEG"):
            test(tmp, peer, blob, 0)
            count += 1
        if args.wit:
            test(tmp, peer, fixture(640), 640, wit=args.wit)
            count += 1
    print(f"fusion_transfer {count} checks, 0 failed")


if __name__ == "__main__":
    main()
