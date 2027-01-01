#!/usr/bin/env python3
"""Build a Chinese development card update. No radio, firmware package, hook or FPGA input."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

import fusion_sd as sd
import lang as catalog
import release

TOOLS = Path(__file__).resolve().parent
FW = TOOLS.parent
SRC = FW / "src"
ROOT = FW.parent
BUILD = SRC / "build"
sys.path.insert(0, str(FW))
from build import APPS  # noqa: E402  (metadata only, do not call the upstream packager)

TARGET = "armv7a-none-eabihf"
LICENSES = {
    "LICENSE": FW / "LICENSE",
    "LICENSE-library": ROOT / "LICENSE",
    "NOTICE.md": FW / "NOTICE.md",
    "THIRD_PARTY_NOTICES.txt": FW / "THIRD_PARTY_NOTICES.txt",
    "OFL-Noto-CJK-SC.txt": TOOLS / "fonts/OFL-Noto-CJK-SC.txt",
    "OFL-SourceHanSansCN.txt": TOOLS / "fonts/OFL-SourceHanSansCN.txt",
    "LICENSES.md": FW / "docs/LICENSES.md",
    "FREEDV.md": FW / "docs/FREEDV.md",
}


def run(args, env=None):
    cmd = [str(x) for x in args]
    print("+", *cmd, flush=True)
    subprocess.run(cmd, check=True, cwd=ROOT, env=env)


def build(jobs):
    env = dict(os.environ)
    env["CARGO_TARGET_DIR"] = str(ROOT / "target")
    env["SBX_MODES_LIB"] = str(ROOT / "target" / TARGET / "release/libshackbox_modes.a")
    run(["cargo", "build", "--release", "--locked", "-p", "shackbox-ffi", "--target", TARGET], env)
    run(["make", "-C", SRC, "-j" + str(jobs), "all", "apps"], env)
    run([sys.executable, TOOLS / "test_fusion_arm.py"], env)
    run([sys.executable, TOOLS / "test_page_language.py", "--compiler"], env)
    run([sys.executable, TOOLS / "sharc/build_dsp.py"], env)


def inputs():
    items = [
        ("BOOT.BIN", BUILD / "BOOT.BIN", True),
        ("APP.BIN", BUILD / "app/APP.BIN", True),
        ("DSPPROG.BIN", BUILD / "dsp/DSPPROG.BIN", True),
        ("WORLD.MAP", FW / "card/WORLD.MAP", True),
    ] + [("APPS/" + name, BUILD / "apps" / name, True) for name, _, _ in APPS]
    items += [("licenses/" + name, path, False) for name, path in LICENSES.items()]
    items += [(s, TOOLS / s, False) for s in ("fusion_cache.py", "fusion_sd.py", "fusion_sat.py")]
    items += [("README-zh.md", FW / "docs/FUSION-P2.zh.md", False),
              ("SSTV-28.csv", FW / "docs/FUSION-SSTV-28.csv", False),
              ("SATS.TXT", FW / "docs/sat/SATS.TXT", False)]
    problems = release.check(items)
    sd.require(not problems, "\n".join(problems))
    return items


def chinese_font(path, tmp):
    """A distribution's Noto collection usually defaults to the Japanese face."""
    with path.open("rb") as f:
        if f.read(4) != b"ttcf":
            return path
    try:
        from fontTools.ttLib import TTCollection
    except ImportError as exc:
        raise sd.CardError("TTC needs fonttools, or supply NotoSansCJKsc-Regular.otf") from exc
    with TTCollection(path, lazy=True) as collection:
        for font in collection.fonts:
            if font["name"].getDebugName(6) == "NotoSansCJKsc-Regular":
                face = Path(tmp) / "NotoSansCJKsc-Regular.otf"
                font.save(face)
                return face
    raise sd.CardError("collection lacks NotoSansCJKsc-Regular")


def compact_chinese(full):
    """Keep the maintainable source complete. On SD store only overrides.

    The firmware already uses the matching English string for absent keys.
    Test that behaviour on *every* key before writing the smaller file.
    """
    english = dict(catalog.load_english())
    zh = catalog.read(full, english)
    sd.require(zh.used_by_radio and not zh.bad and zh.entries.keys() == english.keys(),
               "incomplete Simplified Chinese source")
    sd.require(zh.entries["LANG_NAME"] == "简体中文", "wrong language")
    out = "".join(f"{key}={catalog.escape(text)}\n" for key, text in zh.entries.items()
                  if text != english[key]).encode("utf-8")
    small = catalog.read(out, english)
    sd.require(small.used_by_radio and not small.bad and
               dict(english, **small.entries) == zh.entries, "changed translation")
    print(f"Chinese: {len(zh.entries)} keys, {len(small.entries)} overrides, "
          f"{len(full)} -> {len(out)} SD bytes, {zh.used} -> {small.used} bytes of app text")
    return out


def stage(where, font):
    for name, source, on_card in inputs():
        dest = where / sd.BASE / name if on_card else where / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
    lang = where / sd.BASE / "LANG.TXT"
    full = SRC / "ui/lang/zh.txt"
    run([sys.executable, TOOLS / "lang.py", "gen", "--check"])
    run([sys.executable, TOOLS / "kit_language.py", "--check"])
    run([sys.executable, TOOLS / "lang.py", "check", full])
    lang.write_bytes(compact_chinese(full.read_bytes()))
    with tempfile.TemporaryDirectory() as temp:
        run([sys.executable, TOOLS / "lang_font.py", chinese_font(font, temp),
             lang, lang.with_suffix(".FNT"), "--sizes", "12,14,16,18", "--bpp", "2"])
    hashes = {p.relative_to(where).as_posix(): sd.checksum(sd.read(p))
              for p in (where / sd.BASE).rglob("*") if p.is_file()}
    sd.require(len(hashes) == len(APPS) + len(sd.CORE), "unexpected card contents")
    sd.write_json(where / sd.INDEX, {"format": sd.KIND, "files": hashes})
    sd.package(where)
    check = (TOOLS / "fusion_sd_check.html").read_text(encoding="utf-8")
    ordered = sorted(hashes, key=lambda x:(x.startswith("IC-705/APPS/"), x))
    table = {k.removeprefix("IC-705/"):[(where/k).stat().st_size,hashes[k]] for k in ordered}
    sd.require(len(table)==48 and check.count("__P2_CHECK_TABLE__")==1,"SD check template mismatch")
    (where/"IC705-P2-Check.html").write_text(check.replace("__P2_CHECK_TABLE__",json.dumps(table)),encoding="utf-8")
    quick = (FW/"docs/FUSION-P2-Quick.zh.txt").read_text(encoding="utf-8")
    (where/"START-HERE.txt").write_bytes(quick.replace("\n","\r\n").encode("utf-8-sig"))
    print("Verified", len(hashes), "SD files (including", len(APPS), "apps).")


def archive(where):
    target = where.with_name(where.name + ".zip")
    with zipfile.ZipFile(target, "x") as z:
        for p in sorted(where.rglob("*"),key=lambda x: (x.relative_to(where).as_posix()==sd.BOOT,x)):
            if p.is_file():
                info = zipfile.ZipInfo(where.name + "/" + p.relative_to(where).as_posix(),
                                       date_time=(2026,12,29,0,0,0))
                info.create_system = 3
                info.external_attr = 0o100644 << 16
                z.writestr(info, p.read_bytes(), compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(target) as z:
        sd.require(z.testzip() is None, "corrupt ZIP")
    print(sd.checksum(target.read_bytes()), target)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", type=Path, required=True, help="new directory, NOT the inserted card")
    ap.add_argument("--font", type=Path, required=True,
                    help="NotoSansCJKsc-Regular.otf or NotoSansCJK-Regular.ttc (OFL)")
    ap.add_argument("--stage-only", action="store_true", help="use fully built ARM and SHARC binaries")
    ap.add_argument("--zip", action="store_true", help="also create OUT.zip beside the output directory")
    ap.add_argument("-j", "--jobs", type=int, default=min(4, os.cpu_count() or 1))
    args = ap.parse_args()
    out = args.out.absolute()
    sd.require(args.font.is_file() and args.jobs > 0, "missing font or invalid job count")
    sd.require(not out.exists() and not out.is_symlink(), "choose a new output directory")
    sd.require(not args.zip or not out.with_name(out.name + ".zip").exists(), "ZIP already exists")
    if not args.stage_only:
        build(args.jobs)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage(Path(tmp), args.font.resolve())
        os.rename(tmp, out)
    print("Development update for existing ShackBox cards:", out)
    if args.zip:
        archive(out)


if __name__ == "__main__":
    try:
        main()
    except (sd.CardError, OSError, subprocess.CalledProcessError) as err:
        sys.exit(f"Fusion build stopped. {err}")
