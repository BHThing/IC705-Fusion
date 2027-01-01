#!/usr/bin/env python3
"""Replay touch input through a local SSTV.BIN in a Cortex-A9 emulator.

Use after building Fusion, with matching ELF, raw, packaged app and assets.
The page's "finish" and "activity" callbacks are test recorders. No radio
driver or transmitter runs. Optional --ui checks the modal against LVGL
screen-simulator images from test_fusion_ui.py.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import struct
from PIL import Image, ImageChops
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC

import test_target_language as target

MEM = target.MEM
REGS = target.REGS


def words(*v):
    return struct.pack(f"<{len(v)}I", *v)


def fonts(im):
    """Use the app's font reader on the matching SD card pack."""
    raw = (target.SD / "IC-705/LANG.FNT").read_bytes()
    f, work, mem, why = MEM + 0x100000, MEM + 0x110000, MEM + 0x100100, MEM + 0x100200
    im.put(work, raw)
    assert im.call("lfont_head", f, work, 80, len(raw), why, 120) == 0, im.string(why)
    assert im.integers(f, 2) == (len(raw), 4)
    faces = [f + 8 + n * 24 for n in range(4)]
    slots = [MEM + 0x180000 + n*0x30000 for n in range(4)]
    for face, size in zip(faces, (12, 14, 16, 18)):
        assert im.get(face, 2) == bytes([size, 2])
        assert 0 < im.integers(face+20)[0] < 0x30000
    im.put(mem, words(*slots))
    im.call("lfont_feed", f, mem, 0, work, len(raw))
    for face, slot in zip(faces, slots):
        assert im.call("lfont_make", face, slot, why, 120) == 0, im.string(why)
    im.call("lfont_attach", mem, f)


class Picker:
    def __init__(self, language):
        self.lang = language
        self.results = []
        self.moves = 0
        self.frame = bytearray(480 * 272 * 2)
        im = self.im = target.Image("SSTV")
        im.cpu.mem_map(0xE8202000, 4096)  # FreeRTOS priority register
        if language == "zh":
            target.languages(im)
            fonts(im)

        def flush(cpu, address, size, data):
            ptr = cpu.reg_read(REGS[2])
            x0, y0, x1, y1 = struct.unpack("<iiii", im.get(cpu.reg_read(REGS[1]), 16))
            assert 0 <= x0 <= x1 < 480 and 0 <= y0 <= y1 < 272
            w = (x1 - x0 + 1) * 2
            for y in range(y0, y1 + 1):
                dest = (y * 480 + x0) * 2
                self.frame[dest:dest+w] = im.get(ptr + (y-y0)*w, w)

        self.now = 2000
        im.put(im.addr["xTickCount"], words(self.now))
        self.display = im.call("lv_port_init")
        self.indev = im.call("lv_indev_get_next", 0)
        assert self.indev
        base = im.addr["lv_display_flush_ready"]
        im.cpu.hook_add(UC_HOOK_CODE, flush, begin=base, end=base)
        im.call("lv_display_set_flush_cb", self.display, base)
        screen = im.call("lv_screen_active")
        im.call("lv_obj_set_style_bg_color", screen, 0x10141C, 0)
        page = im.call("ui_box", screen, 0, 23, 480, 249)
        self.obj = MEM + 0x800000
        done, action = self.obj + 0x1000, self.obj + 0x2000

        def callback(cpu, address, size, data):
            if address == done:
                value = cpu.reg_read(REGS[0])
                assert 0 <= value < 28 or value == 0xFFFFFFFF
                self.results.append(-1 if value == 0xFFFFFFFF else value + 1)
            else:
                self.moves += 1
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        for fn in (done, action):
            im.cpu.hook_add(UC_HOOK_CODE, callback, begin=fn, end=fn)
        im.call("sstv_picker_build", self.obj, page, done, action)
        self.shade, self.list = im.integers(self.obj, 2)
        assert im.call("lv_obj_get_child_count", self.list) == 28

    def show(self, n, alternate=False):
        self.im.call("sstv_picker_show", self.obj, n-1, int(alternate))
        assert self.offset() == 38 * min(23, max(n - 3, 0))

    def hide(self):
        self.im.call("sstv_picker_hide", self.obj)
        assert not self.im.call("lv_obj_is_visible", self.shade)

    def offset(self):
        return self.im.call("lv_obj_get_scroll_y", self.list)

    def tick(self, dt):
        self.now += dt
        self.im.put(self.im.addr["xTickCount"], words(self.now))

    def touch(self, down, x, y, dt=36):
        self.tick(dt)
        self.im.call("lv_port_touch", int(down), x, y)
        self.im.call("lv_indev_read", self.indev)

    def tap(self, x, y, expected):
        self.results.clear()
        self.touch(True, x, y)
        self.touch(False, x, y)
        assert self.results == ([] if expected is None else [expected]), (self.lang, x, y, expected, self.results)

    def drag(self, start, end):
        self.results.clear()
        self.touch(True, 175, start)
        for k in range(1, 8):
            self.touch(True, 175, round(start + k * (end-start)/7))
        for _ in range(4):
            self.touch(True, 175, end)
        self.touch(False, 175, end)
        for _ in range(17):
            self.tick(36)
            self.im.call("lv_anim_refr_now")
        assert not self.results, self.results

    def capture(self, name, args):
        self.im.call("lv_refr_now", self.display, budget=150000000)
        screen = target.rgb(self.frame)
        suffix = "" if self.lang == "zh" else "en-"
        if args.out:
            screen.save(args.out / f"{suffix}{name}.png")
        if args.ui:
            # Only compare the opaque dialog. The page outside it is a
            # blank test canvas. RGB565 expansion may differ by one level,
            # but all three original LCD channels must match exactly.
            with Image.open(args.ui / f"{suffix}{name}.png") as other:
                box = (56, 30, 424, 263)
                arm, host = screen.crop(box), other.convert("RGB").crop(box)
                diff = ImageChops.difference(arm, host)
                worst = max(v for _, v in diff.getextrema())
                assert worst <= 1, (name, self.lang, diff.getbbox(), worst)
                levels = [v >> shift for shift in (3, 2, 3) for v in range(256)]
                assert arm.point(levels).tobytes() == host.point(levels).tobytes(), (name, self.lang)
        return screen


def check(args, lang):
    p = Picker(lang)
    p.show(1)
    p.capture("mode-list", args)
    p.tap(440, 210, None)
    p.tap(419, 82, None)
    p.drag(85, 236)
    assert p.offset() == 0
    p.drag(236, 84)
    assert p.offset() == 4*38, p.offset()
    p.capture("picker-swipe", args)
    p.drag(84, 236)
    assert p.offset() == 0
    p.tap(380, 46, -1)
    p.hide()
    for n in range(1, 29):
        p.show(n)
        p.capture(f"picker-{n}", args)
        if n == 28:
            p.capture("picker-locate", args)
        # All five targets, across number, name, size and time columns.
        # No press can fall through to SEND, even at the rightmost pixel.
        first = 1 + p.offset()//38
        for slot, x in enumerate((58, 112, 220, 321, 409)):
            if slot:
                p.show(n)
            p.tap(x, 90 + 38*slot, first+slot)
            p.hide()
    for n, label in ((2, "r12p"), (16, "avt3")):
        p.show(n, alternate=True)
        p.capture(f"picker-{label}", args)
        p.hide()
    p.show(1)
    p.im.call("sstv_picker_turn", p.obj, 27)
    assert p.offset() == 23*38
    p.tap(360, 240, 28)
    p.hide()
    assert p.moves >= 30
    print(lang, "28 ARM modes, 140 row taps, cancellation, modal bounds, reverse drag, MULTI and variants OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd", type=Path, required=True, help="directory containing IC-705/")
    parser.add_argument("--ui", type=Path, help="compare with test_fusion_ui.py captures")
    parser.add_argument("--out", type=Path, help="new directory to save optional captures")
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit("test assertions are required")
    if args.out:
        args.out.mkdir(parents=True, exist_ok=False)
    target.SD = args.sd.resolve()
    for language in ("zh", "en"):
        check(args, language)


if __name__ == "__main__":
    main()
