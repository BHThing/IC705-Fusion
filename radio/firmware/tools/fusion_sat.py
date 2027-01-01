#!/usr/bin/env python3
"""IC-705 Fusion P2.1 业余卫星接收资料准备工具。只在电脑上生成文件。
可选 AMSAT 或 CelesTrak，亦可离线检查本地 TLE 文件。不会访问电台或上传位置。
"""
from __future__ import annotations

import argparse
import calendar
import datetime as dt
from dataclasses import dataclass
from http.client import HTTPException
from pathlib import Path
import re
import sys
import tempfile
from urllib.request import build_opener, HTTPRedirectHandler, Request

URLS = {
    "amsat": "https://www.amsat.org/tle/current/nasabare.txt",
    "celestrak": "https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=tle",
}
UTC = dt.timezone.utc
DOWNLOAD_MAX = 1024 * 1024
TLE_LIMIT = 48 * 1024
TABLE_LIMIT = 8 * 1024
CHANNEL_LIMIT = 24
MODES = {"FM", "AM", "USB", "LSB", "CW"}


class DataError(ValueError):
    """Report input errors without writing a partial pair."""


class DirectHTTPS(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        raise DataError("数据源返回重定向。请使用本地文件，或选择另一个来源。")


@dataclass(frozen=True)
class Channel:
    number: int
    hz: int
    mode: str
    name: str

    def line(self):
        return f"{self.number:05d} {self.hz // 1000000}.{self.hz % 1000000:06d} {self.mode} {self.name}"


@dataclass(frozen=True)
class Element:
    number: int
    epoch: dt.datetime
    first: str
    second: str


def fetch(source):
    request = Request(URLS[source], headers={"User-Agent": "IC705-Fusion-P2/1.0 (ham satellite data)",
                                            "Accept": "text/plain", "Accept-Encoding": "identity"})
    with build_opener(DirectHTTPS).open(request, timeout=20) as res:
        if res.status != 200 or res.geturl() != URLS[source]:
            raise DataError("星历服务器未返回预期文件")
        if res.headers.get_content_type() == "text/html":
            raise DataError("收到网页，无法读取星历")
        return bounded(res, DOWNLOAD_MAX)


def bounded(file, cap):
    raw = file.read(cap + 1)
    if not raw or len(raw) > cap or b"\0" in raw:
        raise DataError(f"空文件、含空字节或超过 {cap} 字节")
    return raw


def local(path, cap):
    if not path.is_file():
        raise DataError(f"找不到文件 {path}")
    with path.open("rb") as file:
        return bounded(file, cap)


def sample_path():
    root = Path(__file__).resolve().parent
    sample = root / "SATS.TXT"
    if sample.is_file():
        return sample
    return root.parent / "docs" / "sat" / "SATS.TXT"


def channels(raw, selected):
    """Use sat_list.c's input grammar, limited to the P2.1 receiver's tuning bands."""
    items = []
    for no, row in enumerate(raw.decode("utf-8-sig").splitlines(), 1):
        row = row.strip()
        if not row or row.startswith("#"):
            continue
        problem = f"下行表第 {no} 行"
        fields = row.split(None, 3)
        if len(fields) < 3 or not re.fullmatch(r"[0-9]{1,6}", fields[0]):
            raise DataError(f"{problem} 需要 NORAD 编号、MHz、模式及可选名称")
        cat = int(fields[0])
        if not 0 < cat <= 339999:
            raise DataError(f"{problem} 编号超出普通 TLE 和 Alpha-5 的范围")
        if not re.fullmatch(r"[0-9]{1,4}(?:\.[0-9]{1,6})?", fields[1]):
            raise DataError(f"{problem} 请用 MHz，最多 6 位小数")
        whole, _, part = fields[1].partition(".")
        hz = int(whole) * 1000000 + int(part.ljust(6, "0"))
        if not (30000 <= hz < 200000000 or 400000000 <= hz < 470000000):
            raise DataError(f"{problem} 超出开发版的常用接收范围")
        mode = fields[2].upper()
        if mode not in MODES:
            raise DataError(f"{problem} 模式可选 FM、AM、USB、LSB、CW")
        name = fields[3] if len(fields) == 4 else str(cat)
        if not re.fullmatch(r"[ -~]{1,15}", name):
            raise DataError(f"{problem} 名称需为 1 至 15 个可打印 ASCII 字符")
        items.append(Channel(cat, hz, mode, name))
    for value in selected:
        def matches(c):
            return ((value.isascii() and value.isdigit() and len(value) <= 6 and
                     int(value) == c.number) or value.casefold() == c.name.casefold())
        if not any(matches(c) for c in items):
            raise DataError(f"下行表中找不到 {value}")
    if selected:
        names = {s.casefold() for s in selected}
        numbers = {int(s) for s in selected if s.isascii() and s.isdigit() and len(s) <= 6}
        items = [c for c in items if c.number in numbers or c.name.casefold() in names]
    if not 1 <= len(items) <= CHANNEL_LIMIT:
        raise DataError("请用 --only 选择 1 至 24 条下行记录")
    if len({c.name.casefold() for c in items}) != len(items):
        raise DataError("名称重复，请给每条记录使用不同名称")
    if len({(c.number, c.hz, c.mode) for c in items}) != len(items):
        raise DataError("同一颗卫星存在重复的下行频率与模式")
    return items


def tle_id(field):
    alpha = "ABCDEFGHJKLMNPQRSTUVWXYZ"
    if re.fullmatch(r"[A-HJ-NP-Z][0-9]{4}", field):
        return (alpha.index(field[0])+10)*10000 + int(field[1:])
    if not re.fullmatch(r" *[0-9]{1,5}", field) or int(field) == 0:
        raise DataError("TLE 编号无效")
    return int(field)


def tle_pair(first, second):
    for i, line in enumerate((first, second), 1):
        if len(line) != 69 or not line.startswith(f"{i} ") or not line.isprintable():
            raise DataError(f"TLE 的第 {i} 行格式有误")
        total = sum(int(c) if c.isdigit() else int(c == "-") for c in line[:68])
        if str(total % 10) != line[68]:
            raise DataError(f"TLE 第 {i} 行校验和错误")
    number = tle_id(first[2:7])
    if number != tle_id(second[2:7]):
        raise DataError("两行的 NORAD 编号不一致")
    if not re.fullmatch(r"[0-9]{5}\.[0-9]{8}", first[18:32]):
        raise DataError("TLE 历元格式有误")
    yr = int(first[18:20])
    year = yr + (2000 if yr < 57 else 1900)
    day = int(first[20:23])
    if not 1 <= day <= (366 if calendar.isleap(year) else 365):
        raise DataError("TLE 历元日期超出当年范围")
    # Day fractions have eight decimal places, exactly 864 microseconds each.
    epoch = dt.datetime(year, 1, 1, tzinfo=UTC) + dt.timedelta(
        days=day-1, microseconds=int(first[24:32])*864)
    if not (re.fullmatch(r"[ +-]\.[0-9]{8}", first[33:43]) and
            all(re.fullmatch(r"[ +-][0-9]{5}[+-][0-9]", first[start:start+8])
                for start in (44, 53))):
        raise DataError("TLE 轨道导数或阻力项格式有误")
    angles = [second[p:p+8] for p in (8, 17, 34, 43)]
    if not all(re.fullmatch(r" *[0-9]{1,3}\.[0-9]{4}", a) for a in angles):
        raise DataError("TLE 角度格式有误")
    if not float(angles[0]) <= 180 or any(float(a) >= 360 for a in angles[1:]):
        raise DataError("TLE 角度超出范围")
    if not (re.fullmatch(r"[0-9]{7}", second[26:33]) and
            re.fullmatch(r" ?[0-9]{1,2}\.[0-9]{8}", second[52:63]) and
            float(second[52:63]) > 0):
        raise DataError("TLE 偏心率或平均运动格式有误")
    return Element(number, epoch, first, second)


def elements(raw, needed, now):
    """Only keep selected IDs. A malformed record never displaces a good one."""
    try:
        lines = raw.decode("utf-8-sig").splitlines()
    except UnicodeError as error:
        raise DataError("星历不是 UTF-8 或 ASCII 文本") from error
    candidates = {}
    warnings = []
    for i, a in enumerate(lines):
        if not a.startswith("1 "):
            continue
        try:
            if tle_id(a[2:7]) not in needed:
                continue
            if i+1 == len(lines):
                raise DataError("缺少第二行")
            b = lines[i+1]
            if not (a.isascii() and b.isascii()):
                raise DataError("星历数值行含非 ASCII 字符")
            entry = tle_pair(a.rstrip(), b.rstrip())
            age = now - entry.epoch
            if not -dt.timedelta(days=1) <= age <= dt.timedelta(days=7):
                raise DataError(f"历元 {entry.epoch.date()} 超出电台的新鲜度窗口")
            prior = candidates.get(entry.number)
            if not prior or entry.epoch > prior.epoch:
                candidates[entry.number] = entry
        except DataError as err:
            warnings.append(f"星历第 {i+1} 行，编号 {a[2:7]!r}　{err}")
    return candidates, warnings


def prepare(tle, items, now, source):
    if now.tzinfo is None:
        raise DataError("校对时间需要时区")
    now = now.astimezone(UTC)
    wanted = {c.number for c in items}
    found, warnings = elements(tle, wanted, now)
    missing = wanted - found.keys()
    if missing:
        detail = "\n".join(warnings[:10])
        raise DataError("缺少有效的近期星历　" + ", ".join(str(i) for i in sorted(missing)) +
                        "。请核对数据源和本机时间，或用 --only 单选可用卫星。\n" + detail)
    table = []
    data = []
    used = set()
    report = [
        "IC-705 Fusion P2.1　接收资料核对",
        f"检查时间　{now:%Y-%m-%d %H:%M:%S} UTC",
        f"星历来源　{source}",
        "仅为接收示例。卫星状态和下行频率需向运营方核对。保持发射关闭。",
        "只将 IC-705/SAT 目录内的两个文本文件作为一对使用。",
        "历元与检查时间相差不得早于七天前或晚于一天后。",
        "",
    ]
    for item in items:
        entry = found[item.number]
        if item.number not in used:
            used.add(item.number)
            data.extend([f"NORAD {item.number}", entry.first, entry.second])
        table.append(item.line())
        report.append(f"{item.line()}　历元 {entry.epoch:%Y-%m-%d %H:%M:%S} UTC")
    raw = ("\r\n".join(data) + "\r\n").encode("ascii")
    cfg = ("\r\n".join(table) + "\r\n").encode("ascii")
    if len(raw) > TLE_LIMIT or len(cfg) > TABLE_LIMIT:
        raise DataError("输出将超过卡上文件大小限制")
    deadline = min(x.epoch for x in found.values()) + dt.timedelta(days=7)
    report.extend(["", f"最迟应在 {deadline:%Y-%m-%d %H:%M:%S} UTC 前更新。",
                   f"共 {len(used)} 颗卫星、{len(items)} 条下行。TLE.TXT {len(raw)} 字节，SATS.TXT {len(cfg)} 字节。"])
    if warnings:
        report += ["", f"另跳过 {len(warnings)} 个异常条目"] + warnings[:10]
    return raw, cfg, "\n".join(report) + "\n"

def publish(out, raw, cfg, report):
    # A new staging directory must be on the same filesystem as its destination.
    if not out.name or out.is_symlink() or out.exists():
        raise DataError("请为 --out 指定尚不存在的新目录，不要指向 SD 卡")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as temp:
        stage = Path(temp)/"bundle"
        radio = stage/"IC-705"/"SAT"
        radio.mkdir(parents=True)
        for path, data in [(radio/"TLE.TXT", raw), (radio/"SATS.TXT", cfg),
                           (stage/"CHECK.zh.txt", report.encode("utf-8"))]:
            with path.open("xb") as file:
                file.write(data)
            if path.read_bytes() != data:
                raise DataError(f"回读失败　{path.name}")
        if out.is_symlink() or out.exists():
            raise DataError("输出目录已被使用")
        stage.rename(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--source", choices=tuple(URLS), help="从指定的公开 HTTPS 数据源取一次星历")
    source.add_argument("--tle", type=Path, help="指定本地 TLE 文件，完全离线")
    ap.add_argument("--table", type=Path, help="自备 SATS.TXT，默认读取随附的接收示例")
    ap.add_argument("--only", action="append", default=[], metavar="NORAD/名称",
                    help="限定 NORAD 编号或精确名称，可重复给出")
    destination = ap.add_mutually_exclusive_group(required=True)
    destination.add_argument("--out", type=Path, help="在电脑上生成新目录，不覆盖已有文件")
    destination.add_argument("--check", action="store_true", help="只核对，不保存")
    args = ap.parse_args(argv)
    try:
        if args.out is not None and (not args.out.name or args.out.exists() or args.out.is_symlink()):
            raise DataError("--out 需使用电脑上的新目录，已有目录不会被覆盖")
        items = channels(local(args.table or sample_path(), TABLE_LIMIT), args.only)
        tle = fetch(args.source) if args.source else local(args.tle, DOWNLOAD_MAX)
        source_name = URLS[args.source] if args.source else "本地 TLE 文件"
        raw, cfg, report = prepare(tle, items, dt.datetime.now(UTC), source_name)
        print(report, end="")
        if args.out is not None:
            publish(args.out, raw, cfg, report)
            print(f"已生成　{args.out / 'IC-705' / 'SAT'}")
            print("先备份旧文件。正常关机取卡后再复制两个文件，切勿在发射时操作。")
        return 0
    except (OSError, ValueError, HTTPException) as error:
        print(f"未生成资料　{error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
