#!/usr/bin/env python3
"""Replay 2026-12-16 Greenwich SO-50 downlinks in SAT-sim. RX only.

Requires Pillow and sgp4 2.25. The latter is an independent orbital model
for this host test only. Its inputs are existing historical fixtures.
No network requests, current-location lookups or radio operations.
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
from math import atan2, cos, degrees, dist, hypot, radians, sin, sqrt
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops
from sgp4.api import Satrec, jday
from sgp4.propagation import gstime

FW = Path(__file__).resolve().parents[1]
FIX = FW / "sim/card/IC-705/SAT"
SCRIPT = FW / "sim/scripts/app_sat.txt"
SIM = FW / "src/build/sim/SAT-sim"
DATE = "2026-12-16"
LAT, LON = 51.4779, -0.0015
FREQUENCY = 436795000
START = 145500000


def require(cond, msg):
    if not cond:
        raise AssertionError(msg)


def elements():
    data = (FIX / "TLE.TXT").read_text(encoding="ascii").splitlines()
    i = next(i for i, t in enumerate(data) if t.startswith("1 27607"))
    require(data[i+1].startswith("2 27607"), "test pair missing")
    return data[i-1:i+2]


def expected(instant):
    """Use a WGS84 station in the inertial frame. The numerical range
    derivative gives an independent estimate of the received frequency."""
    _, a, b = elements()
    sat = Satrec.twoline2rv(a, b)
    lat = radians(LAT)
    e2 = 1 - (1 - 1 / 298.257223563) ** 2
    n = 6378.137 / sqrt(1 - e2 * sin(lat) ** 2)

    def geometry(seconds):
        t = instant + dt.timedelta(seconds=seconds)
        jd, f = jday(t.year, t.month, t.day, t.hour, t.minute, t.second + t.microsecond / 1e6)
        err, spot, _ = sat.sgp4(jd, f)
        require(not err, f"SGP4 error {err}")
        theta = gstime(jd + f) + radians(LON)
        obs = (n*cos(lat)*cos(theta), n*cos(lat)*sin(theta), n*(1-e2)*sin(lat))
        x, y, z = (p-q for p, q in zip(spot, obs))
        r = x*cos(theta) + y*sin(theta)
        east = y*cos(theta) - x*sin(theta)
        north = z*cos(lat) - r*sin(lat)
        up = r*cos(lat) + z*sin(lat)
        return dist(obs, spot), degrees(atan2(east, north)) % 360, degrees(atan2(up, hypot(north, east)))

    _, az, el = geometry(0)
    speed = (geometry(0.25)[0] - geometry(-0.25)[0]) * 2
    return az, el, FREQUENCY * (1 - speed / 299792.458)


def marker(file):
    """Centroid of the amber dot in the 172-pixel sky plot."""
    with Image.open(file) as im:
        require(im.size == (480, 272), "wrong display")
        plot = im.convert("RGB").crop((4, 45, 176, 217))
    points = [(x+4, y+45) for y in range(172) for x in range(172)
              for r, g, b in [plot.getpixel((x, y))] if r > 230 and 120 < g < 210 and b < 80]
    require(50 <= len(points) <= 140, f"{file}: sky marker has {len(points)} pixels")
    return tuple(sum(values) / len(values) for values in zip(*points))


def at(t):
    return dt.datetime.fromisoformat(DATE + "T" + t)


def compare(file, instant, tuned):
    az, el, want = expected(instant)
    require(el > 0, f"{instant} not a visible pass")
    x, y = marker(file)
    radius = 78 * (90-el) / 90
    shift = hypot(x - (89 + radius*sin(radians(az))), y - (132 - radius*cos(radians(az))))
    delta = abs(tuned - want)
    print(file.name, instant.isoformat(), f"{az:.2f} {el:.2f} {want:.1f} -> {tuned} Hz, "
          f"{delta:.1f} Hz, {shift:.2f} px", flush=True)
    require(delta <= 200 and shift <= 3.5, "unexpected sky position or receiver offset")
    return dict(utc=instant.isoformat() + "Z", az_deg=az, el_deg=el, reference_hz=want,
                receiver_hz=tuned, delta_hz=delta, marker_error_px=shift)


def run(sim, card, output, lang, name, text):
    root = output / lang
    script = root / (name + ".txt")
    script.write_text(text, encoding="utf-8")
    args = [sim, "-v", "-o", root, "-c", card, "-f", str(START), "FM"]
    if lang == "zh":
        args += ["-l"]
    r = subprocess.run([*args, script], cwd=FW, capture_output=True, timeout=90)
    data = r.stdout.decode("utf-8") + r.stderr.decode("utf-8")
    (root / (name + ".log")).write_text(data, encoding="utf-8")
    require(r.returncode == 0 and data.count("fit: 0 faults") == text.count("\nfit"),
            f"{lang}/{name} run or layout failure\n{data[-900:]}")
    exit_hz = re.findall(r"^app EXIT: hz (\d+) mode 6 ", data, re.M)
    require(len(exit_hz) == 1, f"{name} did not return to radio in FM")
    require(("简体中文" in data) == (lang == "zh"), "language mismatch")
    return int(exit_hz[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="new directory for both languages")
    parser.add_argument("--package", type=Path, required=True, help="unpacked SD package")
    parser.add_argument("--sim", type=Path, default=SIM)
    args = parser.parse_args()
    output, sim = args.out.resolve(), args.sim.resolve()
    output.mkdir(parents=True, exist_ok=False)
    report = {}
    with tempfile.TemporaryDirectory() as work:
        card = Path(work) / "card"
        base = card / "IC-705"
        files = base / "SAT"
        files.mkdir(parents=True)
        for k in ("LANG.TXT", "LANG.FNT"):
            shutil.copyfile(args.package / "IC-705" / k, base / k)
        seed = f"utc {DATE} 14:30:00\npos {LAT} {LON}\nwait 6000\n"
        leave = "ui key EXIT\nwait 1000\n"
        start = "ui touch 438 21\nwait 3000\n"
        title = SCRIPT.read_text(encoding="utf-8").replace("\nshot ", "\nfit\nfit text\nshot ")
        for lang in ("zh", "en"):
            root = output / lang
            root.mkdir()
            rows = report[lang] = []
            for key in ("SATS.TXT", "TLE.TXT"):
                shutil.copyfile(FIX / key, files / key)
            actual = run(sim, card, output, lang, "tour", title)
            rows.append(compare(root / "sat_4_track_later.png", at("14:51:03"), actual))
            # The TRACK switch toggles receive tuning. Selecting a different
            # satellite must switch it off rather than move to another channel.
            slide = f"utc {DATE} 14:47:00\nwait 3000\n"
            inspect = ("ui touch 155 23\nwait 300\nfit text\nshot details.png\n"
                       "ui key EXIT\nwait 300\nfit text\nshot passes.png\n"
                       "ui touch 233 20\nwait 300\nfit text\nshot page-two.png\n"
                       "ui touch 233 20\nwait 300\nfit text\nshot page-one.png\n")
            require(run(sim,card,output,lang,"inspect",seed+slide+inspect+leave)==START,
                    "browsing details or switching pass pages tuned the receiver")
            with Image.open(root/"passes.png") as one, Image.open(root/"page-two.png") as two:
                require(ImageChops.difference(one,two).convert('RGB').crop((185,70,474,216)).getbbox(),"pass page did not change")
            change = "ui touch 222 123\nwait 1000\n"
            end = "fit\nfit text\nshot changed.png\n" + leave
            after = run(sim, card, output, lang, "change", seed+slide+start+change+
                        f"utc {DATE} 14:55:00\nwait 4000\n"+end)
            require(abs(after - expected(at("14:47:06"))[2]) < 200, "selection broke the frequency hold")
            for m in range(41, 54):
                label = f"minute{m}"
                sample = f"utc {DATE} 14:{m}:00\nwait 3000\n" + start
                shot = f"fit\nfit text\nshot {label}.png\n"
                hz = run(sim, card, output, lang, label, seed+sample+shot+leave)
                rows.append(compare(root / (label + ".png"), at(f"14:{m}:06"), hz))
            # Same replay but with an explicit row tap before TRACK.
            sample = f"utc {DATE} 14:47:00\nwait 2500\nui touch 221 85\nwait 500\n" + start
            manual = run(sim, card, output, lang, "picked", seed+sample+
                         "fit\nfit text\nshot picked.png\n"+leave)
            require(manual == rows[7]["receiver_hz"], "auto and manual SO-50 selection differ")
            # A second pass with azimuth above 327.67 degrees exposes signed
            # int16 centidegree wrap. Give this fixture just the SO-50 row.
            (files / "SATS.TXT").write_text("27607 436.795 FM SO-50\n", encoding="ascii")
            north = f"utc {DATE} 16:28:00\nwait 3000\n" + start
            shot = "fit\nfit text\nshot north.png\n"
            hz = run(sim, card, output, lang, "north", seed+north+shot+leave)
            rows.append(compare(root / "north.png", at("16:28:06"), hz))
            require(rows[-1]["az_deg"] > 327.67, "wrong pass for unsigned test")
            # Without a configured downlink, the app must leave the receiver alone.
            (files / "SATS.TXT").rename(base / f"no-{lang}.txt")
            (files / "TLE.TXT").write_text("\n".join(elements()) + "\n", encoding="ascii")
            nofreq = run(sim, card, output, lang, "no-freq", seed+slide+start+
                         "fit\nfit text\nshot no-freq.png\n"+leave)
            require(nofreq == START, "tuned without a configured downlink")
            # Only the labels should change with the selected language.
            if lang == "en":
                images = [Image.open(output / q / "sat_3_track.png").convert("RGB")
                          for q in ("en", "zh")]
                require(ImageChops.difference(*images).crop((183, 45, 404, 250)).getbbox(),
                        "language did not change")
    require(report["en"] == report["zh"], "language changed satellite calculations")
    (output / "track.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    rows = report["en"]
    print(f"PASS. {len(rows)} positions per language. Max difference "
          f"{max(i['delta_hz'] for i in rows):.1f} Hz, {max(i['marker_error_px'] for i in rows):.2f} px.")


if __name__ == "__main__":
    main()
