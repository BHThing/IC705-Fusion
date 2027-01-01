#!/usr/bin/env python3
"""Offline 480x272 UI regression. Synthetic data only, no sockets or RF.
--package points to an unpacked build_fusion.py output, never a user's card.
Screens are emitted by the same LVGL code as the radio.
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops

import fusion_cache as fc
from test_fusion_cache import forecast
from test_fusion_transfer import fixture

FW = Path(__file__).resolve().parents[1]
SIM = FW / "src/build/sim"
SCRIPTS = FW / "sim/scripts"
STAMP = "utc 2026-12-28 03:12:00\npos 40 116\nzone 480\n"
HOUR = int(dt.datetime(2026, 12, 28, 3, 0, tzinfo=fc.UTC).timestamp())
GREEN, AMBER, RED, GREY = (64, 220, 152), (255, 197, 65), (255, 104, 102), (119, 134, 152)


def weather(cfg, hour=HOUR, code=0, stress=None):
    data = forecast()
    data.update(latitude=40, longitude=116)
    data["current"].update(time=hour, weather_code=code, temperature_2m=-4.6,
                           wind_direction_10m=270, relative_humidity_2m=25,
                           surface_pressure=1037, apparent_temperature=-7)
    data["hourly"].update(time=[hour+i*3600 for i in range(12)],
                          temperature_2m=[-4.6, -5, -6, -6, -7, -7, -8, -8, -8, -8, -9, -9],
                          precipitation_probability=[0, 0, 0, 0, 10, 20, 30, 40, 50, 60, 65, 70])
    if stress is not None:
        i = stress % 7
        temp = (-47.6, 45.9, -80.2, 0.0, None, 1.3, 25.9)[i]
        data["current"].update(
            temperature_2m=temp, apparent_temperature=temp, relative_humidity_2m=100,
            wind_direction_10m=(270, 288, 330, 210, 355, 90, 35)[i],
            wind_speed_10m=(120.2, 66.4, 200.3, 140.9, None, 0, 9.3)[i],
            surface_pressure=1085)
        data["hourly"].update(temperature_2m=[-57, 26, 38, -56, -85, -19, -5, -9, -18, -8, 2, 0],
                              precipitation_probability=[100, 90, 100, None, 99, 100, 0, 10, 9, 5, 50, 100])
    (cfg / "WEATHER.BIN").write_bytes(fc.weather(json.dumps(data).encode(), (40000000, 116000000), hour))


def reports(cfg):
    stamp = HOUR + 4*60
    body = fc.pack("4sII4H8BI", b"SHF1", stamp, stamp, 103, 61, 5, 1, 2, 3, 2, 1, 3, 3, 2, 1, 0)
    (cfg / "HFPROP.BIN").write_bytes(fc.seal(body))
    reports = [(50, 12, 5, 3, 1492), (144, 45, 7, 2, 508), (1, 12, 8, 2, 2110), (5, 4, 3, 1, 1900)]
    data = "".join("\t".join(map(str, (*row, stamp-60, min(row[3], 2)))) + "\n" for row in reports)
    body = (fc.pack("4shhIII", b"SVU3", 400, 1160, stamp, stamp, stamp) + fc.spots(data.encode(), stamp)
            + fc.pack("I6h", HOUR, -32, -40, -81, -161, -32, -27)
            + fc.pack("II4IHH", stamp, stamp, stamp-30, 52, 18, 5, 616, 3) + bytes(20))
    assert len(body)+4 == fc.VU_SIZE
    (cfg / "VUPROP.BIN").write_bytes(fc.seal(body))


ALBUM = ("back2", "back3", "back-rx", "back-rx2")


def first_row(mode):
    """Five full rows, initially centred on the 1-based selection."""
    return max(1, min(mode - 2, 24))


def mode_tap(current, target):
    row = target - first_row(current)
    assert 0 <= row < 5
    return f"182 {90 + row * 38}"


def sstv():
    steps = [STAMP, "wait 2000"]

    def snap(name, touch="", ms=500):
        if touch:
            steps.append(f"ui touch {touch}")
        steps.extend([f"wait {ms}", f"shot {name}.png", "fit text"])

    def choose(current, target, name, menu=""):
        steps.extend(["ui touch 330 210", "wait 200"])
        if menu:
            snap(menu, ms=50)
        snap(name, mode_tap(current, target), 220)

    snap("main")
    snap("wait", "330 196", 600)
    snap("ask", ms=1300)
    snap("saved", "335 228", 3000)
    snap("pick", "440 210")
    for mode in range(2, 29):
        choose(mode-1, mode, f"mode{mode}", f"picker-{mode-1}")
        if mode == 2:
            snap("r12p", "438 64")
            snap("r12b", "438 64")
            snap("r12-again", "438 64")
            choose(2, 2, "r12-same", "picker-r12p")
            choose(2, 3, "r12-next")
            choose(3, 2, "r12-reset")
        if mode == 16:
            snap("avt3", "438 64")
            snap("avt1", "438 64")
            snap("avt-again", "438 64")
            choose(16, 16, "avt-same", "picker-avt3")
            choose(16, 17, "avt-next")
            choose(17, 16, "avt-reset")
        if mode == 19:
            # PD120 requires one more confirmation. Cancel it by changing modes.
            snap("long", "440 210")
            snap("picker-long", "330 210")
            snap("long-cleared", "382 47")
    choose(28, 28, "last-same", "picker-28")
    steps.append("ui key EXIT")
    steps.append("wait 400")
    snap("back2", "141 134")
    snap("back3", "154 133")
    snap("rx-table", "437 177", 1900)
    snap("back-rx", "244 248", 1300)
    snap("back-rx2", "154 133")
    snap("phone-table", "321 228", 2100)
    snap("back-phone", "244 248", 1300)
    snap("again", "439 210")
    snap("cancelled", ms=31500)
    # Leave and reopen the saved album. Confirm each file independently in the
    # real picker, including both alternate formats, without keying the radio.
    steps.append("ui key EXIT")
    snap("live", ms=800)
    snap("phone-reopen", "321 228", 1900)
    snap("album", "244 248", 1300)
    for key in ALBUM:
        if key == "back-rx":
            snap("rx-reopen", "437 177", 1800)
        snap(key + "-view", "244 248" if key == "back-rx" else "141 134", 1100)
        snap(key + "-pick", "440 210")
        for mode in range(2, 29):
            choose(mode-1, mode, f"{key}-mode{mode}")
            if mode in (2, 16):
                snap(key + ("-r12p" if mode == 2 else "-avt3"), "438 64")
        steps.append("ui key EXIT")
        snap(key + "-return")
    return "\n".join(steps) + "\n"


def swipe(steps, start, end, samples=7, hold=130):
    """A continuous touch trace through the LVGL input path."""
    steps.extend([f"ui touch down {start[0]} {start[1]}", "wait 60"])
    for i in range(1, samples + 1):
        x, y = (round(a+(b-a)*i/samples) for a, b in zip(start, end))
        steps.extend([f"ui touch move {x} {y}", "wait 36"])
    steps.extend([f"wait {hold}", f"ui touch up {end[0]} {end[1]}", "wait 560"])


def picker_checks(out, card, jpeg, prefix=""):
    """Exercise the modal, including gestures which must NOT select or send."""
    steps = [line for line in sstv().split("shot pick.png")[0].splitlines()
             if not line.startswith(("shot ", "fit "))]

    def snap(key, command="", ms=210):
        if command:
            steps.append("ui " + command)
        steps.extend([f"wait {ms}", f"shot {prefix}{key}.png", "fit text"])

    snap("picker-start")
    snap("mode-list", "touch 330 196")
    # A tap where SEND would be, then drags at the boundary, sideways and
    # back to the original row. None may dismiss the modal or confirm TX.
    snap("picker-guard", "touch 440 210")
    swipe(steps, (175, 85), (175, 236))
    snap("picker-top")
    swipe(steps, (90, 165), (373, 165))
    snap("picker-side")
    swipe(steps, (145, 147), (145, 155), samples=2)
    snap("picker-short")
    swipe(steps, (175, 236), (175, 84))
    snap("picker-swipe")
    swipe(steps, (175, 84), (175, 236))
    snap("picker-reverse")
    snap("picker-cancel", "touch 380 47")
    snap("picker-reopen", "touch 330 227")
    snap("picker-multi", "dial MULTI 4")
    snap("picker-exit", "key EXIT")
    snap("picker-again", "touch 330 211")
    for _ in range(7):
        swipe(steps, (175, 236), (175, 84), samples=4, hold=1)
    snap("picker-bottom")
    swipe(steps, (175, 229), (175, 120))
    snap("picker-limit")
    snap("picker-p7", "touch 300 240")
    snap("picker-locate", "touch 330 210")
    snap("picker-dial-top", "dial MULTI -27")
    snap("picker-first", "touch 226 92")
    snap("picker-timer", "touch 330 210", 24500)
    swipe(steps, (175, 236), (175, 84))
    snap("picker-awake", ms=7600)
    snap("picker-choose", "touch 177 166")
    snap("picker-center", "touch 330 211")
    snap("picker-expired", ms=31500)
    snap("picker-idle", ms=6000)
    if prefix:
        # The main photo sequence already captured all Chinese rows. Also
        # exercise the English fallback with every optional timing.
        steps.extend(["ui touch 440 210", "wait 250"])
        for n in range(1, 29):
            snap(f"picker-{n}", "touch 330 211")
            if n in (2, 16):
                steps.extend(["ui key EXIT", "wait 210", "ui touch 438 64", "wait 230"])
                snap("picker-r12p" if n == 2 else "picker-avt3", "touch 330 211")
            steps.extend(["ui touch " + mode_tap(n, min(n+1, 28)), "wait 210"])
        steps.extend(["ui key EXIT", "wait 300"])
    scene("SSTV-sim", "\n".join(steps) + "\n", out, card, jpeg, lang=not prefix)

    def image_name(k):
        return prefix + (k if k == "mode-list" else "picker-" + k)

    for names in (("mode-list", "guard", "top", "side", "short", "reverse", "reopen", "again", "timer"),
                  ("start", "cancel", "exit", "first"), ("swipe", "multi", "awake"), ("bottom", "limit")):
        for name in names[1:]:
            same(out, image_name(names[0]), image_name(name), (0, 23, 480, 272))
    if not prefix:
        for a, b in (("mode-list", "picker-1"), ("picker-choose", "mode7"),
                     ("picker-center", "picker-7"), ("picker-p7", "mode28"),
                     ("picker-locate", "picker-28"), ("picker-idle", "saved")):
            same(out, a, b, (0, 23, 480, 272))
    for name in ("p7", "choose", "expired", "idle"):
        same(out, prefix+"picker-start", prefix+"picker-"+name, (7, 57, 245, 232))
    for name, row in (("mode-list", 0), ("picker-locate", 4), ("picker-center", 2)):
        pixel(out, prefix+name, 59, 90 + row*38, (64, 206, 236))
    for i in range(1, 29):
        pixel(out, f"{prefix}picker-{i}", 59, 90 + (i-first_row(i))*38, (64, 206, 236))


def scene(binary, commands, out, card, jpeg=None, lang=True):
    script = card.parent / "input.txt"
    script.write_text(commands)
    args = [SIM / binary, "-o", out, "-c", card]
    if lang:
        args += ["-l"]
    env = dict(os.environ)
    env.pop("SIM_WX_WORLD", None)
    if jpeg:
        env["SSTV_SIM_JPEG"] = str(jpeg)
    if binary != "shackbox-sim":
        args += ["-f", "14230000" if jpeg else "14074000", "USB"]
    p = subprocess.run([*args, script], cwd=FW, env=env, text=True, timeout=100,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    expected = commands.count("fit text")
    if p.returncode or p.stdout.count("fit: 0 faults") != expected:
        raise AssertionError(f"{binary} {p.returncode}\n{p.stdout}")
    for line in commands.splitlines():
        if line.startswith("shot "):
            with Image.open(out / line.split()[1]) as im:
                assert im.size == (480, 272)
    print(f"{binary} {commands.count('shot ')} screens, {expected} fit checks, 0 faults")


def pixel(out, name, x, y, colour, tol=12):
    with Image.open(out / (name+".png")) as im:
        v = im.convert("RGB").getpixel((x, y))
        assert max(abs(a-b) for a, b in zip(v, colour)) <= tol, (name, x, y, v, colour)


def same(out, a, b, rect):
    with Image.open(out / (a+".png")) as x, Image.open(out / (b+".png")) as y:
        assert not ImageChops.difference(x.convert("RGB").crop(rect), y.convert("RGB").crop(rect)).getbbox(), (a, b)


# Use a fresh simulated FAT volume for each destructive scenario. Files
# passed by the caller are synthetic. No host files are ever removed.
def gallery_steps(src, mask=0, cover=False, prefix="", pages=False):
    # Repeat only the input sequence. Do not overwrite the main transfer
    # gallery with the last English pagination fixture.
    steps = [line for line in sstv().split("shot saved.png")[0].splitlines()
             if not line.startswith(("shot ", "fit "))]

    def tap(x="", ms=650, name=""):
        if x == "EXIT":
            steps.append("ui key EXIT")
        elif x:
            steps.append(f"ui touch {x}")
        steps.append(f"wait {ms}")
        if name:
            steps.extend([f"shot {prefix}{name}.png", "fit text"])

    def tile(i):
        return f"{62+118*(i%4)} {100+83*(i//4)}"

    if pages:
        tap("379 32", 4300, "wall")
        tap("345 42", 2200, "page2")
        tap("237 42", 4300, "page1")
        tap(tile(7))
        tap("162 246", 1600, "zoom8")
        tap("432 134", 3100, "zoom9")
        tap("350 134", 4600, "zoom8b")
        tap("391 250")
        tap("333 246")
        tap("158 249", 600, "all8")
        tap("423 248", 1200, "all8ask")
        tap("345 42", 500, "all8locked")  # no page change during confirmation
        tap("", 15300, "expired8")
        tap("240 249", 700, "none8")
        tap("EXIT")
        tap("333 246")
        tap("158 249")
        tap("345 42", 700, "same8")       # no invisible cross-page selection
        tap("423 248", 1000)
        tap("120 247", 6500, "gone8")
        tap("237 42", 650, "no-prev")
        tap("345 42", 650, "no-next")
        return "\n".join(steps) + "\n"

    stem = "gal-"+src
    count = 3 if src == "p" else 2
    tap("379 32", 2100)
    if src == "r":
        tap("157 40", 1700)
    if cover:
        tap(name=stem+"0")
        for i in range(count):
            if i:
                tap(tile(i), 700, stem+str(i))
            tap("161 248" if not i else tile(i), 1350, f"zoom-{src}{i}")
            tap("386 210", 950, f"ask-{src}{1<<i}")
            tap("EXIT" if i == 1 else "340 248", 1050, f"cancel-{src}{i}")
            tap("389 247")
        tap("333 246", 700, f"multi-{src}0")
        # All non-empty subsets on this page, with the actual preview
        # and filenames drawn by the app for every confirmation screen.
        prev = 0
        for seq in range(1, 1 << count):
            cur = seq ^ (seq >> 1)
            tap(tile((prev ^ cur).bit_length()-1), 600, f"multi-{src}{cur}")
            tap("423 248", 950, f"multi-ask-{src}{cur}")
            tap("426 249", 650, f"multi-cancel-{src}{cur}")
            prev = cur
        tap("159 248", 670, f"select-all-{src}")
        tap("242 248", 680, f"select-none-{src}")
        tap("330 248")
        tap("426 246", 70, f"locked-{src}")
        tap("121 247", 1000, f"armed-{src}")  # too soon; still waiting
        tap("", 15500, f"expired-{src}")
        tap("426 246", 980)
        tap("426 246", 500, f"double-{src}")  # repeated DELETE cancels
        tap("EXIT", 800, f"left-{src}")
    else:
        if mask.bit_count() == 1:
            if mask != 1:
                tap(tile(mask.bit_length()-1))
        else:
            tap("333 246")
            for i in range(count):
                if mask & (1 << i):
                    tap(tile(i))
        tap("425 249", 1100, f"check-{src}{mask}")
        tap("121 247", 1800, f"done-{src}{mask}")
        tap("", 2600, f"gone-{src}{mask}")
        if mask != (1 << count)-1:
            tap("244 248", 1400, f"use-{src}{mask}")
            tap("440 210", 900, f"pick-{src}{mask}")
        else:
            tap("244 248", 700, f"empty-{src}")
            tap("158 39" if src == "p" else "51 39", 2000, f"other-{src}")
    return "\n".join(steps)+"\n"


def gallery_checks(out, card, jpeg):
    colours = {"p": [(0, 255, 255), (0, 128, 0), (255, 0, 0)],
               "r": [(255, 255, 0), (0, 0, 255)]}
    with Image.open(jpeg) as ref:
        colours["p"][0] = ref.getpixel((200, 120))
    for src, pics in colours.items():
        scene("SSTV-sim", gallery_steps(src, cover=True), out, card, jpeg)
        for i, colour in enumerate(pics):
            pixel(out, f"gal-{src}{i}", 48+118*i, 94, colour)
            pixel(out, f"zoom-{src}{i}", 98, 115, colour)
            same(out, f"zoom-{src}{i}", f"cancel-{src}{i}", (0, 23, 480, 272))
        same(out, f"gal-{src}0", "double-"+src, (5, 58, 475, 215))
        same(out, f"gal-{src}0", "expired-"+src, (5, 58, 475, 215))
        same(out, f"ask-{src}1", "armed-"+src, (0, 23, 480, 272))
        for mask in range(1, 1 << len(pics)):
            case = src+str(mask)
            same(out, "multi-"+case, "multi-cancel-"+case, (0, 23, 480, 272))
            scene("SSTV-sim", gallery_steps(src, mask), out, card, jpeg)
            same(out, "multi-ask-"+case, "check-"+case, (0, 23, 480, 272))
            remain = [colour for i, colour in enumerate(pics) if not mask & (1 << i)]
            for i, colour in enumerate(remain):
                pixel(out, "gone-"+case, 48+118*i, 94, colour)
            if remain:
                focus = min(mask.bit_length()-1, len(remain)-1)
                pixel(out, "use-"+case, 80, 120, remain[focus])
                same(out, "use-"+case, "pick-"+case, (7, 57, 245, 232))
                pixel(out, "gone-"+case, 48+118*len(remain), 94, (6, 18, 31))
            else:
                same(out, "gone-"+case, "empty-"+src, (5, 24, 475, 270))
                other = "r" if src == "p" else "p"
                for i, colour in enumerate(colours[other]):
                    pixel(out, "other-"+src, 48+118*i, 94, colour)
    photos = card/"IC-705"/"PICTURE"
    for j, colour in enumerate(("magenta", "white", "#224466", "cyan",
                                "blue", "#a38131", "purple", "orange"), 3):
        Image.new("RGB", (320, 240), colour).save(photos/f"PH{j:06d}.JPG")
    for prefix in ("", "en-"):
        scene("SSTV-sim", gallery_steps("p", prefix=prefix, pages=True), out, card, jpeg, lang=not prefix)
        for a, b in (("wall", "page1"), ("zoom8", "zoom8b"), ("all8", "same8"),
                     ("all8ask", "all8locked"), ("gone8", "no-prev"), ("gone8", "no-next")):
            same(out, prefix+a, prefix+b, (4, 24, 475, 270))
        same(out, prefix+"expired8", prefix+"all8", (5, 58, 475, 215))
        for key in ("page2", "gone8"):
            for i, colour in enumerate(((255, 0, 255), *colours["p"][1:])):
                pixel(out, prefix+key, 48+118*i, 94, colour)
        pixel(out, prefix+"zoom8", 98, 115, (255, 255, 255))
        pixel(out, prefix+"zoom9", 98, 115, (255, 0, 255))


def run(package, out, tmp):
    card = tmp/"card"
    base = card/"IC-705"
    photos = base/"PICTURE"
    cfg = card/"SHACKBOX/CONFIG"
    received = card/"SHACKBOX/SSTV"
    for d in (photos, cfg, received):
        d.mkdir(parents=True)
    for name in ("LANG.TXT", "LANG.FNT"):
        shutil.copyfile(package/"IC-705"/name, base/name)
    if (package/"IC-705/APPS").is_dir():
        (base/"APPS").mkdir()
        for app in ("SSTV", "WEATHER", "PROP"):
            name = app + ".BIN"
            shutil.copyfile(package/"IC-705/APPS"/name, base/"APPS"/name)
    weather(cfg)
    reports(cfg)
    jpeg = tmp/"test.jpg"
    jpeg.write_bytes(fixture(640))
    Image.new("RGB", (320, 240), "red").save(photos/"PH000001.JPG")
    Image.new("RGB", (640, 480), "green").save(photos/"PH000002.JPG")
    Image.new("RGB", (320, 240), "blue").save(received/"SSTV0001.BMP")
    Image.new("RGB", (320, 240), "yellow").save(received/"SSTV0002.BMP")

    scene("shackbox-sim", (SCRIPTS/"fusion_home.txt").read_text(), out, card)
    boot = (SCRIPTS/"fusion_boot.txt").read_text()
    for prefix in ("", "en-"):
        scene("shackbox-sim", boot.replace("shot ", "shot " + prefix), out, card, lang=not prefix)
        same(out, prefix+"home-stock", prefix+"home-reopen", (0, 23, 480, 272))
        # Ignore the running uptime counter while checking that the live page is back.
        same(out, prefix+"home-others", prefix+"home-closed", (0, 23, 480, 165))
        with Image.open(out/(prefix+"home-stock.png")) as a, Image.open(out/(prefix+"home-others.png")) as b:
            assert ImageChops.difference(a.convert("RGB"), b.convert("RGB")).crop((0, 70, 480, 210)).getbbox()

    scene("SSTV-sim", sstv(), out, card, jpeg)
    for prefix in ("", "en-"):
        picker_checks(out, card, jpeg, prefix)
    for a, b in (("mode19", "long-cleared"), ("mode28", "last-same"),
                 ("avt3", "avt-same"), ("r12p", "r12-same"), ("picker-long", "picker-19")):
        same(out, a, b, (0, 47, 480, 268))
    same(out, "saved", "album", (8, 58, 244, 233))
    for name, colour in zip(ALBUM,
                            ((0, 128, 0), (255, 0, 0), (255, 255, 0), (0, 0, 255))):
        pixel(out, name, 78, 100, colour)
        for step in ("view", "return", "pick", "r12p", "avt3", *(f"mode{k}" for k in range(2, 29))):
            frame = name + "-" + step
            same(out, name, frame, (8, 58, 244, 233))       # selected photo
            same(out, name, frame, (254, 141, 401, 157))   # on-card filename
            if step not in ("view", "return"):
                same(out, step, frame, (254, 46, 479, 104))  # mode and format
    with Image.open(jpeg) as ref:
        for i in range(8):
            pixel(out, "saved", 21+30*i, 100, ref.getpixel((40+80*i, 120)))
    for i in range(2, 29):
        same(out, "saved", f"mode{i}", (8, 58, 244, 233))
    for key in ("r12b", "r12-reset"):
        same(out, "mode2", key, (0, 48, 480, 268))
    same(out, "mode3", "r12-next", (0, 48, 480, 268))
    same(out, "r12p", "r12-again", (0, 48, 480, 268))
    same(out, "saved", "r12p", (8, 58, 244, 233))
    same(out, "r12b", "r12p", (250, 85, 400, 114))
    with Image.open(out / "r12b.png") as a, Image.open(out / "r12p.png") as b:
        for rect in ((409, 48, 479, 82), (250, 156, 400, 185)):
            assert ImageChops.difference(a.convert("RGB"), b.convert("RGB")).crop(rect).getbbox()
    for key in ("avt1", "avt-reset"):
        same(out, "mode16", key, (0, 48, 480, 268))
    same(out, "mode17", "avt-next", (0, 48, 480, 268))
    same(out, "avt3", "avt-again", (0, 48, 480, 268))
    same(out, "saved", "avt3", (8, 58, 244, 233))
    with Image.open(out / "avt1.png") as a, Image.open(out / "avt3.png") as b:
        for rect in ((409, 48, 479, 82), (250, 85, 400, 114), (250, 156, 400, 185)):
            assert ImageChops.difference(a.convert("RGB"), b.convert("RGB")).crop(rect).getbbox()
    same(out, "saved", "back-phone", (8, 58, 244, 233))
    same(out, "saved", "cancelled", (8, 58, 244, 233))
    gallery_checks(out, card, jpeg)
    scene("WEATHER-card", (SCRIPTS/"fusion_weather.txt").read_text(), out, card)
    same(out, "wx", "return", (0, 0, 480, 272))
    same(out, "hf", "hf-back", (0, 0, 480, 272))
    scene("shackbox-sim", (SCRIPTS/"fusion_radio.txt").read_text(), out, card)
    for i, row in enumerate(((GREEN, AMBER, AMBER), (GREEN, GREEN, AMBER),
                             (AMBER, RED, RED), (GREEN, GREEN, AMBER))):
        for j, colour in enumerate(row):
            x, y = (51+98*j, 101+53*i)
            pixel(out, "grid", x, y, colour)
            pixel(out, "expired", x, y, GREY)
    for name, colour in (("hfkey", GREEN), ("uhfkey", AMBER), ("away", GREY)):
        pixel(out, name, 34, 100, colour)
    # Click each of the 12 actual amateur-band buttons. Check its
    # home-screen key, then reopen the selector with that band active.
    steps = [STAMP+"wait 3600", "ui touch 135 75", "wait 600"]
    for i in range(12):
        x, y = 51+98*(i%3), 80+53*(i//3)
        steps += [f"ui touch {x} {y}", "wait 1300", f"shot band{i}.png", "fit text",
                  "ui touch 135 75", "wait 600", f"shot menu{i}.png", "fit text"]
    scene("shackbox-sim", "\n".join(steps)+"\n", out, card)
    for i, colour in enumerate((GREEN, AMBER, AMBER, GREEN, GREEN, AMBER,
                                AMBER, RED, RED, GREEN, GREEN, AMBER)):
        pixel(out, f"band{i}", 34, 100, colour)
        pixel(out, f"menu{i}", 51+98*(i%3), 101+53*(i//3), colour)
    # Same two distant 70 cm station pairs, heard by one receiver first,
    # then by two. Check both the band pop-up and the home-screen colour
    # after selecting it.
    vuprop = cfg/"VUPROP.BIN"
    original = vuprop.read_bytes()
    for receivers, colour in ((1, AMBER), (2, GREEN)):
        raw = bytearray(original[:-4])
        raw[-20:] = fc.pack("4IHH", HOUR+180, 7, 4, 2, 623, receivers)
        vuprop.write_bytes(fc.seal(raw))
        stem = f"psk{receivers}"
        commands = (SCRIPTS/"fusion_radio.txt").read_text().split("pos 41")[0]
        commands = commands.replace("shot ", "shot "+stem+"-")
        scene("shackbox-sim", commands, out, card)
        pixel(out, stem+"-grid", 247, 260, colour)
        pixel(out, stem+"-uhfkey", 34, 100, colour)
    vuprop.write_bytes(original)
    for scene_name, code, utc in (("snow", 73, 3), ("rain", 63, 3), ("fog", 45, 3),
                                   ("cloud", 3, 3), ("night", 0, 15)):
        weather(cfg, HOUR+(utc-3)*3600, code)
        scene("WEATHER-card", STAMP.replace("03:12", f"{utc:02d}:12") +
              f"wait 1800\nshot {scene_name}.png\nfit text\n", out, card)
    # Wind directions up to three letters, negative values, missing data,
    # triple-digit winds and the full set of supported WMO conditions.
    codes = (0, 1, 2, 3, 45, 48, 51, 53, 55, 56, 57, 61, 63, 65, 66, 67, 71, 73, 75, 77,
             80, 81, 82, 85, 86, 95, 96, 97, 99)
    for i, code in enumerate(codes):
        weather(cfg, code=code, stress=i)
        for tag in ("zh", "en"):
            name = f"wx{code:02}-{tag}"
            scene("WEATHER-card", STAMP+f"wait 1700\nshot {name}.png\nfit text\n",
                  out, card, lang=tag == "zh")
    for tag in ("zh", "en"):
        for code in (53, 81, 95, 96, 97, 99):
            same(out, "wx63-"+tag, f"wx{code}-{tag}", (221, 60, 279, 94))
    print("fusion_ui: language, stock help, gallery, deletion, colours, 28 profiles, modal swipe, cancel, time-out, navigation, bands and expiry passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as work:
        run(args.package.resolve(), args.out.resolve(), Path(work))


if __name__ == "__main__":
    main()
