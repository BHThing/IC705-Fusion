#!/usr/bin/env python3
"""Exercise the unpacked release's own CLI on a disposable directory. Never writes to a real card."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

import lang
import lang_font


def require(ok, what):
    if not ok:
        raise RuntimeError(what)


def hashes(root):
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file()}


def check_font(data, wanted):
    """Read the actual on-card descriptors, code tables and 2-bit ink, independently of the writer."""
    sizes = (12, 14, 16, 18)
    require(len(data) >= 16 + 16 * len(sizes) and len(data) <= lang_font.FILE_MAX, "font length")
    require(struct.unpack_from("<8sII", data) == (b"SBXFONT1", len(data), len(sizes)), "font header")
    require(wanted and not any(0x3040 <= cp <= 0x30ff or 0x31f0 <= cp <= 0x31ff or
                               0xff66 <= cp <= 0xff9f for cp in wanted), "unexpected kana")
    pos = 16 + 16 * len(sizes)
    for i, size in enumerate(sizes):
        desc = struct.unpack_from("<4BHHII", data, 16 + 16 * i)
        px, bpp, height, base, n, pad, bitmap, zero = desc
        require(px == size and bpp == 2 and 0 <= base < height and n == len(wanted)
                and not (pad or zero or bitmap % 4), f"font face {size}")
        table = pos + 8 * n
        buf = table + ((2 * n + 3) & ~3)
        require(buf + bitmap <= len(data), f"font bounds {size}")
        codes = struct.unpack_from(f"<{n}H", data, table)
        require(codes == tuple(wanted), f"font code points {size}")
        end = 0
        for j, cp in enumerate(codes):
            bits, w, h = struct.unpack_from("<IBB", data, pos + j * 8)
            offset, advance = bits & 0xfffff, bits >> 20
            limit = offset + (w * h * bpp + 7) // 8
            require(end <= offset < limit <= bitmap and advance
                    and any(data[buf+offset:buf+limit]), f"missing bitmap {size} U+{cp:04X}")
            end = limit
        pos = buf + bitmap
    require(pos == len(data), "trailing font data")
    print(f"Font: {len(wanted)} required glyphs, {len(sizes)*len(wanted)} nonempty bitmaps.")


def test(archive, previous):
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        stage, card, backup = base / "stage", base / "test-card", base / "old"
        stage.mkdir()
        with zipfile.ZipFile(archive) as z:
            require(z.testzip() is None, "corrupt ZIP")
            require(len(z.namelist()) == len(set(z.namelist())), "duplicate names")
            for name in z.namelist():
                path = Path(name)
                require(not path.is_absolute() and ".." not in path.parts and "\\" not in name
                        and ":" not in name and path.suffix.casefold() != ".dat", name)
            z.extractall(stage)
        (pkg,) = stage.iterdir()
        table = json.loads((pkg / "FUSION-SHA256.json").read_text())["files"]
        payload = {"IC-705/" + p: h for p, h in hashes(pkg / "IC-705").items()}
        require(payload == table and len(payload) == 48, "unexpected file list")
        shipped = pkg / "IC-705/LANG.TXT"
        full = Path(__file__).resolve().parents[1] / "src/ui/lang/zh.txt"
        english = dict(lang.load_english())
        zh = lang.read(full.read_bytes(), english)
        small = lang.read(shipped.read_bytes(), english)
        require(small.used_by_radio and not small.bad and not small.unknown and
                small.entries.get("LANG_NAME") == "简体中文" and set(zh.entries) == set(english),
                "language")
        require(small.used < zh.used and shipped.stat().st_size < full.stat().st_size,
                "expected compact SD translation")
        require({**english, **small.entries} == zh.entries and
                all(t != english[k] for k, t in small.entries.items()), "language fallback")
        require(all(ord(c) in lang_font.BUILTIN or c == "\n" for t in english.values() for c in t),
                "English needs non-builtin glyphs")
        chars = lang_font.used_chars(full)
        require(chars == lang_font.used_chars(shipped), "changed font coverage")
        check_font(shipped.with_suffix(".FNT").read_bytes(), chars)
        if previous is None:
            print(f"PASS. {len(zh.entries)} language keys, {len(small.entries)} overrides. No install test.")
            return
        for r in ["README-zh.md", "licenses/THIRD_PARTY_NOTICES.txt",
                  "licenses/OFL-Noto-CJK-SC.txt", "fusion_cache.py"]:
            require((pkg / r).is_file(), r)

        def cli(action, save=False, ok=True):
            cmd = [sys.executable, "-B", str(pkg / "fusion_sd.py"), action]
            if action != "verify":
                cmd += ["--card", str(card)]
            if save:
                cmd += ["--backup", str(backup)]
            result = subprocess.run(cmd, capture_output=True, cwd=base, encoding="utf-8")
            require((result.returncode == 0) == ok, (action, result.stdout, result.stderr))
            print(action, (result.stdout + result.stderr).strip())

        cli("verify")
        card.mkdir()
        cli("install", save=True, ok=False)
        require(not backup.exists() and not list(card.iterdir()), "stock-only card was touched")
        # Only known program paths are read from the reference tree.
        for rel in table:
            src = previous / rel
            if src.is_file() and not src.is_symlink() and "LANG." not in rel:
                (card / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(src, card / rel)
        sentinel = ["SHACKBOX/CONFIG/SETTINGS.BIN", "IC-705/PICTURE/PH000011.JPG",
                    "SHACKBOX/SSTV/SSTV0001.BMP", "SHACKBOX/LOGS/LOG.TXT", "IC-705/FPGA.BIN",
                    "IC-705/FPGATEST.BIN", "IC-705/APPS/LOCAL.BIN", "IC-705/LANG.TXT"]
        for rel in sentinel:
            f = card / rel
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_bytes(b"synthetic " + rel.encode())
        initial = hashes(card)
        cli("status")
        cli("install", save=True)
        require(hashes(card) == initial | table, "unexpected install result")
        cli("status")
        cli("stock")
        disabled = initial | table
        disabled["IC-705/FUSBOOT.OFF"] = disabled.pop("IC-705/BOOT.BIN")
        require(hashes(card) == disabled, "stock selection")
        cli("restore", save=True, ok=False)
        cli("resume")
        require(hashes(card) == initial | table, "resume")
        # A photograph saved after installation must survive restore as well.
        new_pic = "IC-705/PICTURE/PH000012.JPG"
        (card / new_pic).write_bytes(b"new test photo")
        expected = initial | {new_pic: hashlib.sha256(b"new test photo").hexdigest()}
        cli("restore", save=True)
        require(hashes(card) == expected, "rollback differs from original")
        cli("restore", save=True)
        require(hashes(card) == expected, "restoring twice changed the card")
        print(f"PASS. All {len(table)} files verified. {len(expected)} original or user files "
              "matched after install, stock, resume, restore, repeated restore.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("archive", type=Path)
    p.add_argument("previous", type=Path, nargs="?", help="reference SD root with IC-705/BOOT.BIN and APP.BIN")
    p.add_argument("--language-only", action="store_true", help="inspect the packed translations and glyphs only")
    args = p.parse_args()
    if args.language_only != (args.previous is None):
        p.error("supply either a reference SD root or --language-only")
    test(args.archive, args.previous)
