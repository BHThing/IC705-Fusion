#!/usr/bin/env python3
"""电脑联网同步 IC-705 Fusion 的天气与传播缓存。仅用于非商业个人用途。
--grid 使用梅登黑德网格中心，不读取电台 GPS、呼号或 Wi-Fi 设置。
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import math
from pathlib import Path
import re
import struct
import sys
import time
from urllib.parse import quote, urlencode
from urllib.request import build_opener, HTTPRedirectHandler, Request
import xml.etree.ElementTree as ET
import zlib

from fusion_sd import atomic, CardError, checksum, current, folder, read, require, safe

UTC = dt.timezone.utc
BANDS = (50, 144, 432, 1, 5)
BAND_NAMES = ("50 MHz", "144 MHz", "430 MHz", "160 m", "60 m")
DX = (500, 300, 200, 1500, 1500)
REPORT_END = 20 + 20 * len(BANDS)
DX_MAX = (12000, 3000, 2000, 20100, 20100)
PSK_START = REPORT_END + 16
VU_SIZE = PSK_START + 52
FREQ = ("80m-40m", "30m-20m", "17m-15m", "12m-10m")
LEVELS = (1000, 975, 950, 925, 900, 850, 800, 750, 700, 600, 550, 500, 450)
FIELDS = ("temperature", "relative_humidity", "geopotential_height")
OM = "https://api.open-meteo.com/v1/forecast?"
HF = "https://www.hamqsl.com/solarxml.php"
WSPR = "https://db1.wspr.live/?query="
PSK = ("https://retrieve.pskreporter.info/query?frange=144000000-440000000"
       "&flowStartSeconds=-7200&rptlimit=500&rronly=1&noactive=1")
PSK_BYTES = 224 * 1024
NODATA = 32767
WX_SIZE = 3164
WX_CURRENT = ("temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,"
              "surface_pressure,wind_speed_10m,wind_direction_10m,wind_gusts_10m")
WX_DAILY = ("weather_code,temperature_2m_max,temperature_2m_min,"
            "precipitation_probability_max,wind_speed_10m_max,wind_direction_10m_dominant")
WX_HOUR = "temperature_2m,precipitation_probability,weather_code,wind_speed_10m,wind_direction_10m"


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def get(url):
    require(url in (HF, PSK) or url.startswith((OM, WSPR)), "未授权来源")
    req = Request(url, headers={"User-Agent": "ShackBox-IC705-Fusion/1",
                                "Accept-Encoding": "identity", "Connection": "close"})
    with build_opener(NoRedirect()).open(req, timeout=30) as f:
        cap = PSK_BYTES if url == PSK else 65536
        data = f.read(cap + 1)
        require(f.status == 200 and len(data) <= cap, "服务器响应异常")
    return data


def pack(fmt, *items):
    return struct.pack("<" + fmt, *items)


def seal(body):
    return body + pack("I", zlib.crc32(body))


def old_record(path, magic, size):
    if not path.exists():
        return None
    b = read(path)
    require(len(b) == size and b[:4] == magic and seal(b[:-4]) == b, f"已有缓存损坏，未覆盖 {path}")
    return b


def due(then, now, gap):
    return then == 0 or then > now + 300 or now >= then + gap


def rnd(x):
    return math.floor(x + 0.5) if x >= 0 else math.ceil(x - 0.5)


def grid_center(grid):
    s = grid.upper()
    require(bool(re.fullmatch(r"[A-R]{2}[0-9]{2}(?:[A-X]{2}(?:[0-9]{2})?)?", s)),
            "请输入 4、6 或 8 位梅登黑德网格")
    def coord(start, i):
        x = (ord(s[i]) - 65) * 10 + int(s[2+i]) - start
        step = 1.0
        if len(s) >= 6:
            step /= 24
            x += (ord(s[4+i]) - 65) * step
        if len(s) == 8:
            step /= 10
            x += int(s[6+i]) * step
        return rnd((x + step / 2) * (1 if i else 2) * 1e6)
    return coord(90, 1), coord(90, 0)


def coordinates(pos):
    lat, lon = pos
    return rnd(lat / 100000), rnd(lon / 100000)


def weather_url(pos):
    lat, lon = pos
    # Match the radio: two decimal places at most (about a kilometre).
    def coord(udeg):
        return f"{rnd(udeg / 10_000) / 100:.2f}".rstrip("0").rstrip(".")
    return OM + urlencode(dict(latitude=coord(lat), longitude=coord(lon),
                                current=WX_CURRENT, daily=WX_DAILY, hourly=WX_HOUR,
                                forecast_hours=12, forecast_days=4, timeformat="unixtime",
                                timezone="GMT"), safe=",")


def profile_url(site):
    lat, lon = site
    names = [f"{f}_{p}hPa" for p in LEVELS for f in FIELDS]
    hourly = ",".join(["temperature_2m", "relative_humidity_2m", "surface_pressure"] + names)
    return OM + urlencode(dict(latitude=f"{lat/10:.1f}", longitude=f"{lon/10:.1f}", hourly=hourly,
                                timeformat="unixtime", forecast_hours=6), safe=",")


def spots_url(site):
    lat, lon = (rnd(v / 10) for v in site)
    sql = ("WITH distance>=multiIf(band=50,500,band=144,300,band=432,200,1500) AS dx "
           "SELECT band,count(),uniqExact((tx_sign,rx_sign)),"
           "uniqExactIf((tx_sign,rx_sign),dx),"
           "max(distance),toUnixTimestamp(argMax(time,(dx,time))),uniqExactIf(rx_sign,dx) FROM wspr.rx "
           "WHERE band IN (50,144,432,1,5) AND time>=now()-toIntervalHour(2) AND time<=now() "
           "AND distance>0 AND distance<=multiIf(band=50,12000,band=144,3000,band=432,2000,20100) AND tx_sign!=rx_sign AND ("
           f"greatCircleDistance(rx_lon,rx_lat,{lon},{lat})<=300000 OR "
           f"greatCircleDistance(tx_lon,tx_lat,{lon},{lat})<=300000) GROUP BY band FORMAT TabSeparated")
    return WSPR + quote(sql, safe="")


def hf_record(data, now):
    require(b"<!" not in data and len(data) < 6145, "拒绝非预期的 XML 结构")
    src = ET.fromstring(data).find("solardata")
    require(src is not None and src.findtext("source", "").strip() == "N0NBH", "HF 数据源名称不符")
    parts = src.findtext("updated", "").split()
    months = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
    require(len(parts) == 5 and parts[4] in ("GMT", "UTC") and len(parts[3]) == 4, "HF 时间格式有误")
    date = dt.datetime(int(parts[2]), months.index(parts[1])+1, int(parts[0]),
                       int(parts[3][:2]), int(parts[3][2:]), tzinfo=UTC)
    updated = int(date.timestamp())
    require(-300 <= now-updated < 10800, "HF 源时间已过期或与本机时间不符")
    vals = [int(src.findtext(k, "")) for k in ("solarflux", "sunspots", "aindex", "kindex")]
    require(40 <= vals[0] <= 999 and all(0 <= v <= 999 for v in vals) and vals[3] <= 9,
            "HF 指数超出范围")
    grades = {"Poor": 1, "Fair": 2, "Good": 3}
    by_band = {}
    for band in src.findall("./calculatedconditions/band"):
        k = band.get("time"), band.get("name")
        require(k not in by_band and band.text in grades, "HF 等级有误")
        by_band[k] = grades[band.text]
    conditions = [by_band[t, f] for t in ("day", "night") for f in FREQ]
    return seal(pack("4sII4H8BI", b"SHF1", now, updated, *vals, *conditions, 0))


def spots(data, now):
    result = [bytes(20) for _ in BANDS]
    seen = set()
    for line in data.decode("ascii").splitlines():
        require(bool(re.fullmatch(r"\d{1,10}(?:\t\d{1,10}){6}", line)), "WSPR 返回格式有误")
        band, count, pairs, far, km, last, rx = map(int, line.split("\t"))
        i = BANDS.index(band)
        require(i not in seen and 0 < pairs <= count <= 10_000_000 and 0 <= far <= pairs
                and 0 < km <= DX_MAX[i] and bool(far) == (km >= DX[i])
                and 0 <= rx <= min(65535, far) and bool(rx) == bool(far)
                and -300 <= now-last <= 7500, "WSPR 时间、距离或统计有误")
        seen.add(i)
        result[i] = pack("4IHH", last, count, pairs, far, km, rx)
    return b"".join(result)


def report_center(locator):
    # Subsquare precision as on the radio. Keep extended locators valid
    # without placing those more precise coordinates in a cache.
    require(bool(re.fullmatch(r"[A-Ra-r]{2}[0-9]{2}(?:[A-Xa-x]{2}(?:[0-9]{2}(?:[A-Xa-x]{2})?)?)?", locator)),
            "报告网格有误")
    code = locator[:6].upper()
    if len(code) == 4:
        return grid_center(code)
    lat, lon = grid_center(code[:4])
    return (lat - 500000 + (2*(ord(code[5])-65)+1)*1000000//48,
            lon - 1000000 + (2*(ord(code[4])-65)+1)*1000000//24)


# Mirror the Q30 arithmetic in app/maiden.c. A floating-point great
# circle can round the other way at half-kilometre boundaries. The same
# SD report must give the same band colour on both implementations.
_ATAN = tuple(rnd((1 << 30)*math.atan(2.0**-i)) for i in range(31))
_GAIN, _PI = 652032874, 3373259426


def _rotation(microdegrees):
    a = abs(microdegrees)*18740330//1000000
    if microdegrees < 0:
        a = -a
    flip = abs(a) > _PI//2
    if flip:
        a = (_PI if a > 0 else -_PI) - a
    x, y = _GAIN, 0
    for i, step in enumerate(_ATAN):
        sign = 1 if a >= 0 else -1
        x, y, a = x - sign*(y >> i), y + sign*(x >> i), a - sign*step
    return y, -x if flip else x


def _vector(coords):
    sa, ca = _rotation(coords[0])
    so, co = _rotation(coords[1])
    return ca*co >> 30, ca*so >> 30, sa


def _axis(x, y):
    a = 0
    for i, step in enumerate(_ATAN):
        sign = 1 if y > 0 else -1
        x, y, a = x + sign*(y >> i), y - sign*(x >> i), a + sign*step
    return a, x*_GAIN >> 30


def km_between(origin, dest):
    x, y, z = _vector(origin)
    u, v, w = _vector(dest)
    cx, cy, cz = (y*w - z*v) >> 30, (z*u - x*w) >> 30, (x*v - y*u) >> 30
    dot = (x*u + y*v + z*w) >> 30
    _, xy = _axis(abs(cx), cy)
    _, cross = _axis(xy, cz)
    angle, _ = _axis(abs(dot), cross)
    if dot < 0:
        angle = _PI - angle
    return (max(0, angle)*6371 + (1 << 29)) >> 30


def digital(data, site, now):
    """Bounded, receive-only sample of PSK Reporter. No IDs in the result."""
    require(0 < len(data) <= PSK_BYTES and b"<!" not in data and b"\x00" not in data,
            "PSK Reporter 数据结构有误")
    src = ET.fromstring(data)
    require(src.tag == "receptionReports" and not src.attrib and not (src.text or "").strip(),
            "PSK Reporter 响应无效")
    here = tuple(x*100000 for x in site)
    rows = ([], [])
    count = 0
    for elem in src:
        require(elem.tag in ("lastSequenceNumber", "maxFlowStartSeconds", "receptionReport")
                and not len(elem) and not (elem.text or "").strip() and not (elem.tail or "").strip(),
                "PSK Reporter 未返回报告列表")
        if elem.tag != "receptionReport":
            continue
        count += 1
        require(count <= 512, "PSK Reporter 超过数量限制")
        a = elem.attrib
        if not all(re.fullmatch(r"[0-9]{1,10}", a.get(k, "")) for k in ("frequency", "flowStartSeconds")):
            continue
        hz, stamp = int(a["frequency"]), int(a["flowStartSeconds"])
        band = 1 if 144000000 <= hz < 148000000 else 2 if 430000000 <= hz < 440000000 else None
        if not band or not -300 <= now-stamp <= 7200:
            continue
        calls = tuple(a.get(k, "") for k in ("senderCallsign", "receiverCallsign"))
        if any(not re.fullmatch(r"[A-Za-z0-9/-]{3,16}", c) or not re.search("[0-9]", c)
               or not re.search("[A-Za-z]", c) for c in calls):
            continue
        tx, rx = (c.upper() for c in calls)
        if tx == rx:
            continue
        try:
            origin, dest = (report_center(a.get(k, "")) for k in ("senderLocator", "receiverLocator"))
        except CardError:
            continue
        if min(km_between(here, origin), km_between(here, dest)) > 300:
            continue
        km = km_between(origin, dest)
        if 0 < km <= DX_MAX[band]:
            rows[band-1].append((tx, rx, stamp, km))

    def aggregate(items, threshold):
        if not items:
            return bytes(20)
        far = [v for v in items if v[3] >= threshold]
        def pairs(group):
            return len({v[:2] for v in group})
        return pack("4IHH", max(v[2] for v in far or items), len(items), pairs(items), pairs(far),
                    max(v[3] for v in items), len({v[1] for v in far}))
    return b"".join(aggregate(items, DX[i]) for i, items in enumerate(rows, 1))


def refractivity(p10, t10, rh10):
    """ITU-R P.453-14 equations 6, 8, 9. Return milli-N, as on the radio."""
    require(2500 <= p10 <= 11000 and -800 <= t10 <= 600 and 0 <= rh10 <= 1000, "气象值超出范围")
    def saturation(t):
        return rnd(61121 * math.exp((18.678 - t/234.5)*t/(257.14 + t)))
    t, frac = divmod(t10, 10)
    es = saturation(t)
    es += ((saturation(t+1)-es) * frac + 5) // 10
    ef = 1000720 + (32*p10 + 50)//100 + (59*p10*t10*t10 + 50_000_000)//100_000_000
    e4 = (es*ef*rh10 + 500_000_000)//1_000_000_000
    tk = t10*10 + 27315
    return ((776000*p10 - 56*e4 + tk//2)//tk +
            (375000000*e4 + tk*tk//2)//(tk*tk))


def meteo(data, lat, lon):
    j = json.loads(data)
    require(j["utc_offset_seconds"] == 0 and not j.get("error")
            and abs(j["latitude"] - lat) < 1 and abs((j["longitude"] - lon + 180) % 360 - 180) < 1,
            "气象网格与请求不符")
    return j


def profile(data, site, now):
    j = meteo(data, site[0]/10, site[1]/10)
    a, alt = j["hourly"], rnd(10*j["elevation"])
    t = a["time"][0]
    require(t % 3600 == 0 and -300 <= now-t <= 3900 and
            a["time"] == [t + h*3600 for h in range(6)], "气象剖面时间不符")
    gs = []
    for h in range(6):
        def value(key):
            v = a[key][h]
            return None if v is None else rnd(10*v)
        p, t2, rh2 = value("surface_pressure"), value("temperature_2m"), value("relative_humidity_2m")
        if None in (p, t2, rh2):
            gs.append(NODATA)
            continue
        n0 = refractivity(p, t2, rh2)
        g = NODATA
        for level in LEVELS:
            temp, hum, z = (value(f"{f}_{level}hPa") for f in FIELDS)
            if None in (temp, hum, z):
                continue
            dz = z - alt - 20
            if level*10 >= p or not 1200 <= dz <= 11000:
                continue
            g = rnd((refractivity(level*10, temp, hum)-n0) * 10 / dz)
            require(-2000 <= g <= 2000, "气象梯度超出范围")
            break
        gs.append(g)
    require(any(x != NODATA for x in gs), "本站海拔没有可用气层")
    return pack("I6h", t, *gs)


def weather(data, pos, now, old=None):
    lat, lon = pos
    j = meteo(data, lat/1e6, lon/1e6)
    c, d, h = j["current"], j["daily"], j["hourly"]
    require(-300 <= now-c["time"] <= 5400 and len(d["time"]) == 4 and len(h["time"]) == 12,
            "天气时间、天数或小时数不符")
    require(d["time"] == [(now//86400+i)*86400 for i in range(4)]
            and h["time"] == [(now//3600+i)*3600 for i in range(12)],
            "天气时间序列不符，请检查电脑时钟")

    def value(x, scale=1, hi=65534, lo=0, na=65535):
        if x is None:
            return na
        n = rnd(x*scale)
        require(lo <= n <= hi, "天气数值超出范围")
        return n

    def temp(x):
        return value(x, 10, 1500, -1500, -32768)

    def pop(x):
        return value(x, 1, 100, 0, 255)

    result = pack("4sBBHBiiIiiiB", b"SBWX", 2, 0, WX_SIZE, 2, lat, lon, now,
                  rnd(j["latitude"]*1e6), rnd(j["longitude"]*1e6), rnd(j["elevation"]), 1)
    result += pack("IHhhB4H", c["time"], value(c["weather_code"], hi=99), temp(c["temperature_2m"]),
                   temp(c["apparent_temperature"]), pop(c["relative_humidity_2m"]),
                   value(c["wind_speed_10m"], 10), value(c["wind_gusts_10m"], 10),
                   value(c["wind_direction_10m"], hi=360), value(c["surface_pressure"], 10, 13000))
    result += pack("B", 4)
    for i, t in enumerate(d["time"]):
        result += pack("IHhhBHH", t, value(d["weather_code"][i], hi=99),
                       temp(d["temperature_2m_max"][i]), temp(d["temperature_2m_min"][i]),
                       pop(d["precipitation_probability_max"][i]), value(d["wind_speed_10m_max"][i], 10),
                       value(d["wind_direction_10m_dominant"][i], hi=360))
    result += pack("B", 12)
    for i, t in enumerate(h["time"]):
        result += pack("IHhBHH", t, value(h["weather_code"][i], hi=99), temp(h["temperature_2m"][i]),
                       pop(h["precipitation_probability"][i]), value(h["wind_speed_10m"][i], 10),
                       value(h["wind_direction_10m"][i], hi=360))
    require(len(result) == 271, "天气记录布局有误")
    # Keep NOAA SWPC if the radio already obtained it. This tool cannot
    # create NWS alerts. Never silently replace a cache containing alerts.
    if old:
        require(old[4] in (1, 2) and old[5:8] == pack("BH", 0, WX_SIZE), "未知的原天气缓存版本")
        if old[4] == 1:
            # SBWX v1 holds the NWS forecast and potential emergency alerts.
            # Leave it alone. HF/VU sync remains independently available.
            raise CardError("保留现有 NWS 缓存和可能的预警。更新国际天气前请先在电脑上移走 WEATHER.BIN")
        result += old[271:352]
    else:
        # Empty SWPC, same encoding as weather::cache::put_space.
        # Missing R/S/G levels and probabilities are 0xff.
        result += bytes(37) + 4*(bytes(4) + b"\xff"*6) + bytes(4)
    return seal(result.ljust(WX_SIZE-4, b"\0"))


def sync_hf(path, now, fetch):
    old = old_record(path, b"SHF1", 36)
    if old and not due(struct.unpack_from("<I", old, 4)[0], now, 3600):
        print("HF 距上次请求不足一小时，保留原缓存。")
        return
    # Persist the request timestamp even on a network or parsing error.
    # Do not relabel an old forecast as newly observed.
    fields = old[8:32] if old and struct.unpack_from("<I", old, 8)[0] <= now+300 else bytes(24)
    attempt = seal(pack("4sI", b"SHF1", now) + fields)
    atomic(path, attempt, checksum(old) if old else None)
    data = hf_record(fetch(HF), now)
    when = struct.unpack_from("<I", data, 8)[0]
    require(when >= struct.unpack_from("<I", attempt, 8)[0], "HF 报告早于已有缓存")
    atomic(path, data, checksum(attempt))
    print("HF  N0NBH  " + dt.datetime.fromtimestamp(when, UTC).isoformat() +
          "  https://www.hamqsl.com/solar.html")


def sync_weather(path, now, pos, fetch):
    before = current(path)
    old = old_record(path, b"SBWX", WX_SIZE)
    if old:
        require(old[4] == 2, "为保留原 NWS 天气和预警，请先备份并移走现有 WEATHER.BIN")
        lat, lon, last = struct.unpack_from("<iiI", old, 9)
        if pos == (lat, lon) and not due(last, now, 3600):
            print("本地天气不到一小时，保留原缓存。")
            return
    result = weather(fetch(weather_url(pos)), pos, now, old)
    atomic(path, result, before)
    print("天气  Open-Meteo  实况、4 天和 12 小时  https://open-meteo.com/  CC BY 4.0")


NET_ERRORS = (ValueError, KeyError, TypeError, IndexError, AttributeError, OSError, UnicodeError,
              OverflowError, ET.ParseError, CardError, struct.error)


def sync_vu(path, now, site, fetch):
    raw = read(path) if path.exists() else None
    before = checksum(raw) if raw is not None else None
    old = raw
    previous = old is not None and old[:4] == b"SVU2" and len(old) == 140
    if old is not None:
        require((previous or (len(old) == VU_SIZE and old[:4] == b"SVU3"))
                and seal(old[:-4]) == old, f"已有缓存损坏，未覆盖 {path}")
        if previous:
            old = seal(b"SVU3" + old[4:16] + bytes(REPORT_END-16)
                       + old[REPORT_END:-4] + bytes(48))
    c = struct.unpack_from("<I", old, PSK_START)[0] if old else 0
    if c > now+300:
        c = 0
        old = None
    if old and struct.unpack_from("<hh", old, 4) == site:
        a, b = struct.unpack_from("<2I", old, 8)
        reports = old[16:REPORT_END]
        gradient = old[REPORT_END:PSK_START]
        psk = old[PSK_START+4:-4]
        if max(a, b) > now+300:
            old = None
    else:
        old = None
    if not old:
        a = b = 0
        reports, gradient = bytes(REPORT_END - 16), pack("I6h", 0, *([NODATA]*6))
        psk = bytes(44)

    def store(previous):
        rec = seal(pack("4shhII", b"SVU3", *site, a, b) + reports + gradient + pack("I", c) + psk)
        atomic(path, rec, previous)
        return checksum(rec)

    if previous:
        before = store(before)
    errors = []
    if due(a, now, 900):
        a = now
        before = store(before)
        try:
            records = spots(fetch(spots_url(site)), now)
            reports = pack("I", now) + records
            counts = [struct.unpack_from("<I", records, 20*i+4)[0] for i in range(len(BANDS))]
            print("WSPR.live  300 km 内一端、近两小时报告数  " +
                  "  ".join(f"{k} {n}" for k, n in zip(BAND_NAMES, counts)) +
                  "  https://wspr.live/")
        except NET_ERRORS as e:
            errors.append(f"WSPR.live 更新失败，{e}")
        before = store(before)
    else:
        print("WSPR 距上次请求不足 15 分钟。")
    if due(b, now, 3600):
        b = now
        before = store(before)
        try:
            gradient = profile(fetch(profile_url(site)), site, now)
            print("Open-Meteo  六小时折射率梯度估算 (N/km)  " +
                  " ".join(str(g) if g != NODATA else "--" for g in struct.unpack_from("<6h", gradient, 4)) +
                  "  https://open-meteo.com/  CC BY 4.0")
        except NET_ERRORS as e:
            errors.append(f"气象剖面更新失败，{e}")
        before = store(before)
    else:
        print("气象剖面距上次请求不足一小时。")
    if due(c, now, 900):
        c = now
        before = store(before)
        try:
            records = digital(fetch(PSK), site, now)
            psk = pack("I", now) + records
            counts = [struct.unpack_from("<I", records, 20*i+4)[0] for i in range(2)]
            print(f"PSK Reporter  附近样本  144 MHz {counts[0]}  430 MHz {counts[1]}"
                  "  https://pskreporter.info/")
        except NET_ERRORS as e:
            errors.append(f"PSK Reporter 更新失败，{e}")
        store(before)
    else:
        print("PSK Reporter 距上次请求不足 15 分钟。")
    if errors:
        raise CardError("。".join(errors))


def sync(card, selected, grid, fetch=get, now=None):
    root = folder(card)
    require(safe(root, "IC-705").is_dir(), "请选择内含 IC-705 文件夹的卡根目录")
    pos = grid_center(grid) if grid else None
    require(pos or selected == "hf", "天气和 V/U 需要 --grid。只查 HF 可使用 --only hf")
    now = int(time.time()) if now is None else now
    require(1577836800 <= now < 4102444800, "请校准电脑时钟")
    cfg = "SHACKBOX/CONFIG/"
    actions = {
        "hf": lambda: sync_hf(safe(root, cfg + "HFPROP.BIN"), now, fetch),
        "weather": lambda: sync_weather(safe(root, cfg + "WEATHER.BIN"), now, pos, fetch),
        "vu": lambda: sync_vu(safe(root, cfg + "VUPROP.BIN"), now, coordinates(pos), fetch),
    }
    errors = []
    for name in actions if selected == "all" else (selected,):
        try:
            actions[name]()
        except NET_ERRORS as e:
            errors.append(f"{name}  {e}")
    if errors:
        raise CardError("\n".join(errors))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path, required=True, help="电台关机后用读卡器打开的 SD 卡根目录")
    parser.add_argument("--only", choices=("all", "hf", "vu", "weather"), default="all")
    parser.add_argument("--grid", help="网格位置。天气发至 Open-Meteo，WSPR.live 只收到取整经纬度")
    args = parser.parse_args()
    sync(args.card, args.only, args.grid)


if __name__ == "__main__":
    try:
        main()
    except NET_ERRORS as exc:
        sys.exit(f"部分缓存未更新。{exc}")
