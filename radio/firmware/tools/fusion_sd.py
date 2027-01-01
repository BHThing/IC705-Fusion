#!/usr/bin/env python3
"""IC-705 Fusion SD 文件更新、切换原厂启动和恢复。仅处理已挂载目录，不接触电台闪存。"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile
import zlib

BASE = "IC-705"
BOOT = BASE + "/BOOT.BIN"
APP = BASE + "/APP.BIN"
OFF = BASE + "/FUSBOOT.OFF"
HOLD = BASE + "/FUSION.HLD"
INDEX = "FUSION-SHA256.json"
JOURNAL = "saved-files.json"
KIND = "IC705-FUSION-SD-1"
CORE = {BOOT, APP, BASE + "/DSPPROG.BIN", BASE + "/WORLD.MAP",
        BASE + "/LANG.FNT", BASE + "/LANG.TXT"}
REQUIRED = CORE | {BASE + "/APPS/" + app + ".BIN" for app in ("SSTV", "PROP", "WEATHER")}
LIMIT = 16 * 1024 * 1024


class CardError(Exception):
    """Stop without replacing a file we cannot identify."""


def require(ok, message):
    if not ok:
        raise CardError(str(message))


def folder(path):
    p = Path(path).expanduser().absolute()
    require(p.is_dir() and not p.is_symlink(), f"请选择实际目录，不可用符号链接 {p}")
    p = p.resolve()
    require(p != Path(p.anchor) or os.name == "nt", "不能选择系统根目录")
    return p


def within(a, b):
    return a == b or a in b.parents or b in a.parents


def safe(root, rel):
    """Canonical FAT names, including on a case-sensitive host. No links."""
    p = root
    for part in rel.split("/"):
        require(part not in ("", ".", "..") and "\\" not in part and ":" not in part,
                f"路径有误 {rel}")
        matches = []
        if p.exists():
            require(p.is_dir(), f"期望目录 {p}")
            matches = [f for f in p.iterdir() if f.name.casefold() == part.casefold()]
        require(len(matches) <= 1, f"存在大小写冲突 {p / part}")
        p = matches[0] if matches else p / part
        require(not p.is_symlink() and not getattr(p, "is_junction", lambda: False)(),
                f"不允许目录链接或文件链接 {p}")
    return p


def allow(rel):
    if rel in CORE:
        return True
    if not re.fullmatch(r"IC-705/APPS/[A-Z0-9_]{1,8}\.BIN", rel):
        return False
    return Path(rel).stem not in ("APP", "BOOT", "DSPPROG", "FPGA", "FPGATEST")


def read(p):
    require(p.is_file() and not p.is_symlink() and p.stat().st_size <= LIMIT, f"文件缺失或过大 {p}")
    return p.read_bytes()


def checksum(data):
    return hashlib.sha256(data).hexdigest()


def current(p):
    return checksum(read(p)) if p.exists() else None


def image(data, rel):
    if rel not in (BOOT, APP) and not rel.startswith(BASE + "/APPS/"):
        return
    require(len(data) > 512, f"文件过短 {rel}")
    magic, ver, start, n, entry, crc, hdr = struct.unpack_from("<8s6I", data)
    expected = 0x20700000 if rel == BOOT else 0x20100000 if rel == APP else 0x20010400
    require(magic == b"IC705SDB" and ver == 1 and start == expected and entry == start
            and n == len(data) - 512 and hdr == zlib.crc32(data[:28])
            and crc == zlib.crc32(data[512:]), f"ShackBox 头、装入地址或 CRC 有误 {rel}")
    if rel.startswith(BASE + "/APPS/"):
        require(data[64:72] == b"SBXAPP1\0" and data[72:88].split(b"\0")[0] == Path(rel).stem.encode()
                and zlib.crc32(data[64:108]) == struct.unpack_from("<I", data, 108)[0],
                f"应用头或名称错误 {rel}")


def syncdir(d):
    # FAT on Windows does not support opening a directory through os.open.
    if os.name == "posix":
        fd = os.open(d, os.O_RDONLY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)


def atomic(p, data, old=None):
    """Publish only a checked temporary, never overwrite a raced edit."""
    p.parent.mkdir(parents=True, exist_ok=True)
    fd, t = tempfile.mkstemp(prefix="F705-", suffix=".tmp", dir=p.parent)
    temp = Path(t)
    try:
        with os.fdopen(fd, "wb") as file:
            file.write(data)
            file.flush()
            os.fsync(file.fileno())
        require(read(temp) == data, f"写后校验失败 {p}")
        require(not p.is_symlink() and current(p) == old, f"文件在操作中发生变化 {p}")
        os.replace(temp, p)
        syncdir(p.parent)
        require(current(p) == checksum(data), f"复读校验失败 {p}")
    finally:
        if temp.exists():
            temp.unlink()


def write_json(p, meta):
    atomic(p, (json.dumps(meta, indent=2, sort_keys=True) + "\n").encode())


def read_json(p):
    require(p.is_file() and p.stat().st_size <= 65536, f"清单缺失或过大 {p}")
    obj = json.loads(read(p))
    require(isinstance(obj, dict) and obj.get("format") == KIND, "清单版本有误")
    return obj


def check_table(t, old=False):
    require(isinstance(t, dict) and 1 <= len(t) <= 128 and REQUIRED <= t.keys(), "清单内容不完整")
    for rel, digest in t.items():
        require(allow(rel), f"不允许改写此文件 {rel}")
        require((old and digest is None and rel not in (BOOT, APP))
                or (isinstance(digest, str) and re.fullmatch("[0-9a-f]{64}", digest)),
                f"校验值错误 {rel}")
    return t


def check_data(root, table):
    for rel, expected in table.items():
        if expected is not None:
            data = read(safe(root, rel))
            require(checksum(data) == expected, f"与清单不符 {rel}")
            if root is not None and rel in (APP, BOOT):
                image(data, rel)


def package(root):
    root = folder(root)
    table = check_table(read_json(safe(root, INDEX)).get("files"))
    for rel, digest in table.items():
        data = read(safe(root, rel))
        require(data and checksum(data) == digest, f"发行包损坏 {rel}")
        image(data, rel)
    return table


def rename(src, dst):
    require(not dst.exists() and not dst.is_symlink(), f"已有同名文件 {dst}")
    os.rename(src, dst)
    syncdir(dst.parent)


def switch(card, table, stock):
    card = folder(card)
    require(not safe(card, HOLD).exists(), "更新中断，请先用备份恢复")
    boot, off = safe(card, BOOT), safe(card, OFF)
    src, dst = (boot, off) if stock else (off, boot)
    require(current(src) == table[BOOT], "引导文件不属于此版本，未更改")
    if not stock:
        check_data(card, {k: v for k, v in table.items() if k != BOOT})
    rename(src, dst)
    require(current(dst) == table[BOOT], "切换后校验失败")
    print("已停用 SD 启动，原厂系统将在下次冷启动时启动。" if stock
          else "已恢复 Fusion SD 启动。请安全弹出卡，冷启动时短按 POWER。")


def space(path, need):
    require(shutil.disk_usage(path).free >= need + 1024 * 1024, f"剩余空间不足 {path}")


def install(root, card, backup):
    root, card = folder(root), folder(card)
    backup = Path(backup).expanduser().absolute()
    require(not within(root, card) and not within(backup.resolve(), card)
            and not within(backup.resolve(), root), "发行包、SD 卡和备份目录必须相互独立")
    require(not backup.exists() and not backup.is_symlink(), "请选择一个尚不存在的电脑备份目录")
    table = package(root)
    require(not safe(card, HOLD).exists() and not safe(card, OFF).exists(),
            "有未完成更新或原厂启动标记，请先恢复")
    require(safe(card, BOOT).is_file() and safe(card, APP).is_file(),
            "只支持已有可启动 ShackBox 的卡，不做原厂首刷")
    old = {rel: current(safe(card, rel)) for rel in table}
    for rel in (BOOT, APP):
        image(read(safe(card, rel)), rel)
    if old == table:
        print("所有文件已经匹配，无需更新，未创建备份。")
        return
    space(card, sum(safe(root, k).stat().st_size for k in table if table[k] != old[k]))
    backup.mkdir(parents=True)
    space(backup, sum(safe(card, k).stat().st_size for k in old if old[k]))
    for k in old:
        if old[k]:
            atomic(safe(backup, k), read(safe(card, k)))
    check_data(backup, old)
    write_json(backup / JOURNAL, {"format": KIND, "old": old, "new": table})
    require(all(current(safe(card, k)) == old[k] for k in old), "卡上文件已变化，请重新备份")
    print(f"已核对原文件备份 {backup}")
    # As long as the files are mixed, leave the hook without BOOT.BIN.
    # A power failure then falls through to stock, not mixed code.
    hold = safe(card, HOLD)
    rename(safe(card, BOOT), hold)
    try:
        for k in sorted(table):
            if k != BOOT and old[k] != table[k]:
                data = read(safe(root, k))
                require(checksum(data) == table[k], f"发行包发生变化 {k}")
                atomic(safe(card, k), data, old[k])
        check_data(card, {k: v for k, v in table.items() if k != BOOT})
        data = read(safe(root, BOOT))
        require(checksum(data) == table[BOOT], "发行包引导文件发生变化")
        atomic(safe(card, BOOT), data)
        require(current(hold) == old[BOOT], "原引导副本发生变化，已保留")
        hold.unlink()
        syncdir(hold.parent)
        print(f"已安装并复读 {len(table)} 个文件。请安全弹出卡。")
    except (OSError, CardError) as e:
        raise CardError(f"{e}。更新中断，请勿启动开发版，请用 restore 和上述备份恢复。") from e


def restore(card, backup):
    card, backup = folder(card), folder(backup)
    require(not within(card, backup), "备份必须保存在卡外")
    meta = read_json(safe(backup, JOURNAL))
    old, new = check_table(meta.get("old"), True), check_table(meta.get("new"))
    require(old.keys() == new.keys(), "备份目录清单不一致")
    check_data(backup, old)
    boot, hold, off = safe(card, BOOT), safe(card, HOLD), safe(card, OFF)
    require(not off.exists(), "当前为原厂启动状态，请先用 resume 还原文件名")
    held = current(hold)
    actual = {k: current(safe(card, k)) for k in old}
    require(held in (None, old[BOOT], new[BOOT]), "卡上存在其他更新的保留文件")
    require(actual[BOOT] or held, "卡上找不到相应引导文件")
    for k, got in actual.items():
        require(got in (old[k], new[k]) or (k == BOOT and got is None and held),
                f"{k} 已被更改，停止恢复以保护卡上内容")
    if old == actual and not held:
        print("已经是备份版本，未更改。")
        return
    # A previously interrupted rollback may have either original BOOT as
    # the held image. Recover only known old/new hashes in this journal.
    if boot.exists() and hold.exists():
        require(current(boot) == actual[BOOT], "引导文件已变化")
        boot.unlink()
        syncdir(boot.parent)
    elif boot.exists():
        rename(boot, hold)
    for k in sorted(old):
        if k == BOOT or actual[k] == old[k]:
            continue
        target = safe(card, k)
        if old[k] is None:
            require(current(target) == new[k], f"拒绝删除被改动的 {k}")
            target.unlink()
            syncdir(target.parent)
        else:
            atomic(target, read(safe(backup, k)), actual[k])
    require(all(current(safe(card, k)) == old[k] for k in old if k != BOOT), "恢复后核对失败")
    data = read(safe(backup, BOOT))
    require(checksum(data) == old[BOOT], "备份引导文件发生变化")
    atomic(boot, data)
    require(current(hold) in (old[BOOT], new[BOOT]), "已保留异常引导文件")
    hold.unlink()
    syncdir(hold.parent)
    print("已恢复更新前的 ShackBox 程序文件。用户设置和照片保持原样。")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("action", choices=("verify", "status", "install", "stock", "resume", "restore"))
    ap.add_argument("--card", type=Path, help="SD 卡根目录，内含 IC-705 文件夹")
    ap.add_argument("--backup", type=Path, help="电脑上单独的备份目录")
    ap.add_argument("--package", type=Path, default=Path(__file__).resolve().parent, help="发行包根目录")
    a = ap.parse_args(argv)
    if a.action != "verify" and not a.card:
        ap.error("需要 --card")
    if a.action in ("install", "restore") and not a.backup:
        ap.error("需要 --backup")
    if a.action == "restore":
        restore(a.card, a.backup)
    elif a.action == "install":
        install(a.package, a.card, a.backup)
    else:
        files = package(a.package)
        if a.action == "verify":
            print(f"发行包 {len(files)} 个文件校验通过。")
        elif a.action == "status":
            card = folder(a.card)
            matches = sum(current(safe(card, k)) == h for k, h in files.items())
            print(f"SD 文件与发行包匹配 {matches}/{len(files)}")
            for k in (BOOT, HOLD, OFF):
                print(k, "存在" if safe(card, k).is_file() else "无")
        else:
            switch(a.card, files, a.action == "stock")


if __name__ == "__main__":
    try:
        main()
    except (CardError, OSError, ValueError, TypeError) as exc:
        sys.exit(f"操作未完成。{exc}")
