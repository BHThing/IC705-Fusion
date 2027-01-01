#!/usr/bin/env python3
"""Build a smaller English table for one ShackBox page app.

All IDs keep their original numbers, including gaps. The radio already
skips untranslated entries with empty English originals (see lang.c).
Each referenced key retains its entire family, including error paths and
tables indexed indirectly. Compiler dependencies include common kit
sources, file inclusions and headers. See test_page_language.py for an
independent compiler pass on the real translation units.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re

import lang

SRC = Path(__file__).resolve().parents[1] / "src"
# Skip strings, character literals and comments. Keep tokens in all
# conditional branches, including prefix pasting such as STR_LOGSEND_##id.
TOKEN = re.compile(r""""(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|//[^\n]*|/\*[\s\S]*?\*/|\bSTR_([A-Z0-9_]+)""")


def families(text):
    """Include the first component of every literal or pasted key."""
    result = set()
    for match in TOKEN.finditer(text):
        if match[1]:
            result.add(match[1].split("_", 1)[0])
    return result


def sources(objects):
    result = set()
    for obj in objects:
        dep = Path(obj).with_suffix(".d")
        line = dep.read_text(encoding="utf-8").replace("\\\n", " ").splitlines()[0]
        target, colon, inputs = line.partition(":")
        if not colon or Path(target) != Path(obj):
            raise ValueError(f"{dep}: missing input list for {obj}")
        files = [Path(p) for p in inputs.split()]
        if not files or files[0].suffix != ".c":
            raise ValueError(f"{dep}: expected a C source")
        for p in files:
            if p.parts[0] != "third_party" and p.as_posix() != "ui/str_id.h":
                result.add(p)
    return result


def catalog():
    """Match the base/app partition in lang.cmd_gen, checking the C IDs."""
    english = dict(lang.load_english())
    enum = (SRC / "ui/str_id.h").read_text(encoding="utf-8").split("enum str_id {")[1].split("}")[0]
    order = re.findall(r"^\s*STR_([A-Z0-9_]+),", enum, re.M)
    if (
        order[:2] != ["NONE", "LANG_NAME"]
        or set(order[1:]) != set(english)
        or len(order) != len(english) + 1
    ):
        raise ValueError("the C string IDs and en.txt disagree")
    return [(k, english[k]) for k in order[1:]]


def generate(name, objects):
    if not objects or not re.fullmatch(r"[A-Z0-9_]+", name):
        raise ValueError("missing application or object list")
    paths = sources(objects)
    prefixes = {"LANG"}
    for line in Path(lang.APPS).read_text(encoding="utf-8").splitlines():
        bits = line.split("#", 1)[0].split()
        if len(bits) == 2 and bits[1] == name:
            prefixes.add(bits[0].split("_", 1)[0])
    for src in paths:
        prefixes.update(families(src.read_text(encoding="utf-8")))
    table = catalog()
    filtered = [(key, value if key.split("_", 1)[0] in prefixes else "") for key, value in table]
    active = [key for key, value in filtered if value]
    if "LANG_NAME" not in active or len(active) < 2:
        raise ValueError(f"empty table for {name}")
    _, text, size = lang.generate(filtered, 1, False, short_pool=True)
    zh = lang.read((SRC / "ui/lang/zh.txt").read_bytes(), dict(table)).entries
    use_zh = [k for k, en in filtered if en and zh[k] != en]
    meta = {
        "app": name,
        "objects": sorted(objects),
        "keys": active,
        "pool": size,
        "chinese": sum(len(zh[k].encode()) + 1 for k in use_zh),
        "overrides": len(use_zh),
        "families": sorted(prefixes),
    }
    return text, meta


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("objects", nargs="+")
    args = parser.parse_args()
    text, meta = generate(args.out.stem, args.objects)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.with_suffix(".json").write_text(json.dumps(meta, indent=1) + "\n", encoding="utf-8")
    args.out.write_text(text, encoding="utf-8")
    print(
        f"page_language: {meta['app']} {len(meta['keys'])} keys, "
        f"{meta['pool']} English and {meta['chinese']} Chinese text bytes"
    )


if __name__ == "__main__":
    main()
