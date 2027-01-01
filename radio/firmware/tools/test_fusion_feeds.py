#!/usr/bin/env python3
"""Exercise all five radio GET paths and the C/Rust SD cache using in-memory
fixtures by default. A one-time HTTPS capture of public demo grid JO02AA is
optional (--capture NEW_DIR); existing captures replay offline (--replay DIR).
Do not fetch solar data more than once an hour. No actual radio or TLS chip.
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import re
from pathlib import Path
import subprocess
import tempfile
import time

import fusion_cache as fc
import test_fusion_cache as fx

FEEDS = ("weather", "spots", "profile", "psk", "hf")


def csv_sample():
    layers = fx.layers()
    columns = ["temperature_2m", "relative_humidity_2m", "surface_pressure"]
    units = ["°C", "%", "hPa"]
    for level in fc.LEVELS:
        columns += [f"{v}_{level}hPa" for v in fc.FIELDS]
        units += ["°C", "%", "m"]
    lines = ["latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation",
             "30.0000000001,116.011856079,15.0,0,GMT,GMT", "",
             "time," + ",".join(f"{key} ({unit})" for key, unit in zip(columns, units))]
    for hour in range(6):
        lines.append(",".join(str(layers["hourly"][x][hour]) for x in ["time"] + columns))
    return ("\n".join(lines)+"\n").encode()


def sample():
    fake = fx.fixtures()
    return dict(weather=fake[fc.weather_url(fx.CENTER)],
                spots=fake[fc.spots_url(fx.SITE)], hf=fake[fc.HF], profile=csv_sample(), psk=fake[fc.PSK])


def reply(data, chunked):
    # Reconstitute HTTP framing only. Preserve the exact service bodies.
    header = b"HTTP/1.1 200 OK\r\nConnection: close\r\n"
    if not chunked:
        return header + f"Content-Length: {len(data)}\r\n\r\n".encode()+data
    wire = bytearray(header + b"Transfer-Encoding: chunked\r\n\r\n")
    for start in range(0, len(data), 96):
        b = data[start:start+96]
        wire += f"{len(b):x}\r\n".encode()+b+b"\r\n"
    return bytes(wire)+b"0\r\n\r\n"


def run(binary, capture, replay, save):
    if capture:
        grid, now = "JO02AA", int(time.time())
    elif replay:
        grid, t = (replay / "sample.txt").read_text().splitlines()[:2]
        now = int(t)
    else:
        grid, now = fx.GRID, fx.NOW
    pos = fc.grid_center(grid)
    site = fc.coordinates(pos)
    cmd = [binary.resolve(), *map(str, (*pos, *site, now))]
    actual = subprocess.check_output(cmd+["urls"], text=True).splitlines()
    expected = [fc.weather_url(pos), fc.spots_url(site), fc.profile_url(site)+"&format=csv", fc.PSK]
    assert actual == expected, [(a, b) for a, b in zip(actual, expected) if a != b]
    print(grid, dt.datetime.fromtimestamp(now, fc.UTC), "GET URL bytes", *map(len, actual))
    urls = dict(zip(FEEDS, actual+[fc.HF]))
    if capture:
        capture.mkdir(parents=True, exist_ok=False)
        (capture / "sample.txt").write_text(f"{grid}\n{now}\n" + "\n".join(urls.values()) + "\n")
        for key in FEEDS:
            raw = fc.get(urls[key])
            if key == "psk":
                # Keep the real tag order and stream framing behaviour, but
                # do not save any reporter calls in the replay directory.
                aliases = {}
                def replace(match):
                    name = match[3].upper()
                    alias = aliases.setdefault(name, f"N0{len(aliases):04d}".encode())
                    return match[1] + match[2] + alias + match[2]
                raw = re.sub(rb"""((?:sender|receiver)Callsign\s*=\s*)(["'])([^"']*)\2""", replace, raw)
                assert raw.count(b"Callsign") == raw.count(b'Callsign="N0') + raw.count(b"Callsign='N0")
            (capture / (key+".raw")).write_bytes(raw)
        replay = capture
    data = {k: (replay/(k+".raw")).read_bytes() for k in FEEDS} if replay else sample()
    print("Bytes", " ".join(f"{k}={len(v)}" for k, v in data.items()))
    if replay:
        assert (replay / "sample.txt").read_text().splitlines()[2:] == list(urls.values())
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for k, v in data.items():
            (tmp/(k+".http")).write_bytes(reply(v, k in ("weather", "spots", "profile", "psk")))
        subprocess.run(cmd+["parse"], cwd=tmp, check=True)
        assert (tmp/"HFPROP.BIN").read_bytes() == fc.hf_record(data["hf"], now)
        r = (tmp/"VUPROP.BIN").read_bytes()
        assert r[20:fc.REPORT_END] == fc.spots(data["spots"], now)
        assert len(r) == fc.VU_SIZE and r[:4] == b"SVU3" and r == fc.seal(r[:-4])
        assert r[fc.PSK_START:-4] == fc.pack("II", now, now) + fc.digital(data["psk"], site, now)
        if not replay:
            assert r[fc.REPORT_END:fc.PSK_START] == fc.profile(json.dumps(fx.layers()).encode(), site, now)
        w = (tmp/"WEATHER.BIN").read_bytes()
        pc = fc.weather(data["weather"], pos, now)
        # Firmware receives a GPS fix at the grid centre. The PC uses the
        # grid itself. Compare the entire record after normalising this flag.
        assert w[8] == 1 and pc[8] == 2 and w == fc.seal(w[:-4])
        w = fc.seal(w[:8] + bytes([2]) + w[9:-4])
        assert w == pc, [(i, a, b) for i, (a, b) in enumerate(zip(w, pc)) if a != b][:22]
        if save:
            save.mkdir(parents=True, exist_ok=False)
            for name in ("WEATHER.BIN", "VUPROP.BIN", "HFPROP.BIN"):
                (save/name).write_bytes((tmp/name).read_bytes())
    print("fusion_feeds: URL, HTTP, weather, HF, WSPR and PSK Reporter cross-check passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    opt = parser.add_mutually_exclusive_group()
    opt.add_argument("--capture", type=Path)
    opt.add_argument("--replay", type=Path)
    parser.add_argument("--save", type=Path, help="save parsed radio records in a NEW temporary directory")
    args = parser.parse_args()
    run(args.binary, args.capture, args.replay, args.save)
