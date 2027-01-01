#!/usr/bin/env python3
"""Offline cache tests. FUSION_CACHE_READER can name the linked C/Rust probe."""
import contextlib
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from urllib.parse import unquote

import fusion_cache as fc

NOW = 1798431637                     # 2026-12-28 04:20:37 UTC
GRID = "OM80AA"
SITE = (300, 1160)
CENTER = (30020833, 116041667)
HOURLY = NOW // 3600 * 3600
DAY = NOW // 86400 * 86400


def solar():
    bands = "".join(f'<band name="{f}" time="{t}">{g}</band>'
                    for t in ("night", "day")
                    for f, g in zip(fc.FREQ, ("Fair", "Good", "Poor", "Good")))
    return (f'<solar><solardata><source>N0NBH</source><updated>28 Dec 2026 0419 GMT</updated>'
            f'<solarflux>103</solarflux><sunspots>61</sunspots><aindex>5</aindex><kindex>1</kindex>'
            f'<calculatedconditions>{bands}</calculatedconditions></solardata></solar>').encode()


def meteo():
    return dict(latitude=30, longitude=116, elevation=15, utc_offset_seconds=0)


def forecast():
    c = dict(zip(fc.WX_CURRENT.split(","), (9.6, 44, 8.5, 0, 1025.0, 4.7, 152, 15.1)))
    d = {k: [v]*4 for k, v in zip(fc.WX_DAILY.split(","), (2, 14, -3.1, 21, 17.6, 212))}
    h = {k: [v]*12 for k, v in zip(fc.WX_HOUR.split(","), (10.4, 20, 1, 15.6, 234))}
    d["time"] = [DAY + 86400*i for i in range(4)]
    h["time"] = [HOURLY + 3600*i for i in range(12)]
    return dict(**meteo(), current=dict(c, time=NOW-30), daily=d, hourly=h)


def layers():
    a = dict(surface_pressure=[1013.2]*6, temperature_2m=[20]*6,
             relative_humidity_2m=[60]*6, time=[HOURLY + 3600*i for i in range(6)])
    for p in fc.LEVELS:
        for f, v in zip(fc.FIELDS, (19.8, 61, 110 + (1000 - p) * 10)):
            a[f"{f}_{p}hPa"] = [v]*6
    return dict(**meteo(), hourly=a)


def spot(tx="N1AAA", rx="N2BBB", send="OM60AA12", receive="OM80aa00AA", hz=432174000, when=NOW-30):
    return (f'<receptionReport mode="FT8" receiverCallsign="{rx}" senderCallsign="{tx}" '
            f'frequency="{hz}" receiverLocator="{receive}" senderLocator="{send}" '
            f'flowStartSeconds="{when}" sNR="-8" />').encode()


def psk(*rows):
    return (b'<?xml version="1.0"?>\n<receptionReports >\n<lastSequenceNumber value="123"/>'
            + b"\n".join(rows) + b"\n</receptionReports>\n")


def fixtures():
    return {fc.HF: solar(),
            fc.weather_url(CENTER): json.dumps(forecast()).encode(),
            fc.profile_url(SITE): json.dumps(layers()).encode(),
            fc.spots_url(SITE): f"50\t5\t3\t2\t900\t{NOW-600}\t2\n144\t1\t1\t0\t10\t{NOW}\t0\n".encode(),
            fc.PSK: psk(spot(), spot(), spot(tx="N3CCC"), spot(rx="N4DDD"), spot(hz=144174000))}


class Sync(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.card = Path(tmp.name)
        (self.card / "IC-705").mkdir()
        self.cfg = self.card / "SHACKBOX" / "CONFIG"
        self.data = fixtures()
        self.urls = []
        self.log = io.StringIO()

    def fetch(self, url):
        self.urls.append(url)
        return self.data[url]

    def sync(self, name="all", grid=GRID, now=NOW, get=None):
        with contextlib.redirect_stdout(self.log):
            fc.sync(self.card, name, grid, get or self.fetch, now)

    def test_grid(self):
        self.assertEqual(fc.grid_center(GRID.lower()), CENTER)
        self.assertEqual(fc.coordinates(CENTER), SITE)
        self.assertEqual(fc.grid_center("ON80"), (40500000, 117000000))
        self.assertEqual(fc.grid_center("AA00AA00"), (-89997917, -179995833))
        self.assertEqual(fc.grid_center("RR99XX99"), (89997917, 179995833))
        for bad in ("", "A", "A123", "ZZ99aa", "OM80AY", "a" * 999, "../../"):
            with self.assertRaises(fc.CardError):
                fc.grid_center(bad)
        with self.assertRaises(fc.CardError):
            self.sync(grid=None)
        with self.assertRaises(fc.CardError):
            self.sync(now=0)
        self.assertFalse(self.urls)

    def test_precision(self):
        self.assertIn("latitude=30.02&longitude=116.04", fc.weather_url(CENTER))
        self.assertIn("latitude=-30.01&longitude=0&", fc.weather_url((-30_005_000, -4200)))
        self.assertIn("latitude=30.0&longitude=116.0", fc.profile_url(SITE))
        q = unquote(fc.spots_url(SITE))
        self.assertIn("rx_lon,rx_lat,116,30", q)
        self.assertIn("tx_lon,tx_lat,116,30", q)
        self.assertIn("band IN (50,144,432,1,5)", q)
        self.assertNotIn(GRID, "".join(self.data))
        self.assertTrue(all(k.startswith("https://") for k in self.data))
        with self.assertRaises(fc.CardError):
            fc.get("http://www.hamqsl.com/solarxml.php")

    def test_all_and_rate_limits(self):
        self.sync()
        self.assertEqual(len(self.urls), 5)
        self.assertEqual(set(self.urls), set(self.data))
        for name, magic, size in (("WEATHER", b"SBWX", 3164), ("VUPROP", b"SVU3", 188), ("HFPROP", b"SHF1", 36)):
            self.assertIsNotNone(fc.old_record(self.cfg / (name + ".BIN"), magic, size))
        self.sync(now=NOW+899)
        self.assertEqual(len(self.urls), 5)
        self.sync(now=NOW+900)
        self.assertEqual(self.urls[5:], [fc.spots_url(SITE), fc.PSK])
        self.assertEqual(len(list(self.cfg.glob("*"))), 3)
        self.assertEqual(list((self.card/"IC-705").iterdir()), [])

    @unittest.skipUnless(os.getenv("FUSION_CACHE_READER"), "use make fusion-check to include the radio readers")
    def test_radio_readers(self):
        self.sync()
        output = subprocess.check_output([os.environ["FUSION_CACHE_READER"]], cwd=self.cfg, text=True)
        self.assertIn("HF SFI=103", output)
        self.assertIn("T=96/10 C, days=4, hours=12", output)

    def test_solar_validation(self):
        self.sync("hf", None)
        self.assertEqual(self.urls, [fc.HF])
        for bad in (b"<!DOCTYPE html>", solar().replace(b"103", b"9999"),
                    solar().replace(b"GMT", b"CST"), solar().replace(b"Good", b"Dx"),
                    solar().replace(b"N0NBH", b"X"), solar().replace(b"0419", b"0020")):
            with self.assertRaises(fc.NET_ERRORS):
                fc.hf_record(bad, NOW)

    def test_solar_error_rate_limit_and_race(self):
        self.sync("hf")
        p = self.cfg / "HFPROP.BIN"
        old = p.read_bytes()
        self.data[fc.HF] = b"bad"
        with self.assertRaises(fc.CardError):
            self.sync("hf", now=NOW+3600)
        kept = fc.old_record(p, b"SHF1", 36)
        self.assertEqual(old[8:-4], kept[8:-4])
        self.assertEqual(struct.unpack_from("<I", kept, 4)[0], NOW+3600)
        self.sync("hf", now=NOW+7199)
        self.assertEqual(len(self.urls), 2)
        def change(url):
            p.write_bytes(b"other writer")
            return solar().replace(b"0419", b"0619")
        with self.assertRaises(fc.CardError):
            self.sync("hf", now=NOW+7200, get=change)
        self.assertEqual(p.read_bytes(), b"other writer")

    def test_independent_sources(self):
        self.data[fc.spots_url(SITE)] = b"invalid"
        with self.assertRaises(fc.CardError):
            self.sync()
        vu = fc.old_record(self.cfg/"VUPROP.BIN", b"SVU3", 188)
        self.assertEqual(struct.unpack_from("<I", vu, 16)[0], 0)
        self.assertEqual(struct.unpack_from("<I", vu, 120)[0], HOURLY)
        self.assertTrue((self.cfg/"WEATHER.BIN").is_file())
        self.assertTrue((self.cfg/"HFPROP.BIN").is_file())

    def test_spots_and_tropo(self):
        self.assertEqual(fc.refractivity(10132, 200, 600), 329416)
        self.assertEqual(fc.spots(b"", NOW), bytes(100))
        row = fc.spots(f"1\t12\t4\t1\t1500\t{NOW}\t1\n5\t2\t1\t0\t1499\t{NOW}\t0\n".encode(), NOW)
        self.assertEqual(struct.unpack_from("<4IHH", row, 60), (NOW, 12, 4, 1, 1500, 1))
        self.assertEqual(struct.unpack_from("<4IHH", row, 80), (NOW, 2, 1, 0, 1499, 0))
        for line in ("1\t1\t1\t1\t1499", "5\t1\t1\t0\t1500", "144\t3\t1\t1\t299", "50\t3\t1\t0\t501", "432\t0\t0\t0\t0",
                     "432\t1\t1\t2\t300", "100\t1\t1\t0\t40"):
            with self.assertRaises(fc.NET_ERRORS):
                fc.spots(f"{line}\t{NOW}\t1\n".encode(), NOW)
        for key in ("latitude", "elevation", "utc_offset_seconds"):
            j = layers()
            j[key] = 10000
            with self.assertRaises(fc.NET_ERRORS):
                fc.profile(json.dumps(j), SITE, NOW)

    def test_distance_rounding(self):
        for a, b, km in (
            ((86104166, -958334), (70729166, 97541666), 2247),
            ((50145833, -117291667), (35520833, 102625000), 9715),
            ((604166, -11458334), (34312500, 131625000), 14552),
            ((0, 0), (0, 0), 0),
            ((-80020834, 179958333), (-80020834, -179958334), 2),
        ):
            self.assertEqual(fc.km_between(a, b), km)

    def test_digital(self):
        self.assertNotIn("callsign", fc.PSK.lower())
        self.assertNotIn("locator", fc.PSK.lower())
        pair = fc.digital(self.data[fc.PSK], SITE, NOW)
        for start, expected in ((0, (1, 1, 1, 1)), (20, (4, 3, 3, 2))):
            t, n, pairs, far, km, rx = struct.unpack_from("<4IHH", pair, start)
            self.assertEqual((n, pairs, far, rx), expected)
            self.assertEqual(t, NOW-30)
            self.assertIn(km, (384, 385, 386))
        self.assertEqual(fc.digital(self.data[fc.PSK], (500, 60), NOW), bytes(40))
        excluded = psk(spot(hz=14074000), spot(hz=440000000), spot(hz=148000000),
                       spot(send="JO02AA"), spot(send="OM60AA0Z"), spot(receive="OM80AA00ZY"),
                       spot(send="OM80AA"), spot(tx="N2BBB"), spot(when=NOW+301),
                       spot(when=NOW-7201), spot(rx=""), spot(rx="N1ABC"*4))
        self.assertEqual(fc.digital(excluded, SITE, NOW), bytes(40))
        self.assertEqual(fc.digital(psk(spot(hz=144000000), spot(hz=430000000)), SITE, NOW)[:20],
                         pair[:20])
        for bad in (b"<!DOCTYPE html>", b'<receptionReports><error/></receptionReports>',
                    psk(spot())[:-15], psk(*[spot()]*513), psk()+b" "*fc.PSK_BYTES):
            with self.assertRaises(fc.NET_ERRORS):
                fc.digital(bad, SITE, NOW)

    def test_gaps_in_pressure_levels(self):
        j = layers()
        def gradient():
            return struct.unpack("<I6h", fc.profile(json.dumps(j).encode(), SITE, NOW))[1:]
        baseline = gradient()
        j["hourly"]["geopotential_height_750hPa"] = [None]*6
        self.assertEqual(gradient(), baseline)
        j["hourly"]["relative_humidity_2m"][1] = None
        self.assertEqual(gradient()[1], fc.NODATA)
        self.assertEqual(gradient()[2:], baseline[2:])
        j["hourly"]["temperature_2m"] = [None]*6
        with self.assertRaises(fc.CardError):
            gradient()

    def test_receiver_count_and_outliers(self):
        for band, km, rx in ((50, 12001, 1), (144, 3001, 1), (432, 2001, 1),
                             (432, 19353, 1), (432, 201, 0), (144, 500, 3)):
            with self.assertRaises(fc.NET_ERRORS):
                fc.spots(f"{band}\t9\t3\t2\t{km}\t{NOW}\t{rx}\n".encode(), NOW)

    def test_psk_rate_and_errors(self):
        self.sync("vu")
        path = self.cfg / "VUPROP.BIN"
        old = path.read_bytes()
        self.assertFalse(any(c in old for c in (b"N1AAA", b"N2BBB", b"N4DDD")))
        self.data[fc.PSK] = b"<error/>"
        with self.assertRaises(fc.CardError):
            self.sync("vu", now=NOW+900)
        new = fc.old_record(path, b"SVU3", 188)
        self.assertEqual(new[140:-4], old[140:-4])
        self.assertEqual(struct.unpack_from("<I", new, 136)[0], NOW+900)
        self.sync("vu", now=NOW+1000)
        self.assertEqual(self.urls.count(fc.PSK), 2)
        def moved(url):
            self.urls.append(url)
            if url.startswith(fc.WSPR):
                return b""
            j = layers()
            j.update(latitude=32.0, longitude=116.0)
            return json.dumps(j).encode()
        self.sync("vu", grid="OM82AA", now=NOW+1001, get=moved)
        self.assertEqual(self.urls.count(fc.PSK), 2)
        self.assertEqual(path.read_bytes()[140:-4], bytes(44))

    def test_upgrade_v2(self):
        self.sync("vu")
        path = self.cfg/"VUPROP.BIN"
        original = path.read_bytes()
        path.write_bytes(fc.seal(b"SVU2" + original[4:136]))
        self.sync("vu", now=NOW+60)
        upgraded = fc.old_record(path, b"SVU3", 188)
        self.assertEqual(upgraded[16:120], bytes(104))
        self.assertEqual(upgraded[120:136], original[120:136])
        self.assertEqual(upgraded[144:184], original[144:184])
        self.assertEqual(self.urls[-1], fc.PSK)

    def test_do_not_clobber_unknown_and_nws(self):
        self.cfg.mkdir(parents=True)
        path = self.cfg / "WEATHER.BIN"
        for b in (b"bad", fc.seal(b"SBWX\x01" + bytes(3155)), fc.seal(b"SBWX\x03" + bytes(3155))):
            path.write_bytes(b)
            with self.assertRaises(fc.CardError):
                self.sync("weather")
            self.assertEqual(path.read_bytes(), b)
        self.assertFalse(self.urls)

    def test_reject_stale_or_wrong_place(self):
        for key in ("time", "hour", "longitude", "humidity", "pressure"):
            j = forecast()
            if key == "time":
                j["current"]["time"] -= 86400
            elif key == "hour":
                j["hourly"]["time"][8] += 1
            elif key == "longitude":
                j["longitude"] = -110
            elif key == "humidity":
                j["current"]["relative_humidity_2m"] = 110
            else:
                j["current"]["surface_pressure"] = 2000
            with self.assertRaises(fc.CardError):
                fc.weather(json.dumps(j), CENTER, NOW)

    def test_card_paths(self):
        ok = self.card / "IC-705"
        ok.rename(self.card/"other")
        with self.assertRaises(fc.CardError):
            self.sync()
        (self.card/"other").rename(ok)
        if os.name == "posix":
            (self.card/"SHACKBOX").symlink_to(ok, target_is_directory=True)
            with self.assertRaises(fc.CardError):
                self.sync()
            self.assertFalse(list(ok.iterdir()))
        self.assertFalse(self.urls)


if __name__ == "__main__":
    unittest.main()
