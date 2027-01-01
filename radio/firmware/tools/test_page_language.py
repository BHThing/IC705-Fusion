#!/usr/bin/env python3
"""Check page catalogs in target artifacts and optional compiler output.

After 'make apps', run this in firmware/src:
    python3 ../tools/test_page_language.py --compiler
Only reads the trusted local build. The compiler pass stops at -E.
"""

from __future__ import annotations

import argparse
import collections
import json
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys

import kit_language
import lang
import page_language

SRC = page_language.SRC
OUT = Path("build")
TOOLS = SRC.parent / "tools"
CROSS = os.environ.get("CROSS", "arm-none-eabi-")
EXCEPTIONS = {"NONE", "N", "N_BASE", "ID_H"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def app_list():
    makefile = (SRC / "apps/pages.mk").read_text(encoding="utf-8")
    names = []
    for group in ("PAGE_APPS", "TX_PAGE_APPS"):
        match = re.search(rf"^{group}\s*:=\s*(.+)$", makefile, re.M)
        require(match, f"missing {group}")
        names.extend(match[1].split())
    require(
        len(names) == len(set(names)) and not (set(names) & set(kit_language.SCREENS)),
        "inconsistent app lists",
    )
    return sorted(names)


def symbols(path):
    report = subprocess.check_output([CROSS + "nm", "--defined-only", "-S", path], text=True)
    symbols = {}
    for line in report.splitlines():
        bits = line.split()
        if len(bits) == 4:
            symbols[bits[3]] = (int(bits[0], 16), int(bits[1], 16))
    return symbols


def data(body, syms, ident):
    address, length = syms[ident]
    offset = address - syms["_start"][0]
    require(offset >= 0 and offset + length <= len(body), f"{ident} not in binary")
    return body[offset : offset + length]


def verify_catalog(name, order):
    """Check all English offsets and every key hash inside the emitted code."""
    path = OUT / "words" / (name + ".json")
    meta = json.loads(path.read_text(encoding="utf-8"))
    require(meta["app"] == name, f"wrong catalog for {name}")
    generated, fresh = page_language.generate(name, meta["objects"])
    require(
        fresh == meta and path.with_suffix(".c").read_text(encoding="utf-8") == generated,
        f"stale catalog for {name}",
    )
    elf = OUT / "apps" / (name + ".elf")
    body = elf.with_suffix(".BIN").read_bytes()[512:]
    sym = symbols(elf)
    # The vector table is the first thing in each binary. Use the actual
    # linker symbol when _start has no size and is absent from nm -S.
    sym["_start"] = (0x20010400, 0)
    pool = data(body, sym, "lang_en_pool")
    offsets = data(body, sym, "lang_en_at")
    selected = set(meta["keys"])
    want = len(order) + 1
    require(
        len(pool) == meta["pool"] + 1 and len(offsets) == 2 * want,
        f"{name}: incorrect pool size or offsets",
    )
    require(data(body, sym, "lang_str_n") == struct.pack("<I", want), f"{name}: incorrect ID count")
    require(
        data(body, sym, "lang_key_hash")
        == b"".join(struct.pack("<I", lang.fnv1a(key)) for key, _ in order),
        f"{name}: IDs have moved",
    )
    for pos, (key, text) in enumerate(order, 1):
        (offset,) = struct.unpack_from("<H", offsets, 2 * pos)
        target = (text if key in selected else "").encode("utf-8") + b"\0"
        require(pool.startswith(target, offset), f"{name}: wrong text for {key}")
    require(len(selected) < len(order) and meta["chinese"] > 0, f"{name}: empty or full table")
    return meta


def commands(objects):
    """Recover the same flags as the incremental build, without rebuilding."""
    cmd = ["make", "--no-print-directory", "-n"]
    for obj in sorted(objects):
        src = Path(obj).relative_to(OUT / "obj").with_suffix(".c")
        require(src.exists(), f"missing translation unit {src}")
        cmd.extend(["-W", str(src)])
    raw = subprocess.check_output([*cmd, *sorted(objects)], text=True)
    fields = {}
    for line in raw.splitlines():
        if not line.startswith(CROSS + "gcc ") or " -c " not in line or " -o " not in line:
            continue
        args = shlex.split(line)
        obj = args[args.index("-o") + 1]
        if obj in objects:
            require(args[-2:] == ["-o", obj], f"unexpected flags {line}")
            fields[obj] = [arg for arg in args[:-2] if arg not in ("-c", "-MP", "-MMD")] + ["-E"]
    require(
        set(fields) == set(objects),
        f"missing compiler recipes {sorted(set(objects) - fields.keys())[:5]}",
    )
    return fields


def preprocessed(command):
    """No prefix heuristic here. Inspect actual C tokens after all macro expansions."""
    expanded = subprocess.check_output(command)
    trimmed = re.sub(rb"enum\s+str_id\s*\{[^}]*\};", b"", expanded)
    return {
        match.decode("ascii") for match in re.findall(rb"\bSTR_([A-Z0-9_]+)\b", trimmed)
    } - EXCEPTIONS


def check_compiler(catalogs, order):
    needs = collections.defaultdict(list)
    for name, result in catalogs.items():
        for obj in result["objects"]:
            needs[obj].append(name)
    extra = {str(OUT / "obj" / Path(p).with_suffix(".o")) for p in kit_language.STATION}
    known = dict(order)
    selected = {name: set(info["keys"]) for name, info in catalogs.items()}
    actual = collections.defaultdict(set)
    shared = set(kit_language.station_keys())
    for obj, command in commands(set(needs) | extra).items():
        keys = preprocessed(command) & set(known)
        if obj in extra:
            require(keys <= shared, f"standalone {obj}: missing {keys - shared}")
        for name in needs[obj]:
            require(keys <= selected[name], f"{name} {obj}: missing {keys - selected[name]}")
            actual[name].update(keys)
    require(set(actual) == set(catalogs) and all(actual.values()), "no text in a page")
    print(
        f"compiler: {len(set(needs) | extra)} translation units, "
        f"{sum(map(len, actual.values()))} distinct page/key pairs verified"
    )


def check_small():
    for name in kit_language.SCREENS:
        elf = OUT / "apps" / (name + ".elf")
        sym = symbols(elf)
        require(
            not {"lang_en_pool", "lang_en_at", "lang_key_hash"}.intersection(sym),
            f"{name}: full catalog still linked",
        )
        required = {
            "kit_legacy_read",
            "kit_legacy_apply",
            "kit_legacy_ready",
            "kit_zh",
            "kit_glyph_mask",
            "kit_glyph_count",
            "kit_face",
            "kit_face_bytes",
        }
        require(required <= sym.keys(), f"{name}: missing {required - sym.keys()}")
        require(("lang_str" in sym) == (name in kit_language.WITH_STATION), f"{name}: wrong station UI")
        require(
            ("ui_font_bold_16" in sym) == (name in {"JS8", "FREEDV", "CWSKIM"}),
            f"{name}: unexpected entry font",
        )
        body = elf.with_suffix(".BIN").read_bytes()[512:]
        sym["_start"] = (0x20010400, 0)
        mask = data(body, sym, "kit_glyph_mask")
        (n,) = struct.unpack("<I", data(body, sym, "kit_glyph_count"))
        (mem,) = struct.unpack("<I", data(body, sym, "kit_face_bytes"))
        require(
            sum(bin(v).count("1") for v in mask) == n and mem == sym["kit_face"][1] == 224 + 64 * n,
            f"{name}: inconsistent mask or glyph capacity",
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", action="store_true")
    parser.add_argument("--only", action="append", choices=app_list())
    args = parser.parse_args()
    order = page_language.catalog()
    check_small()
    info = {name: verify_catalog(name, order) for name in (args.only or app_list())}
    if args.compiler:
        check_compiler(info, order)
    print(
        f"page_language: {len(info)} page apps, {len(info) * len(order)} ID slots checked, "
        f"{sum(len(p['keys']) for p in info.values())} retained keys, "
        f"{len(kit_language.SCREENS)} standalone apps, no missing dependencies"
    )


if __name__ == "__main__":
    os.chdir(SRC)
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as err:
        sys.exit(f"page_language: {err}")
