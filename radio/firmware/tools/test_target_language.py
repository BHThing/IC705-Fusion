#!/usr/bin/env python3
"""Exercise the language tables and independent LVGL screens in release ARM binaries.

Use only your own trusted build and the matching SD staging directory.
The application payload must match its ELF and raw build. There is no
radio, networking, boot, physical SD card, or transmission in this test.
All FAT sectors are simulated in memory. Rendering uses the real GUI
functions and a synthetic RGB565 display with an in-memory flush handler.
"""

from __future__ import annotations

import argparse
from functools import lru_cache
import json
from pathlib import Path
import re
import struct
import zlib

from elftools.elf.elffile import ELFFile
from PIL import Image as PIL
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UcError
from unicorn import arm_const as arm
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC

import kit_language as kl
import lang
from test_page_language import app_list

ROOT = Path(__file__).resolve().parents[2]
SD: Path

MEM = 0x30000000
STACK = 0x31FF0000
RETURN = 0x31FFF000
REGS = [arm.UC_ARM_REG_R0, arm.UC_ARM_REG_R1, arm.UC_ARM_REG_R2, arm.UC_ARM_REG_R3]


@lru_cache(maxsize=3)
def _symbols(path, stamp, size, base):
    """Reuse the symbol lookup only, never RAM or the checked payload."""
    del stamp, size  # file identity is part of the cache key
    with path.open("rb") as f:
        elf=ELFFile(f)
        assert elf['e_entry']==base
        addr, sizes = {}, {}
        for sym in elf.get_section_by_name('.symtab').iter_symbols():
            if not sym.name or not sym['st_value']:
                continue
            if sym.name=='power_off' and sym['st_info']['bind']!='STB_GLOBAL':
                continue  # Bluetooth also has a file-local power_off
            addr[sym.name]=sym['st_value']
            if sym.name in ('view','power_off','dc_handoff'):
                sizes[sym.name]=sym['st_size']
    return addr,sizes


class Image:
    def __init__(self, name):
        self.name = name
        raw = ROOT / "firmware/src/build" / ("app" if name == "APP" else "apps") / (name + ".raw")
        path = SD / "IC-705" / ("" if name == "APP" else "APPS") / (name + ".BIN")
        data = path.read_bytes()
        magic, version, base, size, entry, crc = struct.unpack_from("<8s5I", data)
        body = data[512:]
        assert body == raw.read_bytes() and magic == b"IC705SDB" and version == 1
        assert size == len(body) and entry == base and zlib.crc32(body) == crc
        symbols=raw.with_suffix(".elf")
        stat=symbols.stat()
        sym,sz=_symbols(symbols,stat.st_mtime_ns,stat.st_size,base)
        self.addr=sym.copy()
        self.sizes=sz.copy()
        self.cpu = c = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        c.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_A9)
        c.mem_map(0x20000000, 0x1000000)
        c.mem_map(MEM, 0x02000000)
        c.mem_write(base, body)
        c.reg_write(arm.UC_ARM_REG_C1_C0_2, 0xF00000)
        c.reg_write(arm.UC_ARM_REG_FPEXC, 1 << 30)
        self.put = c.mem_write
        self.get = lambda pos, n: bytes(c.mem_read(pos, n))

    def call(self, symbol, *args, budget=20000000):
        c = self.cpu
        c.reg_write(arm.UC_ARM_REG_SP, STACK)
        c.reg_write(arm.UC_ARM_REG_LR, RETURN)
        for reg, x in zip(REGS, args):
            c.reg_write(reg, x & 0xFFFFFFFF)
        if len(args) > 4:
            c.mem_write(STACK, struct.pack("<%dI" % (len(args) - 4), *args[4:]))
        try:
            c.emu_start(self.addr[symbol], RETURN, count=budget)
        except UcError as e:
            raise RuntimeError(f"{self.name} {symbol} at {c.reg_read(arm.UC_ARM_REG_PC):08x}") from e
        assert c.reg_read(arm.UC_ARM_REG_PC) == RETURN, (
            symbol,
            "instruction budget",
            hex(c.reg_read(arm.UC_ARM_REG_PC)),
        )
        assert c.reg_read(arm.UC_ARM_REG_SP) == STACK
        return c.reg_read(REGS[0])

    def integers(self, pos, n=1):
        return struct.unpack("<%dI" % n, self.get(pos, 4 * n))

    def string(self, pos):
        return self.get(pos, 512).split(b"\0", 1)[0].decode("utf-8")


def languages(img):
    en = dict(lang.load_english())
    keys = {lang.fnv1a(key): key for key in en}
    full = lang.read((ROOT / "firmware/src/ui/lang/zh.txt").read_bytes(), en).entries
    assert len(full) == len(en) == len(keys)
    (n,) = img.integers(img.addr["lang_str_n"])
    # The fixture checks P2.1 ID counts and field offsets. Review
    # these in ui/lang.h if the ABI or the catalog size changes.
    assert n == (2748 if img.name == "APP" else 3982), (img.name, n)
    order = [keys[h] for h in img.integers(img.addr["lang_key_hash"], n - 1)]
    assert len(set(order)) == n - 1
    if img.name == "APP":
        selected = set(order)
    else:
        meta = json.loads((ROOT / "firmware/src/build/words" / (img.name + ".json")).read_text())
        selected = set(meta["keys"])
        assert selected < set(order)

    def verify(expected):
        for i, k in enumerate(order, 1):
            actual = img.string(img.call("lang_str", i, budget=150))
            want = expected[k] if k in selected else ""
            assert actual == want, (i, k, actual, want)

    verify(en)
    raw = (SD / "IC-705/LANG.TXT").read_bytes()
    f, work, arena = MEM, MEM + 0x1000, MEM + 0x50000
    # ARMv7 EABI offsets, see struct lang_load in ui/lang.h, P2.1 (STR_N=3982).
    index_bytes = ((n * 17 + 31) // 32) * 4

    def load(data, capacity=0, chunk=4096):
        assert img.call("lang_begin", f, arena if capacity else 0, capacity) == 0
        img.put(f + 1028, b"\x01")
        img.put(work, data)
        for start in range(0, len(data), chunk):
            img.call("lang_feed", f, work + start, min(len(data) - start, chunk))
        taken = img.call("lang_end", f)
        if taken != 0xFFFFFFFF:
            assert 0 < taken < n and img.integers(f + 1012)[0] == 0
            assert img.get(f + 1028, 3) == b"\1\1\0"
        return taken, img.integers(f + 1000)[0]

    # Old language files and kana are intentionally invalid test data.
    for bad in ["LANG_NAME=Français\n", "LANG_NAME=ja\n", "LANG_NAME=简体中文\nBANDPOP_BAND=\u3042\n"]:
        assert load(bad.encode())[0] == 0xFFFFFFFF
    assert img.string(img.call("lang_str", 1)) == "English"
    taken, used = load(raw)
    assert taken == sum(1 for k in selected if en[k] != full[k])
    assert used == sum(len(full[k].encode()) + 1 for k in selected if en[k] != full[k]), used
    if img.name != "APP":
        assert (taken, used) == (meta["overrides"], meta["chinese"])
    img.put(arena - 4, b"TEST")
    img.put(arena + index_bytes + used, b"STOP")
    assert load(raw, index_bytes + used, 257) == (taken, used)
    verify(full)
    assert img.get(arena - 4, 4) + img.get(arena + index_bytes + used, 4) == b"TESTSTOP"
    print(
        img.name,
        n - 1,
        "IDs matched twice;",
        len(selected),
        "keys retained;",
        taken,
        "overrides;",
        index_bytes + used,
        "bytes, guards intact.",
        flush=True,
    )


def sectors(files, spc=1, fat32=True):
    # Sparse fragmented FAT16/FAT32 with a single directory, one FAT.
    # The card is read by the ARM program's own FAT driver.
    clusters = 68000 if fat32 else 8192
    rs = 32 if fat32 else 1
    item = 4 if fat32 else 2
    fat_len = ((clusters + 2) * item + 511) // 512
    root_size = 0 if fat32 else 2
    data = rs + fat_len + root_size
    bs = bytearray(512)
    bs[:3] = bytes.fromhex("eb5890")
    bs[3:11] = b"FUSION17"
    struct.pack_into("<HBHBH", bs, 11, 512, spc, rs, 1, 16 * root_size)
    bs[21] = 0xF8
    struct.pack_into("<H", bs, 22, 0 if fat32 else fat_len)
    struct.pack_into("<I", bs, 32, data + clusters * spc)
    if fat32:
        struct.pack_into("<I", bs, 36, fat_len)
        struct.pack_into("<I", bs, 44, 2)
    bs[510:] = b"\x55\xaa"
    fat = bytearray(fat_len * 512)
    end = 0x0FFFFFFF if fat32 else 0xFFFF

    def mark(i, val):
        fat[item * i : item * i + item] = int.to_bytes(val, item, "little")

    for j in range(4):
        mark(j, end if j else end - 7)
    out = {0: bytes(bs)}

    def record(name, attr, cluster, length):
        e = bytearray(32)
        e[:11] = name
        e[11] = attr
        struct.pack_into("<HI", e, 26, cluster, length)
        return e

    out[rs + fat_len] = bytes(record(b"IC-705     ", 16, 3, 0)).ljust(512, b"\0")
    sub = bytearray(512)
    sub[:32] = record(b".          ", 16, 3, 0)
    sub[32:64] = record(b"..         ", 16, 0, 0)
    cur = 8
    for i, (name, buf) in enumerate(files.items(), 2):
        cap = spc * 512
        sub[i * 32 : (i + 1) * 32] = record(name, 32, cur, len(buf))
        for a in range(0, len(buf), cap):
            mark(cur, end if a + cap >= len(buf) else cur + 3)
            for o in range(0, cap, 512):
                out[data + (cur - 2) * spc + o // 512] = buf[a + o : a + o + 512].ljust(512, b"\0")
            cur += 3
    assert cur < clusters
    out[data + spc] = bytes(sub)
    for i in range(fat_len):
        out[rs + i] = bytes(fat[512 * i : 512 * i + 512])
    return out


def words(img, zh):
    assert "lang_en_pool" not in img.addr and "lang_str_n" not in img.addr
    if img.name not in kl.WITH_STATION:
        return
    en = dict(lang.load_english())
    book = lang.read(kl.ZH.read_bytes(), en).entries if zh else en
    enum = (kl.SRC / "ui/str_id.h").read_text().split("enum str_id {")[1].split("}")[0]
    keys = re.findall(r"^\s*STR_([A-Z0-9_]+),", enum, re.M)
    assert keys[0] == "NONE" and keys[1] == "LANG_NAME" and len(keys) >= 3982
    for key in kl.station_keys():
        value = img.string(img.call("lang_str", keys.index(key), budget=200))
        assert value == book[key], (img.name, key, value, book[key])
    for n in (0, 1, 0xFFFFFFFF):
        assert img.string(img.call("lang_str", n)) == ""


def glyphs(img, font):
    face = img.addr["kit_face"]
    (glyph_count,) = img.integers(img.addr["kit_glyph_count"])
    (capacity,) = img.integers(img.addr["kit_face_bytes"])
    raw = img.call("lfont_glyph_data", face)
    offset = 16 + font[12] * 16
    for i in range(font[12]):
        px, bpp, h, b, n, _, bitmap, _ = struct.unpack_from("<4BHHII", font, 16 + i * 16)
        cp = offset + 8 * n
        bitmap_start = cp + ((2 * n + 3) & ~3)
        if px == 14:
            break
        offset = bitmap_start + bitmap
    assert px == 14 and bpp == 2
    mask = img.get(img.addr["kit_glyph_mask"], (n + 7) // 8)
    indices = [i for i in range(n) if mask[i // 8] & (1 << (i % 8))]
    assert len(indices) == glyph_count
    codes = struct.unpack_from(f"<{n}H", font, cp)
    newcp = raw + glyph_count * 8
    cps = struct.unpack(f"<{glyph_count}H", img.get(newcp, glyph_count * 2))
    assert tuple(codes[i] - codes[indices[0]] for i in indices) == cps
    pixels = newcp + ((glyph_count * 2 + 3) & ~3)
    used = 0
    for k, i in enumerate(indices):
        d, w, h, x, y = struct.unpack_from("<IBBbb", font, offset + 8 * i)
        at = d & 0xFFFFF
        nbytes = (w * h * bpp + 7) // 8
        assert img.get(raw + 8 * k, 8) == struct.pack("<IBBbb", (d & ~0xFFFFF) | used, w, h, x, y)
        assert img.get(pixels + used, nbytes) == font[bitmap_start + at : bitmap_start + at + nbytes]
        used += nbytes
    assert pixels + used <= face + capacity
    return (glyph_count, pixels + used - face, capacity)


def boot(img, kind, spc=1, fat32=True, raw=None, font=None, ok=None, timeout=False, fail_at=-1):
    if raw is None:
        raw = (SD / "IC-705/LANG.TXT").read_bytes()
    if font is None:
        font = (SD / "IC-705/LANG.FNT").read_bytes()
    files = {b"LANG    TXT": raw, b"LANG    FNT": font}
    blocks = sectors({k: v for k, v in files.items() if v}, spc, fat32)
    calls = []

    def read(uc, addr, size, user):
        sector, n, dest = [uc.reg_read(r) for r in REGS[:3]]
        assert n in (1, 2) and dest % 4 == 0
        calls.append((sector, n))
        rc = 0
        if len(calls) == fail_at:
            rc = 1
        else:
            body = b"".join(blocks[i] for i in range(sector, sector + n))
            assert len(body) == 512 * n
            img.put(dest, body)
        uc.reg_write(REGS[0], rc)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    addr = img.addr["sd_read"]
    hook = img.cpu.hook_add(UC_HOOK_CODE, read, begin=addr, end=addr)
    assert img.call("fat_mount") == 0
    img.put(MEM, b"IC-705\x00")
    assert img.call("fat_find_in", 0, MEM, 1, img.addr["ic705_dir"], MEM + 64) == 0
    assert img.integers(img.addr["ic705_dir"]) == (3,)
    before = len(calls)
    assert not img.call("kit_legacy_ready")
    if timeout:
        img.call("kit_legacy_apply")
        assert not img.call("kit_zh")
    img.call("kit_legacy_read", 90 if kind == "zh" else 0, budget=18000000)
    assert img.call("kit_legacy_ready") and not img.call("kit_zh")
    if kind == "en":
        assert len(calls) == before
    img.call("kit_legacy_apply")
    img.call("kit_legacy_apply")
    img.cpu.hook_del(hook)
    if ok is None:
        ok = kind == "zh" and not timeout
    result = img.call("kit_zh")
    assert result == int(ok), (img.name, kind, ok, result, len(calls))
    words(img, result)
    details = glyphs(img, font) if ok else ()
    print(img.name, kind, "reads", len(calls), "font", details, flush=True)
    return len(calls)


def negative(name):
    txt = (SD / "IC-705/LANG.TXT").read_bytes()
    font = (SD / "IC-705/LANG.FNT").read_bytes()
    full = kl.ZH.read_bytes()

    def check(note, ok=False, **kw):
        print(note, end=" ", flush=True)
        return boot(Image(name), "zh", ok=ok, **kw)

    n = check("ok", True)
    check("full-zh", True, raw=full)
    check("fat16-spc4", True, fat32=False, spc=4)
    check("fat32-spc8", True, spc=8)
    check("slow", timeout=True)
    check("missing-text", raw=b"")
    check("missing-font", font=b"")
    check("legacy-text", raw="LANG_NAME=日本語\n".encode())
    check("short", raw=txt[:-1])
    check("changed", raw=txt[:10] + bytes([txt[10] ^ 1]) + txt[11:])
    check("truncated", font=font[:-1])
    check("big", font=font + bytes(256 * 1024 + 1 - len(font)))
    for i, desc in (
        (0, "signature"),
        (8, "length"),
        (12, "face-count"),
        (32, "wrong-size"),
        (33, "wrong-bpp"),
        (36, "glyph-count"),
    ):
        check(desc, font=font[:i] + bytes([font[i] ^ 1]) + font[i + 1 :])
    first = 16 + font[12] * 16
    one = struct.unpack_from("<H", font, 20)[0]
    offset = first + 8 * one + ((one * 2 + 3) & ~3) + struct.unpack_from("<I", font, 24)[0]
    count = struct.unpack_from("<H", font, 36)[0]
    idx = offset + 8 * count
    check("wrong-charset", font=font[:idx] + bytes([font[idx] ^ 1]) + font[idx + 1 :])
    for value, desc in (
        (bytes([255]) * 8, "invalid-descriptor"),
        (bytes([0, 0, 0, 0, 255, 255, 0, 0]), "oversize"),
        (b"\xff\xff\x0f" + bytes(5), "invalid-offset"),
    ):
        check(desc, font=font[:offset] + value * count + font[idx:])
    for step in (4, 5, 7, 10, 53, n // 2, n - 45, n - 3, n):
        check("read-failure-" + str(step), fail_at=step)
    print("PASS", name)


def rgb(frame):
    assert len(frame) == 480 * 272 * 2
    b = bytearray()
    for (pix,) in struct.iter_unpack("<H", frame):
        b.extend([(pix >> 11) * 255 // 31, ((pix >> 5) & 63) * 255 // 63, (pix & 31) * 255 // 31])
    return PIL.frombytes("RGB", (480, 272), bytes(b))


TEMP = MEM + 0x200000


def labels(img, display):
    entries = []
    seen = set()

    def read(o, level):
        if not img.call("lv_obj_is_visible", o):
            return
        if img.call("lv_obj_check_type", o, img.addr["lv_label_class"]):
            s = img.string(img.call("lv_label_get_text", o))
            if s:
                img.call("lv_obj_get_coords", o, TEMP)
                area = struct.unpack("<iiii", img.get(TEMP, 16))
                font = img.call("lv_obj_get_style_prop", o, 0, 90)
                assert 0x20000000 <= font < 0x21000000, (hex(font), s)
                for c in set(s):
                    if ord(c) < 127 or (font, c) in seen:
                        continue
                    seen.add((font, c))
                    assert img.call("lv_font_get_glyph_dsc", font, TEMP + 96, ord(c), 0), (
                        img.name,
                        s,
                        c,
                    )
                entries.append([level, s, list(area)])
        count = img.call("lv_obj_get_child_count", o)
        assert count < 500
        for i in range(count):
            read(img.call("lv_obj_get_child", o, i), level + 1)

    read(img.call("lv_screen_active"), 0)
    if "lv_layer_top" in img.addr:
        read(img.call("lv_layer_top"), 100)
    assert entries
    return entries


def setcase(img, case):
    name = img.name
    if case == "boot":
        return
    if case in ("error", "listen", "pause", "tone"):
        v = {"error": -1, "listen": 1, "pause": 2, "tone": 1}[case]
        img.put(img.addr["run_state"], struct.pack("<i", v))
        if case == "tone":
            assert name == "NWRSAME"
            # struct same_view at this ABI ends with five 32-bit fields.
            assert img.sizes["view"] == 0x610
            img.put(img.addr["view"] + 0x610 - 20, struct.pack("<5I", 1, 1000, 7, 3600123, 1))
            img.put(img.addr["county_found"], struct.pack("<I", 1))
    if case in ("fast", "slow", "turbo"):
        assert name == "JS8"
        img.put(img.addr["sub_i"], struct.pack("<i", {"fast": 1, "turbo": 2, "slow": 3}[case]))
    # Fixed local fixtures. Illustrate layout without a receiver or GPS.
    if case == "world":
        img.put(TEMP + 1024, b"TEST01,OM89\nTEST02,FN31\nTEST03,IO91\n\0")
        img.call("hc_ui_set_stations", TEMP + 1024)
        img.call("hc_ui_set_start_utc", 1781529600, 0)
    if case in ("lookup", "nocall"):
        img.put(TEMP + 1024, (b"TEST01\0" if case == "lookup" else b"\0"))
        img.call("hc_ui_lookup_call", TEMP + 1024)
        img.call("hc_ui_view", 1)
    img.call("gui_tick", budget=70000000)
    if case in ("key", "qso", "stn"):
        p = TEMP + 4096
        img.put(p, bytes(2048))
        if case == "stn":
            img.put(p, b"TEST01\x00")
            img.call("stn_ui_open", p)
        else:
            for j, text in enumerate(["TEST01" if case == "qso" else "", name, "", "59", "59"]):
                img.put(p + 64 * j, text.encode() + b"\0")
            img.call("kit_qso_log", *(p + 64 * i for i in range(5)))
    if case == "main" and name == "JS8":
        img.call("js8_dict_text", TEMP + 512, 64)
        dictionary = img.string(TEMP + 512)
        assert dictionary and ("词典" in dictionary) == bool(img.call("kit_zh"))
        print("dictionary", dictionary, flush=True)


def view(name, kind, save, cases):
    img = Image(name)
    # GIC priority register for single-threaded FreeRTOS critical sections.
    img.cpu.mem_map(0xE8202000, 4096)
    frame = bytearray(480 * 272 * 2)

    def flush(uc, addr, size, user):
        area = uc.reg_read(REGS[1])
        pixels = uc.reg_read(REGS[2])
        xs, ys, xe, ye = struct.unpack("<iiii", img.get(area, 16))
        assert 0 <= xs <= xe < 480 and 0 <= ys <= ye < 272
        row = (xe - xs + 1) * 2
        data = img.get(pixels, row * (ye - ys + 1))
        for y in range(ys, ye + 1):
            dest = (y * 480 + xs) * 2
            frame[dest : dest + row] = data[(y - ys) * row : (y - ys + 1) * row]

    base = img.addr["lv_display_flush_ready"]
    img.cpu.hook_add(UC_HOOK_CODE, flush, begin=base, end=base)
    img.call("lv_init")
    display = img.call("lv_display_create", 480, 272)
    img.call("lv_display_set_color_format", display, 0x12)
    img.call("lv_display_set_buffers", display, MEM, 0, 480 * 40 * 2, 0)
    img.call("lv_display_set_flush_cb", display, base)
    screen = img.call("lv_screen_active")
    img.call("lv_obj_set_style_bg_color", screen, 0x10141C, 0)
    boot(img, kind)
    # MAP's normal app_def.start() attaches the standalone canvas before
    # FreeRTOS runs gui_build. Call just its non-peripheral setup here.
    if name == "MAP":
        img.call("map_render_init")
    img.call("gui_build", screen, budget=70000000)
    for case in cases:
        tag = name + "-" + case
        setcase(img, case)
        img.call("lv_refr_now", display, budget=100000000)
        im = rgb(frame)
        assert len(im.getcolors(480 * 272)) > 4
        im.save(save / (tag + ".png"))
        rec = labels(img, display)
        assert all(0 <= x <= r < 480 and 0 <= y <= b < 272 for _, _, (x, y, r, b) in rec), tag
        (save / (tag + ".json")).write_text(
            json.dumps(rec, ensure_ascii=False, indent=1), encoding="utf-8"
        )
        print(tag, kind, len(rec), flush=True)


def run(save, kind, apps):
    save.mkdir(exist_ok=True, parents=True)
    for name in apps:
        cases = ["boot", "main"]
        if name in ("ALE", "CWSKIM", "JT9", "NWRSAME", "WEFAX"):
            cases += ["listen"]
            if name == "CWSKIM":
                cases.append("pause")
            if name == "NWRSAME":
                cases.append("tone")
            cases.append("error")
        if name == "JS8":
            cases.extend(["fast", "turbo", "slow"])
        if name == "HAMCLOCK":
            cases.extend(["world", "nocall", "lookup"])
        view(name, kind, save, cases)
        if name in kl.WITH_STATION:
            view(name, kind, save, ["stn"])
        if name in ("JS8", "FREEDV", "CWSKIM"):
            view(name, kind, save, ["key"])
            view(name, kind, save, ["qso"])


def main():
    global SD
    if not __debug__:
        raise SystemExit("test assertions are required, do not use python -O")
    pages = app_list()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--sd", type=Path, required=True, help="trusted staging directory containing IC-705/"
    )
    parser.add_argument("--out", type=Path, required=True, help="new capture directory")
    parser.add_argument("--only", action="append", choices=["APP", *pages, *kl.SCREENS])
    parser.add_argument("--skip-damage", action="store_true", help="omit card fault injection")
    args = parser.parse_args()
    SD = args.sd.resolve()
    if not (SD / "IC-705/LANG.TXT").is_file() or not (SD / "IC-705/LANG.FNT").is_file():
        parser.error("missing staging directory or language files")
    if args.out.exists():
        parser.error("choose a new --out directory")
    args.out.mkdir(parents=True)
    names = set(args.only or ["APP", *pages, *kl.SCREENS])
    for name in sorted(names - set(kl.SCREENS)):
        languages(Image(name))
    standalone = sorted(names.intersection(kl.SCREENS))
    if standalone:
        for code in ("zh", "en"):
            run(args.out / code, code, standalone)
        zh = {p.name for p in (args.out / "zh").glob("*.png")}
        en = {p.name for p in (args.out / "en").glob("*.png")}
        assert zh == en
        for p in zh:
            assert (args.out / "zh" / p).read_bytes() != (args.out / "en" / p).read_bytes(), p
        if not args.only:
            assert len(zh) == 49
        print(len(zh), "bilingual screen pairs verified")
        if not args.skip_damage:
            for name in standalone:
                negative(name)
    print("verified", len(names), "ARM application images")


if __name__ == "__main__":
    main()
