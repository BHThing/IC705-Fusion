#!/usr/bin/env python3
"""Offline tests of the host satellite preparer. Use the same historical card as SAT-sim."""
from __future__ import annotations

import contextlib
import datetime as dt
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import fusion_sat as sat


BASE = Path(__file__).resolve().parents[1] / "sim/card/IC-705/SAT"
TLE = (BASE / "TLE.TXT").read_bytes()
TABLE = (BASE / "SATS.TXT").read_bytes()
NOW = dt.datetime(2026, 12, 16, 20, tzinfo=sat.UTC)
SO = b"27607 436.795 FM SO-50\n"
RECORDS = TLE.decode("ascii").splitlines()
N = next(i for i, t in enumerate(RECORDS) if t.startswith("1 27607"))
A, B = RECORDS[N:N+2]


def edit(text, start, replacement):
    new = text[:start] + replacement + text[start+len(replacement):68]
    assert len(new) == 68
    total = sum(new.count(str(i))*i for i in range(10)) + new.count("-")
    return new + str(total % 10)


def pair(first=A, second=B):
    return f"{first}\n{second}\n".encode("ascii")


class CardTests(unittest.TestCase):
    def test_roundtrip(self):
        items = sat.channels(TABLE, [])
        self.assertEqual(len(items), 9)
        raw, cfg, report = sat.prepare(TLE, items, NOW, "offline")
        self.assertEqual(sat.channels(cfg, []), items)
        self.assertEqual(len(raw.splitlines()), 24)
        self.assertIn("8 颗卫星", report)
        self.assertIn("2026-12-", report)
        self.assertLessEqual(len(raw), 48*1024)
        self.assertLessEqual(len(cfg), 8*1024)
        self.assertEqual(sat.prepare(raw, items, NOW, "offline"), (raw, cfg, report))

    def test_frequencies(self):
        self.assertEqual(sat.channels(SO, [])[0].hz, 436795000)
        for val, hz in [("145.9505", 145950500), ("436.795001", 436795001),
                        ("400", 400000000), ("0.03", 30000)]:
            row = f"00001 {val} uSb".encode()
            self.assertEqual(sat.channels(row, []), [sat.Channel(1, hz, "USB", "1")])

    def test_selection(self):
        self.assertEqual(len(sat.channels(TABLE, ["25544"])), 2)
        voice = sat.channels(TABLE, ["iss VOICE"])
        self.assertEqual(voice, [sat.Channel(25544, 145800000, "FM", "ISS voice")])
        self.assertEqual(sat.channels(TABLE, ["07530"]), sat.channels(TABLE, ["7530"]))
        self.assertEqual(len(sat.channels(TABLE, ["25544", "27607", "SO-50"])), 3)
        with self.assertRaises(sat.DataError):
            sat.channels(TABLE, ["no match"])

    def test_table_errors(self):
        for row in [b"", b"# comment\n", b"0 435 FM", b"1 0 FM", b"1 200 FM",
                    b"1 399 FM", b"1 470 FM", b"1 145.1234567 FM", b"1 1e2 FM",
                    b"1 145 DMR", b"xx 145 USB", b"1 145 FM Long long name 12345",
                    b"1 144 FM hello\n2 435 FM HELLO", b"1 144 FM a\n1 144 FM b",
                    b"999999 145 FM", b"1 145 FM name\tname"]:
            with self.subTest(row=row), self.assertRaises(sat.DataError):
                sat.channels(row, [])
        rows = b"".join(f"{n} 145.8 FM\n".encode() for n in range(1, 26))
        with self.assertRaises(sat.DataError):
            sat.channels(rows, [])
        self.assertEqual(len(sat.channels(rows, ["2"])), 1)

    def test_bad_or_missing_pairs(self):
        wrong = A[:68] + str((int(A[-1])+1) % 10)
        for bad in [b"", b"<html>not a TLE</html>", b"\xff", A.encode(), pair(wrong),
                    pair(A[:-1]), pair(A, B[:-5]), pair(A, edit(B, 2, "25353")),
                    pair(edit(A, 20, "000")), pair(edit(A, 20, "366")),
                    pair(edit(A, 53, "a")), pair(A, edit(B, 8, "234.1250")),
                    pair(A, edit(B, 17, "360.0000")), pair(A, edit(B, 26, "x")),
                    pair(A, edit(B, 52, "00.00000000")), pair(edit(A, 2, "I9999"))]:
            with self.subTest(sample=bad[:25]), self.assertRaises(sat.DataError):
                sat.prepare(bad, sat.channels(SO, []), NOW, "invalid")
        with self.assertRaises(sat.DataError):
            sat.prepare(pair(), sat.channels(TABLE, []), NOW, "missing")

    def test_epoch(self):
        t = sat.tle_pair(A, B)
        self.assertEqual(t.epoch, dt.datetime(2026, 12, 16, tzinfo=sat.UTC)
                         + dt.timedelta(microseconds=int(A[24:32])*864))
        for instant in [t.epoch, t.epoch-dt.timedelta(days=1), t.epoch+dt.timedelta(days=7)]:
            self.assertIn(27607, sat.elements(pair(), {27607}, instant)[0])
        delta = dt.timedelta(microseconds=1)
        for bad in [t.epoch-dt.timedelta(days=1)-delta, t.epoch+dt.timedelta(days=7)+delta,
                    NOW.replace(tzinfo=None)]:
            with self.assertRaises(sat.DataError):
                sat.prepare(pair(), sat.channels(SO, []), bad, "invalid")
        self.assertEqual(sat.tle_pair(edit(A, 18, "24366"), B).epoch.day, 31)

    def test_dedup(self):
        later = edit(A, 20, "351")
        raw, _, report = sat.prepare(pair()+pair(later)+pair()+pair(A[:-3]),
                                     sat.channels(SO, []), NOW, "duplicate")
        self.assertEqual(raw.splitlines()[1], later.encode())
        self.assertIn("跳过 1 个", report)
        self.assertEqual(len(raw.splitlines()), 3)

    def test_alpha5(self):
        self.assertEqual(sat.tle_id("A0001"), 100001)
        self.assertEqual(sat.tle_id("J0001"), 180001)
        self.assertEqual(sat.tle_id("Z9999"), 339999)
        for value in ["O3333", "I0001", "----4", "A002", "0"]:
            with self.assertRaises(sat.DataError):
                sat.tle_id(value)
        self.assertEqual(sat.tle_pair(edit(A, 2, "A0001"), edit(B, 2, "A0001")).number, 100001)

    def test_directory(self):
        raw, cfg, report = sat.prepare(TLE, sat.channels(TABLE, []), NOW, "file")
        with tempfile.TemporaryDirectory() as work:
            out = Path(work)/"out"
            sat.publish(out, raw, cfg, report)
            for name, data in [("SATS.TXT", cfg), ("TLE.TXT", raw)]:
                self.assertEqual((out/"IC-705/SAT"/name).read_bytes(), data)
            self.assertEqual((out/"CHECK.zh.txt").read_text(encoding="utf-8"), report)
            with self.assertRaises(sat.DataError):
                sat.publish(out, b"new", b"new", "new")
            self.assertEqual((out/"IC-705/SAT/TLE.TXT").read_bytes(), raw)

    def test_failed_publish(self):
        with tempfile.TemporaryDirectory() as work:
            out = Path(work)/"out"
            with patch.object(Path, "read_bytes", return_value=b"damaged"):
                with self.assertRaises(sat.DataError):
                    sat.publish(out, b"one", b"two", "report")
            self.assertEqual(list(Path(work).iterdir()), [])

    def test_bounded_input(self):
        self.assertEqual(sat.bounded(io.BytesIO(b"abc"), 3), b"abc")
        for value in [b"", b"abcd", b"a\x00b"]:
            with self.assertRaises(sat.DataError):
                sat.bounded(io.BytesIO(value), 3)
        with self.assertRaises(sat.DataError):
            sat.DirectHTTPS().redirect_request()

    def test_no_fetch_on_invalid_arguments(self):
        with tempfile.TemporaryDirectory() as work, patch.object(sat, "fetch") as fetch:
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(sat.main(["--source", "amsat", "--out", work]), 1)
                self.assertEqual(sat.main(["--source", "amsat", "--check", "--only", "nope"]), 1)
            fetch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
