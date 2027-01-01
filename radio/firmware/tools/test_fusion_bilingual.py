#!/usr/bin/env python3
"""Check both languages in the real main simulator and the card-page simulators.

Run after building the host simulators and an SD update. A language-only
temporary card is intentional: this checks the main program's application
launchers without asking it to jump to ARM code. App pages are checked
separately, by launching their native builds with the same language files.
The host computer's real SD cards and Wi-Fi network are never used.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops

from test_sim_all_pages import answers, slug
from test_sim_apps import app_list

FW = Path(__file__).resolve().parents[1]
SIM = FW / "src/build/sim"
LANGUAGES = ("en", "zh")

# The complete messages can be opened from these positions.
READERS = {"NAVTEX": (442, 100), "ACARS": (150, 93), "POCSAG": (150, 112), "AIS": (150, 112)}


def require(ok, message):
    if not ok:
        raise AssertionError(message)


def execute(binary, card, out, chinese, tag, script):
    path = out / (tag + ".txt")
    path.write_text(script, encoding="utf-8")
    args = [SIM / binary, "-v", "-o", out, "-c", card]
    if chinese:
        args.append("-l")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SIM_", "SSTV_SIM_"))}
    run = subprocess.run([*args, path], cwd=FW, env=env, capture_output=True, timeout=600)
    (out / (tag + ".out")).write_bytes(run.stdout)
    (out / (tag + ".err")).write_bytes(run.stderr)
    log = run.stderr.decode("utf-8", errors="replace")
    require(run.returncode == 0, f"{binary} returned {run.returncode}\n{log[-1000:]}")
    return run.stdout.decode("utf-8", errors="replace"), log


def check_fit(text, where, names, faults):
    # The simulator prints 'page' to stderr, 'fit' to stdout. Do not rely on
    # their relative order when the C stdio buffers are flushed to a pipe.
    groups = re.split(r"^fit: (\d+) faults$", text, flags=re.M)
    require(len(groups) == 1 + 4 * len(names), f"{where} missing a fit result")
    for pos, name in enumerate(names):
        for delta, kind in ((0, "fit"), (2, "fit text")):
            i = 4 * pos + delta
            if int(groups[i + 1]):
                lines = [t for t in groups[i].splitlines() if t.startswith("fit: ")]
                faults.append((where, name, kind, int(groups[i + 1]), lines))


def nav(card, out):
    _, log = execute("shackbox-sim", card, out, False, "nav", "nav\n")
    rows = [line.split("|") for line in re.findall(r"^nav name (.+)$", log, re.M)]
    require(rows and all(len(r) == 3 for r in rows), "malformed navigation list")
    return rows


def menus(rows, card, place, lang, faults):
    script = "radio 14074000 USB\nwait 800\n"
    for name, _, _ in rows:
        script += (f"ui open {name}\nwait 1400\nui page\nfit\nfit text\n"
                   f"shot {slug(name)}.png\nui main\nwait 300\n")
    text, log = execute("shackbox-sim", card, place, lang == "zh", "menu", script)
    heads = [s.split(",")[0] for s in answers(log)]
    require(heads == [r[1] for r in rows], f"{lang} wrong page sequence: {heads}")
    check_fit(text, lang, [r[0] for r in rows], faults)


def application(name, card, place, lang, faults, samples):
    script = (f"wait 350\nfit\nfit text\nshot idle_{name}.png\n"
              f"wait 4650\nui page\nfit\nfit text\nshot app_{name}.png\n")
    if name in READERS:
        x, y = READERS[name]
        script += f"ui touch {x} {y}\nwait 500\nshot read_{name}.png\n"
    script += "ui key EXIT\nwait 1000\nui key EXIT\nwait 11000\n"
    text, log = execute(name + "-sim", card, place, lang == "zh", "app_" + name, script)
    require(re.search(rf"^page {re.escape(name)}\b", log, re.M), f"{lang} {name} did not open")
    require(len(re.findall(r"^app EXIT:", log, re.M)) == 1, f"{lang} {name} failed to exit once")
    findings = []
    check_fit(text, lang, ["idle_" + name, "app_" + name], findings)
    for item in findings:
        _, view, kind, count, lines = item
        # app/dig_ui.c bottom-aligns an unbounded live feed. The eighth
        # line scrolls ZCZC OA01 above the panel. Keep that diagnostic
        # visible without treating it as a menu translation. Require
        # every other check (including the message header) to fit.
        if (view == "app_NAVTEX" and kind == "fit text" and count == 1
                and lines == ['fit: cut off 13,97-398,248 "ZCZC OA01']):
            samples.append(item)
        else:
            faults.append(item)
    if name in READERS:
        a = frame(place / f"app_{name}.png")
        b = frame(place / f"read_{name}.png")
        changed = ImageChops.difference(a, b).crop((0, 42, 402, 191)).getbbox()
        require(changed and changed[2] - changed[0] > 180, f"{lang} {name} reader didn't open")


def frame(path):
    with Image.open(path) as im:
        require(im.size == (480, 272), f"{path} wrong dimensions")
        # Strip the radio header, so a change of time can't pass for a translation.
        x = im.convert("RGB").crop((0, 24, 480, 272))
        require(len(x.getcolors(480 * 272)) > 4, f"{path} blank")
        return x


def run(package, out, work, part, only):
    card = work / "card"
    base = card / "IC-705"
    base.mkdir(parents=True)
    for name in ("LANG.TXT", "LANG.FNT"):
        shutil.copyfile(package / "IC-705" / name, base / name)
    rows = nav(card, out) if part != "apps" else []
    apps = [s for s in app_list() if s != "TEMPLATE"] if part != "menus" else []
    if only:
        rows = [r for r in rows if r[0] in only]
        apps = [a for a in apps if a in only]
        require(set(only) == {r[0] for r in rows} | set(apps), "unknown entry in --only")
    figures = [slug(r[0]) for r in rows] + [p + a for a in apps for p in ("idle_", "app_")]
    readers = ["read_" + a for a in apps if a in READERS]
    require(figures and len(set(figures)) == len(figures), "empty list or duplicate filenames")
    faults, samples = [], []
    for lang in LANGUAGES:
        where = out / lang
        where.mkdir()
        if rows:
            menus(rows, card, where, lang, faults)
            print(lang, len(rows), "menu entries opened", flush=True)
        for app in apps:
            application(app, card, where, lang, faults, samples)
            print(lang, app, "open/exit OK", flush=True)
    same = []
    for image in figures + readers:
        images = [frame(out / lang / (image + ".png")) for lang in LANGUAGES]
        if not ImageChops.difference(*images).getbbox():
            same.append(image)
    report = {"menus": rows, "apps": apps, "images": figures, "readers": readers,
              "identical": same, "faults": faults, "clipped_demo_data": samples}
    (out / "results.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"{2 * len(figures)} screens and {2 * len(readers)} readers, {4 * len(figures)} layout checks, "
          f"{len(faults)} UI failures, {len(samples)} checks with clipped demo data, "
          f"{len(same)} same in both languages")
    for item in samples:
        print("Clipped demo data:", *item)
    for item in faults:
        print(*item)
    # A protocol monitor may have no translated labels in its idle state.
    # An entire menu pass that never switched languages is always a bug.
    if rows:
        require(not all(slug(r[0]) in same for r in rows), "Chinese was not activated")
    require(not faults, "layout faults recorded in results.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, required=True, help="directory containing IC-705/")
    parser.add_argument("--out", type=Path, required=True, help="new directory for captures and logs")
    parser.add_argument("--part", choices=("all", "menus", "apps"), default="all")
    parser.add_argument("--only", action="append", help="exact menu name or card app, repeatable")
    a = parser.parse_args()
    a.out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as work:
        run(a.package.resolve(), a.out.resolve(), Path(work), a.part, a.only)


if __name__ == "__main__":
    main()
