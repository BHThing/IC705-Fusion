"""Offline rehearsal on temporary directories. Never open a device."""
import contextlib
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib

import fusion_sd as sd


def fake_arm(name, body):
    addr = 0x20700000 if name == sd.BOOT else 0x20100000 if name == sd.APP else 0x20010400
    head = struct.pack("<8s5I", b"IC705SDB", 1, addr, len(body), addr, zlib.crc32(body))
    head += struct.pack("<I", zlib.crc32(head))
    if "/APPS/" in name:
        block = (b"SBXAPP1\0" + Path(name).stem.encode().ljust(16, b"\0")
                 + b"0.1".ljust(16, b"\0") + bytes(4))
        head = head.ljust(64, b"\0") + block + struct.pack("<I", zlib.crc32(block))
    return head.ljust(512, b"\0") + body


def files(root):
    return {f.relative_to(root).as_posix(): f.read_bytes() for f in root.rglob("*") if f.is_file()}


class SDTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.src, self.card, self.bak = [self.tmp / p for p in ("软件", "存储卡", "原备份")]
        self.table = {}
        for rel in sd.REQUIRED | {"IC-705/APPS/SAT.BIN"}:
            f = self.src / rel
            f.parent.mkdir(parents=True, exist_ok=True)
            data = fake_arm(rel, b"dev." + rel.encode()) if rel.endswith(".BIN") else b"language"
            f.write_bytes(data)
            self.table[rel] = sd.checksum(data)
        sd.write_json(self.src / sd.INDEX, {"format": sd.KIND, "files": self.table})
        for rel in (sd.BOOT, sd.APP, "IC-705/APPS/SAT.BIN", "IC-705/LANG.TXT",
                    "IC-705/FPGA.BIN", "IC-705/FPGATEST.BIN", "IC-705/705E140.dat",
                    "IC-705/EEPR705.BIN", "IC-705/PICTURE/PH000001.JPG", "SHACKBOX/CONFIG/WIFI.TXT",
                    "SHACKBOX/SSTV/SSTV0005.BMP", "IC-705/APPS/PERSONAL.BIN"):
            f = self.card / rel
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_bytes(fake_arm(rel, b"old") if rel in (sd.BOOT, sd.APP) else b"kept." + rel.encode())
        self.before = files(self.card)
        quiet = contextlib.redirect_stdout(io.StringIO())
        quiet.__enter__()
        self.addCleanup(quiet.__exit__, None, None, None)

    def cli(self, op, extra=()):
        sd.main([op, "--card", str(self.card), "--package", str(self.src),
                 "--backup", str(self.bak)] + list(extra))

    def test_roundtrip(self):
        for op in ("verify", "status", "install"):
            self.cli(op)
        state = files(self.card)
        for k, v in self.before.items():
            if k not in self.table:
                self.assertEqual(state[k], v)
                self.assertFalse((self.bak / k).exists())
        self.assertTrue(all(sd.checksum(state[k]) == h for k, h in self.table.items()))
        self.cli("stock")
        self.assertFalse((self.card / sd.BOOT).exists())
        self.assertEqual((self.card / sd.OFF).read_bytes(), state[sd.BOOT])
        with self.assertRaises(sd.CardError):
            self.cli("stock")
        self.cli("resume")
        self.assertEqual(state, files(self.card))
        self.cli("restore")
        self.cli("restore")
        self.assertEqual(self.before, files(self.card))

    def test_user_change_protected(self):
        self.cli("install")
        (self.card / "IC-705/LANG.TXT").write_bytes(b"edited")
        want = files(self.card)
        with self.assertRaises(sd.CardError):
            self.cli("restore")
        self.assertEqual(want, files(self.card))

    def test_edited_target_not_deleted(self):
        self.cli("install")
        (self.card / "IC-705/APPS/SSTV.BIN").write_bytes(b"private")
        with self.assertRaises(sd.CardError):
            self.cli("restore")
        self.assertEqual((self.card / "IC-705/APPS/SSTV.BIN").read_bytes(), b"private")

    def test_bad_card_or_nested_backup(self):
        with self.assertRaises(sd.CardError):
            sd.install(self.src, self.card, self.card / "my backup")
        (self.card / sd.BOOT).write_bytes(b"broken")
        want = files(self.card)
        with self.assertRaises(sd.CardError):
            self.cli("install")
        self.assertEqual(want, files(self.card))

    def test_bad_release(self):
        (self.src / sd.APP).write_bytes(b"wrong")
        with self.assertRaises(sd.CardError):
            self.cli("install")
        self.assertEqual(self.before, files(self.card))

    def test_whitelist(self):
        for k in ("IC-705/705E140.dat", "../IC-705/APP.BIN", "IC-705/APPS/FPGA.BIN",
                  "IC-705/APPS/../BOOT.BIN", "SHACKBOX/CONFIG/WIFI.TXT", "/tmp/file"):
            with self.subTest(path=k), self.assertRaises(sd.CardError):
                sd.check_table({**self.table, k: "1" * 64})

    def test_no_overwrite_of_disabled_boot_file(self):
        self.cli("install")
        (self.card / sd.OFF).write_bytes(b"something else")
        want = files(self.card)
        with self.assertRaises(sd.CardError):
            self.cli("stock")
        self.assertEqual(want, files(self.card))

    def test_corrupt_backup(self):
        self.cli("install")
        (self.bak / sd.BOOT).write_bytes(b"broken")
        want = files(self.card)
        with self.assertRaises(sd.CardError):
            self.cli("restore")
        self.assertEqual(want, files(self.card))

    def test_case_insensitive(self):
        (self.card / "IC-705/APPS").rename(self.card / "IC-705/apps")
        (self.card / sd.BOOT).rename(self.card / "IC-705/boot.bin")
        self.cli("install")
        self.assertFalse((self.card / "IC-705/APPS").exists())
        self.cli("restore")
        after = {k.upper(): v for k, v in files(self.card).items()}
        self.assertEqual(after, {k.upper(): v for k, v in self.before.items()})

    def test_symlink(self):
        link = self.card / "IC-705/APPS/SSTV.BIN"
        try:
            link.symlink_to(self.card / "IC-705/EEPR705.BIN")
        except OSError:
            self.skipTest("links not available")
        with self.assertRaises(sd.CardError):
            self.cli("install")
        self.assertEqual((self.card / "IC-705/EEPR705.BIN").read_bytes(), b"kept.IC-705/EEPR705.BIN")

    def test_interruption_install(self):
        orig = sd.atomic
        def fail(p, *args):
            if self.card in p.parents and p.name == "LANG.FNT":
                raise OSError("test: out of space")
            orig(p, *args)
        with patch.object(sd, "atomic", fail), self.assertRaises(sd.CardError):
            self.cli("install")
        self.assertTrue((self.card / sd.HOLD).exists())
        self.assertFalse((self.card / sd.BOOT).exists())
        self.cli("restore")
        self.assertEqual(self.before, files(self.card))

    def test_interruption_restore(self):
        self.cli("install")
        orig = sd.atomic
        def fail(p, *args):
            if p.name == "LANG.TXT":
                raise OSError("test: card removed")
            orig(p, *args)
        with patch.object(sd, "atomic", fail), self.assertRaises(OSError):
            self.cli("restore")
        self.assertFalse((self.card / sd.BOOT).exists())
        self.cli("restore")
        self.assertEqual(self.before, files(self.card))


if __name__ == "__main__":
    unittest.main()
