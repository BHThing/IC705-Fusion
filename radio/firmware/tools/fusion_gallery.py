#!/usr/bin/env python3
"""Bundle simulator screenshots and measured mode data in one offline HTML file.

The optional --online DIR and --sample FILE supply WEATHER-card screenshots
and the capture's sample.txt. No network, firmware, or connected radio needed.
"""
from __future__ import annotations

import argparse
import base64
import csv
from datetime import datetime, timezone
import json
from pathlib import Path
import struct
import zlib

from PIL import Image

DOC = Path(__file__).resolve().parents[1] / "docs"


def pack_png(path):
    # The simulator emits uncompressed PNG. Recompress IDAT without changing
    # a scanline, a filter, the dimensions, or any ancillary data.
    raw = path.read_bytes()
    with Image.open(path) as im:
        if im.format != "PNG" or im.size != (480, 272):
            raise ValueError(f"{path}: expected a 480 x 272 simulator PNG")
        im.verify()
    parts, rasters = [raw[:8]], []
    offset = 8
    while offset < len(raw):
        n = struct.unpack_from(">I", raw, offset)[0]
        chunk = raw[offset:offset+12+n]
        if chunk[4:8] == b"IDAT":
            if not rasters:
                data_offset = len(parts)
            rasters.append(chunk[8:-4])
        else:
            parts.append(chunk)
        offset += len(chunk)
    stream = zlib.compress(zlib.decompress(b"".join(rasters)), 9)
    parts.insert(data_offset, struct.pack(">I", len(stream)) + b"IDAT" + stream +
                 struct.pack(">I", zlib.crc32(b"IDAT"+stream)))
    return "data:image/png;base64," + base64.b64encode(b"".join(parts)).decode()


def sections(ui, online=None, sample=None, regions=()):
    data = []

    def group(title, brief, rows, folder=ui, prefix="", extend=False):
        items = []
        for key, label, caption in rows:
            items.append(dict(key=prefix+key, title=label, text=caption,
                              url=pack_png(folder/(key + ".png"))))
        if extend:
            data[-1]["items"].extend(items)
        else:
            data.append(dict(title=title, brief=brief, items=items))

    group("天气", "模拟数据 · 40°N 116°E", [
        ("wx", "晴天", "左侧是气温和位置，右侧是风速、湿度与气压。下排为接下来六个时段的气温及降水概率。"),
        ("cloud", "多云", "云层随天气代码变化。此组固定了温度、风速和气压，便于比较背景。"),
        ("rain", "雨天", "降水时显示雨景。降水概率对应下方整点预报，当前天气取自实况。"),
        ("snow", "雪天", "以雪景表示降雪，同时保留六列预报和来源。"),
        ("fog", "雾天", "雾天使用低对比度山景，读数和页面切换按钮保持在原位。"),
        ("night", "夜间", "按位置和时间判定昼夜。时区已设置时，概览显示本地时间。"),
        ("detail", "详细预报", "在天气页点左下角来源，查看详细预报并切换单位。详细页时间后缀 Z 表示 UTC。"),
        ("wx-en", "英文概览", "右下角可临时切换概览语言，整机语言在显示设置中选择。"),
    ])
    group("传播", "模拟数据 · 不代表当前传播", [
        ("hf", "高频 HF", "太阳射电流量与太阳黑子数、A 和 K 指数。当前白天或夜间一行高亮，四组分别覆盖 80 到 10 米。"),
        ("vu", "甚高频与特高频", "W 表示 WSPR，P 表示 PSK Reporter。每行只选用一个来源的报告数、远距台对和最远距离。2 米和 70 厘米缺少远距报告时可看对流层估算。"),
        ("hf-guide", "HF 说明", "点 HF 页左下角查看全球参考的时效和使用范围。特定地点之间的路径可另开 PROP。"),
        ("vu-guide", "V/U 说明", "点 V/U 页左下角查看报告筛选和估算依据。气象剖面只能提供当地趋势参考。"),
        ("hf-en", "英文 HF", "英文概览仍按当地太阳高度选择白天或夜间。"),
        ("vu-en", "英文 V/U", "英文概览保留报告、远距台对、最远距离和分级依据。"),
        ("hf-guide-en", "英文 HF 说明", "左下角返回参考数据，右下角切回中文。"),
        ("vu-guide-en", "英文 V/U 说明", "左下角返回附近报告，右下角切回中文。"),
    ])
    bands = [
        ("1.8", "160 米", "WSPR 远距报告来自至少两个接收台，显示良好。"),
        ("3.5", "80 米", "80 至 40 米白天参考为一般，黄色底栏也显示时段。"),
        ("7", "40 米", "与 80 米共同参考全球 HF 昼夜分组。"),
        ("10", "30 米", "白天参考为良好。传播提示不改变可用模式。"),
        ("14", "20 米", "白天参考为良好。需要两地的路径预测时，可另开 PROP。"),
        ("18", "17 米", "17 至 15 米参考为一般。"),
        ("21", "15 米", "与 17 米共同参考全球 HF 昼夜分组。"),
        ("24", "12 米", "12 至 10 米参考为较差，选择器上的红色色条最短。"),
        ("28", "10 米", "红色表示参考条件较差，与灰色的无数据不同。"),
        ("50", "6 米", "有 WSPR 远距依据。6 米没有远距报告时不参考对流层梯度。"),
        ("144", "2 米", "本次模拟中采用 PSK Reporter 的接收样本。绿色说明至少有两个不同的远距接收台。"),
        ("430", "70 厘米", "本次模拟缺少远距报告，底栏使用对流层估算，无法据此确认某条路径已开通。"),
    ]
    rows = [("grid", "切换频段", "可点 12 个业余波段按钮，查看主屏左下角对应的来源和传播等级。FM 广播、航空和通用入口不提供业余波段评级。")]
    for i, (mhz, name, tip) in enumerate(bands):
        key = {4: "hfkey", 11: "uhfkey"}.get(i, f"band{i}")
        rows.append((key, mhz + " MHz · " + name, tip))
    rows += [
        ("psk1-uhfkey", "70 厘米 · 单台接收", "两对远距台站由同一台接收机听到，显示黄色。对照下一张的两台接收。"),
        ("psk2-uhfkey", "70 厘米 · 两台接收", "相同远距台对数由两台不同呼号的接收台报告，显示绿色。"),
        ("away", "离开原位置", "离开缓存适用地点后，70 厘米本地评级撤销，等待新位置的数据。"),
        ("expired", "缓存过期", "无时钟、无适用数据或缓存过期时显示灰色。灰色不表示传播差。"),
    ]
    group("频段", "模拟数据 · 可点 12 个频段", rows)
    for i, (mhz, name, _) in enumerate(bands):
        item = data[-1]["items"][i+1]
        item.update(menu=pack_png(ui/f"menu{i}.png"), mhz=mhz, band=i)
    if online:
        grid, stamp = sample.read_text().splitlines()[:2]
        instant = datetime.fromtimestamp(int(stamp), timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
        group("数据回放", f"公开服务历史响应 · {grid} · {instant}", [
            ("wx", "天气回放", "电脑获取 Open-Meteo 原始响应，经固件的数据处理代码生成缓存，再由模拟器显示。"),
            ("hf", "HF 回放", "N0NBH 的全球 HF 参考和太阳数据。这里保留采集当时的数值。"),
            ("vu", "V/U 回放", "W 表示 WSPR.live，P 表示 PSK Reporter。远距接收台至少两台为绿色，只有一台为黄色。没有远距记录时可参考 Open-Meteo 的对流层估算。"),
            ("detail", "预报回放", "这里重放预报缓存，没有连接电台无线模块。"),
        ], online, "online-")
        for key, directory, source in regions:
            region, ts = Path(source).read_text().splitlines()[:2]
            where = {"OM89EU": "北京附近", "OM80AA": "皖鄂交界", "JO31AA": "欧洲中部", "PM95AA": "日本中部"}.get(region, region)
            when = datetime.fromtimestamp(int(ts), timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
            label = f"{region} · {when}。"
            group(None, None, [
                ("wx", where + "天气", label + "按网格中心查询 Open-Meteo。屏幕显示当地时间和后续六小时预报。"),
                ("hf", where + " HF", label + "HF 参考为全球数据，复用同一小时内的 N0NBH 响应。"),
                ("vu", where + " V/U", label + "W 表示 WSPR，P 表示 PSK Reporter。144 和 430 MHz 缺少远距报告时可显示对流层估算。灰色表示缺少依据。"),
                ("detail", where + "预报", label + "由同一个网格的预报缓存读出。带 Z 的时刻为 UTC。点右侧概览返回。"),
            ], Path(directory), key + "-", extend=True)
        if regions:
            data[-1]["brief"] = "服务响应回放 · " + " / ".join(
                [grid] + [Path(src).read_text().splitlines()[0] for _, _, src in regions])
    group("传图和相册", "模拟局域网和两种相册 · 测试图", [
        ("main", "待接收", "菜单 → 数字模式 → SSTV。自动识别 28 种 VIS。点手机传图准备接收一张照片。"),
        ("wait", "等待手机", "只在此窗口接受连接。手机和电台应在同一可信局域网。图中的 IP 仅为示例。"),
        ("ask", "核对地址", "核对发送方和文件大小，再点接收。ST-4001A 和 ST-4001I 尚待手机实测。"),
        ("saved", "保存并预览", "文件写卡并读回，原图保存在相册。不会自动发射。"),
        ("back2", "相册 2/3", "点预览区翻页，或转 MULTI 选择软件传入的另一张图。"),
        ("back3", "相册 3/3", "不同图片有独立的文件名。选好后点发送进入制式选择。"),
        ("back-rx", "收图册 1/2", "收图册浏览空中接收后保存的 BMP。此处用纯色测试图片验证切换。"),
        ("back-rx2", "收图册 2/2", "收图册内的 BMP 也能重新选择并发送。"),
        ("live", "返回接收", "手机相册中已保存三张图。点击相册或收图册重新选择，图片仍在卡上。"),
        ("r12p", "Robot 12 · nSSTV", "第 2 种为彩色 Robot 12。点右上方 B-ICAT 可切为 nSSTV。两者都显示 13 秒，3 毫秒的同步音位置不同。接收端会自动判断。"),
        ("avt3", "AVT 90 · VIS x3", "第 16 种为 AVT 90。点右上方 VIS x1 切换到 VIS x3，发送前仍需确认。换到其他制式再回来会恢复单次。"),
        ("long", "长帧确认", "长帧需额外确认。此画面停在发射前，预览不会发出声音或射频信号。"),
        ("cancelled", "确认超时", "制式选择超时后返回相册。重新发送必须再次确认。"),
    ])
    manage = []
    for src, label, count in (("p", "手机", 3), ("r", "收图", 2)):
        for i in range(count):
            manage += [
                (f"gal-{src}{i}", f"{label}图库 · 第 {i+1} 张",
                 "点缩略图或转 MULTI 选图。再点一次或点「查看」放大。点「选用」回到 SSTV 操作页，不会发射。"),
                (f"zoom-{src}{i}", f"{label}放大 · 第 {i+1} 张",
                 "右侧列出序号、文件名、目录与大小。用左右键翻图，下方可选用、删除或返回图库。")]
        for mask in range(1 << count):
            selected = "、".join(str(i+1) for i in range(count) if (mask >> i) & 1)
            manage.append((f"multi-{src}{mask}", label + (f" · 选中 {selected}" if mask else " · 多选"),
                           "点每张缩略图切换选择。多选只对当前页有效，选本页不会选到其他页或另一类相册。"))
            if not mask:
                continue
            manage.extend([
                (f"multi-ask-{src}{mask}", f"{label} · 确认删除 {selected}",
                 "核对缩略图、文件名和目录。实机左侧确认键延时 0.65 秒启用，15 秒未确认自动取消。删除永久生效。"),
                (f"done-{src}{mask}", f"{label} · 删除 {selected} 后",
                 "这是一次独立的模拟删图结果。实机会刷新相册。点右上角返回可重置这组演示，不影响任何文件。")])
    manage.extend([
        ("wall", "多页 · 1/2", "另一张测试卡中有 11 张手机图片。每页最多显示 8 张。点右箭头翻页。"),
        ("page2", "多页 · 2/2", "最后一页只有 3 张，点左箭头回到第一页。"),
        ("all8", "选中整页", "这组演示选中第一页的 8 张。另 3 张不会被删除。"),
        ("all8ask", "核对整页", "8 张图片分两列显示。右侧可取消。确认时固件还会复查文件是否已经变化。"),
        ("expired8", "确认已超时", "确认已撤销，没有执行删除。重新核对后才能继续。"),
        ("gone8", "只留下第 2 页", "模拟删除第 1 页后，剩余 3 张回到第 1 页，页数从 2 变成 1。")])
    group("图库管理", "模拟卡 · 点图查看或多选删除 · 预览不接触真实文件", manage)
    modes = []
    with (DOC/"FUSION-SSTV-28.csv").open(encoding="utf-8-sig") as f:
        for i, row in enumerate(csv.DictReader(f), 1):
            evidence = row["外部互测汇总"]
            bits = [f"VIS {int(row['VIS']):02d}", row["宽度"]+" × "+row["行数"],
                    row["显示秒数"]+" 秒", "TOT ≥ "+row["最少TOT分钟"]+" 分钟",
                    evidence, "回环 "+row["本机回环PSNR_dB"]+" dB"]
            if row["对照说明"]:
                bits.append(row["对照说明"])
            modes.append(("pick" if i == 1 else f"mode{i}", row["模式"], "　·　".join(bits)))
    if len(modes) != 28:
        raise ValueError("expected 28 mode rows")
    group("SSTV 28 种", "按帧时长排列 · PSNR 为合成测试图的回环结果", modes)
    # Keep whole frames from the simulator so the filename, image, mode
    # and UI state always come from the same run. No pasted photo previews.
    for section in data:
        for item in section["items"]:
            key = item["key"]
            if key in ("pick", "avt3", "r12p") or key.removeprefix("mode").isdigit():
                item["photos"] = {name: pack_png(ui/f"{name}-{key}.png")
                                  for name in ("back2", "back3", "back-rx", "back-rx2")}
    group("系统与回退", "模拟器 · 标准 ShackBox SD 启动环境", [
        ("cn_main", "主屏", "当前频率、模式和频谱。局部状态由模拟器提供。"),
        ("cn_menu", "菜单第一页", "按 MENU 打开菜单。底部数字用于切换页面。"),
        ("cn_menu2", "菜单第二页", "选择数字模式进入 SSTV。原有的图片菜单用于 D-STAR 图片浏览。"),
        ("cn_digital", "数字模式", "SSTV 位于第一页第二行第三格。也可在其他页找到天气和传播应用。"),
        ("cn_set_display", "选择语言", "设置 → 显示 → 语言。只提供内置英文和 SD 卡简体中文。选 Chinese (SC) 后重启生效。"),
        ("en-cn_set_display", "English / Chinese", "SET → Display → Language → Chinese (SC)。重启后显示简体中文。Check SD 表示语言文件或字库未加载。"),
        ("home-others", "其他设置", "设置 → 其他，点左下角的启动与回退。"),
        ("home-stock", "启动与回退", "本页只提供说明。原厂切换需先关机，依赖已有的标准 ShackBox 引导。原厂机请勿直接使用 SD 更新包。"),
    ])
    return data



HTML = """<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:">
<title>IC-705 Fusion P1 · 屏幕预览</title>
<style>
:root{color-scheme:dark;--bg:#060f1b;--panel:#0e2032;--line:#223a50;--ink:#eef7ff;--dim:#a1bacd;--ice:#a9f0ff;--sea:#14364b}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.65 system-ui,"PingFang SC","Microsoft YaHei",sans-serif}
button,select{font:inherit;color:inherit;cursor:pointer;-webkit-tap-highlight-color:transparent}
button{border:none;background:transparent;padding:10px 17px;border-radius:22px;line-height:1.55}
button:hover,select:hover{background:#1b4058}
:focus-visible{outline:2px solid #ffc45b;outline-offset:3px}
main{max-width:1180px;margin:auto;padding:36px 36px 18px}
header{display:flex;flex-wrap:wrap;gap:14px;align-items:center;justify-content:space-between}
.brand{font-size:12px;letter-spacing:2px;font-weight:650;color:var(--ice);display:flex;gap:9px;align-items:center}
.brand svg{height:20px;width:23px}
h1,h2,p{margin:0}
h1{font-size:clamp(23px,3.8vw,33px);font-weight:620;letter-spacing:-.7px;margin:6px 0 1px}
h1 span{font-size:.76em;margin-left:.65em;font-weight:440;letter-spacing:.04em}
.note,footer{font-size:13px;color:var(--dim)}
nav{margin:28px 0 24px;display:flex;gap:2px;flex-wrap:wrap;border-bottom:1px solid var(--line);padding-bottom:18px}
nav button{font-weight:560}
nav [aria-pressed=true],nav [aria-pressed=true]:hover{background:#d2f6ff;color:#083852}
.layout{display:grid;grid-template-columns:minmax(0,1fr) 248px;gap:34px;align-items:start}
.viewport{margin:0;background:black;border-radius:13px;padding:9px;box-shadow:0 0 0 1px #2c4354,0 16px 32px #0005}
.frame{position:relative}
#touch button{position:absolute;border:0;border-radius:7px;padding:0;cursor:pointer;background:transparent}
#touch button:hover,#touch button:focus-visible{outline:2px solid #8ce2f7;outline-offset:-2px;background:#95e6ff18}
#tip{color:#9fe0ec;font-size:13px;margin:9px 3px 0;line-height:1.55}
#tip:empty{display:none}
img{display:block;width:100%;height:auto;border-radius:4px;aspect-ratio:480/272;image-rendering:pixelated}
.side{background:var(--panel);border-radius:14px;border:1px solid var(--line);padding:12px 10px 10px;display:flex;flex-direction:column}
.sideHead,.row,.foot{display:flex;align-items:center;justify-content:space-between;gap:12px}
.sideHead{padding:0 11px 9px;margin-bottom:6px;border-bottom:1px solid var(--line);font-size:13px;letter-spacing:.02em;color:var(--dim)}
#list{max-height:min(480px,59vh);overflow:auto;scrollbar-color:#46647b var(--panel);scrollbar-width:thin}
#list button{border-radius:8px;display:flex;gap:13px;align-items:center;width:100%;font-size:15px;text-align:left;padding:9px 11px}
#list [aria-pressed=true]{background:var(--sea);color:var(--ice)}
.num,#count{font:13px ui-monospace,monospace;font-variant-numeric:tabular-nums;color:#8da8bb}
[aria-pressed=true] .num{color:inherit}
.info{padding:22px 0 0;min-height:136px}
h2{font-size:20px;letter-spacing:.02em}
#source{color:var(--ice);font-size:13px}
#caption{font-size:16px;color:#c5d8e6;line-height:1.85;margin-top:8px}
#legend{display:flex;flex-wrap:wrap;gap:18px;font-size:13px;color:var(--dim);margin-top:11px}
#legend[hidden]{display:none}
#legend span:before{content:"";display:inline-block;margin:0 7px 2px 0;width:16px;height:4px;border-radius:3px;background:var(--c)}
#legend span:nth-child(1){--c:#40dc98}#legend span:nth-child(2){--c:#ffc541}
#legend span:nth-child(3){--c:#ff6866}#legend span:nth-child(4){--c:#778698}
.foot{margin-top:17px;border-top:1px solid var(--line);padding-top:16px}
.arrows{display:flex;gap:9px}
.arrows button{padding:7px 14px;border:1px solid #35576e;border-radius:11px;color:#d4edf9;font-size:14px}
footer{margin-top:33px;border-top:1px solid var(--line);padding:17px 0}
#select{display:none;width:100%;border:1px solid var(--line);background:var(--panel);padding:8px 10px;border-radius:9px;margin-top:10px}
@media(max-width:850px){
 main{padding:22px 17px}nav{margin:19px 0 21px;padding-bottom:12px}nav button{font-size:14px;padding:8px 12px}
 .layout{display:block}.side{display:none}#select{display:block}.info{padding-top:14px;min-height:0}
 .row{align-items:flex-start;flex-wrap:wrap;gap:4px 12px}#caption{font-size:15px}.viewport{padding:5px;border-radius:9px}
 .foot{margin-top:16px}.foot .note{display:none}.arrows{width:100%;justify-content:space-between}
 .arrows button{min-width:40%;padding:10px 14px}.note{font-size:12px}footer{margin-top:24px}
}
</style></head>
<body><main>
<header>
<div><div class="brand"><svg viewBox="0 0 24 20" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true"><path d="M1 10h3m2-4v8m4-12v16m4-14v12m4-10v8m2-4h3"/></svg> IC-705 · SD 开发版</div>
<h1>Fusion P1<span>屏幕预览</span></h1></div>
<p class="note">480 × 272 模拟器原图<br>离线查看，不连接电台，不发射</p>
</header>
<nav id="tabs" aria-label="页面分类"></nav>
<div class="layout">
<section>
<figure class="viewport"><div class="frame"><img id="screen" alt="天气预览" width="480" height="272"><div id="touch" role="group" aria-label="屏幕内可操作区域"></div></div></figure>
<p id="tip"></p>
<select id="select" aria-label="选择画面"></select>
<div class="info" aria-live="polite">
<div class="row"><h2 id="title"></h2><span id="source"></span></div>
<p id="caption"></p>
<div id="legend" hidden><span>良好</span><span>一般</span><span>较差</span><span>无数据</span></div>
</div>
<div class="foot">
<span class="note">使用键盘 ← → 或下方按钮切换同组画面</span>
<div class="arrows"><button id="prev" type="button">← 上一张</button><button id="next" type="button">下一张 →</button></div>
</div></section>
<aside class="side" aria-label="本组画面"><div class="sideHead"><span id="category"></span><span id="count"></span></div><div id="list"></div></aside>
</div>
<noscript>请下载 HTML 文件后，在允许本地 JavaScript 的浏览器中打开。</noscript>
<footer>
使用 LVGL 固件界面生成。传图使用模拟端，官方手机 App 和实体电台仍需实测。所有时间均为样本时刻。<br>
天气与气象剖面取自 Open-Meteo（CC BY 4.0，已换算和分级），HF 参考数据来自 Paul, N0NBH / HAMQSL.com，报告来自 PSK Reporter、WSPR.live 与 WSPRnet 贡献者。
</footer>
</main>
<script id="data" type="application/json">__DATA__</script>
<script>
'use strict';
const byId=id=>document.getElementById(id);
const groups=JSON.parse(byId('data').textContent);
const tabs=byId('tabs'), list=byId('list'), select=byId('select');
const pad=n=>String(n).padStart(2,'0');
let g=-1,i=0,activePhoto='',confirmOrigin='';
function button(label,fn){
 const b=document.createElement('button');b.type='button';b.textContent=label;b.onclick=fn;return b;
}
groups.forEach((s,j)=>tabs.append(button(s.title,()=>show(j,0))));
const index=new Map();
groups.forEach((s,j)=>s.items.forEach((p,k)=>index.set(p.key,[j,k])));
const bands=groups.flatMap(s=>s.items).filter(p=>p.menu);
function controls(key,menu){
 const box=byId('touch'),tip=byId('tip');
 box.replaceChildren();tip.textContent='';
 function link(dst,label,x,y,w,h,callback){
  if(!callback && (dst===key || !index.has(dst)))return;
  const b=button('',callback || (()=>show(...index.get(dst))));
  b.setAttribute('aria-label',label);b.title=label;b.dataset.go=dst;
  const pct=(v,d)=>100*v/d+'%';
  Object.assign(b.style,{left:pct(x,480),top:pct(y,272),width:pct(w,480),height:pct(h,272)});
  box.append(b);
 }
 const prefix=groups[g].title==='数据回放'?key.split('-')[0]+'-':'';
 const page=key.slice(prefix.length),en=page.endsWith('-en')?'-en':'';
 const chart=en?page.slice(0,-3):page;
 const weather=['wx','cloud','rain','snow','fog','night'].includes(chart);
 const selected=bands.find(p=>p.key===key);
 if(key==='grid'||(menu && selected)){
  bands.forEach((p,t)=>link(p.key,'选择 '+p.mhz+' MHz',23+110*(t%3),59+52*Math.floor(t/3),104,45,()=>show(...index.get(p.key))));
  if(menu)link(key,'返回当前频段',353,215,104,45,()=>show(g,i));
  tip.textContent='点任一业余频段，查看主屏左下角的频段、依据和颜色。'+(menu?'右下角返回当前频段。':'');
 }else if(selected){
  link('menu'+selected.band,'重新选择频段',61,50,341,59,()=>show(g,i,true));
  link('wx','天气与传播',3,241,186,30);
  tip.textContent='点大号频率数字重新选频段，点左下角色条进入天气与传播。预览不会操作电台。';
 }else if(weather || ['hf','vu','hf-guide','vu-guide'].includes(chart)){
  if(!weather)link(prefix+'wx'+en,'天气',5,4,101,39);
  link(prefix+'hf'+en,'高频传播',106,4,95,39);
  link(prefix+'vu'+en,'甚高频和特高频',201,4,74,39);
  if(weather && !en)link(prefix+'detail','详细预报',4,234,240,38);
  if(!prefix && !weather){
   const guide=chart.endsWith('-guide');
   link((guide?chart.slice(0,-6):chart+'-guide')+en,guide?'返回数据':'查看依据',4,234,240,38);
  }
  if(!prefix && (chart==='wx'||!weather))link(chart+(en?'':'-en'),en?'切换到中文':'切换到英文',420,232,60,40);
  tip.textContent='可点屏幕上方的 WX、HF 和 V/U 切页'+(prefix?'，保持当前网格。':'。')+
    (weather&&!en?'点左下角查看预报。':!weather&&!prefix?'点左下角切换说明。':'');
 }else if(page==='detail'){
  link(prefix+'wx','返回天气概览',408,193,72,43);
  tip.textContent='点屏幕右侧「概览」返回。';
 }else if(key==='main'){
  link('wait','手机传图',255,181,149,30);
  link('gal-p0','已传图示例的图库',343,24,75,21);
  tip.textContent='点「手机传图」演示一次从手机接收的过程。无需联网。';
 }else if(key==='wait'){
  link('ask','模拟收到手机发送的照片',16,61,448,132);
  link('main','取消',159,208,163,40);
  tip.textContent='点屏幕中的电台 IP 地址模拟来图。实际使用时需在手机 App 发送。';
 }else if(key==='ask'){
  link('main','拒绝接收',61,208,164,40);
  link('saved','接收图片并存卡',257,208,163,40);
  tip.textContent='核对手机地址后点「接收」。此处使用模拟数据。';
 }else if(key==='live'){
  link('gal-p0','手机相册',255,213,149,30);
  link('gal-r0','收图册',410,157,65,33);
  link('gal-p0','图库',343,24,75,21);
  link('wait','手机传图',255,181,149,30);
  tip.textContent='点「图库」「相册」或「收图册」重新打开已存图片。';
 }else if(['saved','back2','back3','back-rx','back-rx2'].includes(key)){
  const rx=key.startsWith('back-rx');
  const album=rx?['back-rx','back-rx2']:['saved','back2','back3'];
  link(album[(album.indexOf(key)+1)%album.length],'查看下一张图',5,48,243,194);
  link('gal-'+(rx?'r':'p')+album.indexOf(key),'打开图库',343,24,75,21);
  link(rx?'gal-p0':'live',rx?'手机相册':'返回接收',255,213,149,30);
  link(rx?'live':'gal-r0',rx?'返回接收':'收图册',410,157,65,33);
  link('live','退出相册',410,231,65,35);
  link('pick','用当前图片选择制式',410,195,65,33,()=>show(...index.get('pick'),false,key));
  tip.textContent='点上方「图库」选择、放大或删除。点图片翻页，点「发送」只进入制式选择。';
 }else if(groups[g].title==='图库管理'){
  const m=key.match(/^(gal|zoom|multi|multi-ask|done)-([pr])([0-9])$/);
  if(m){
   const [,kind,src,num]=m,n=Number(num),rx=src==='r';
   const photos=rx?['back-rx','back-rx2']:['saved','back2','back3'];
   const grid='gal-'+src,zoom='zoom-'+src,group='multi-'+src,ask='multi-ask-'+src;
   const remove=(mask,x,y,w,h)=>{
    const target=ask+mask;
    link(target,'核对待删除的图片',x,y,w,h,()=>{
     confirmOrigin=key;show(...index.get(target));
    });
   };
   if(kind==='gal'||kind==='multi'){
    const multi=kind==='multi';
    link(multi?grid+'0':'live','返回',382,26,92,32);
    photos.forEach((v,t)=>{
     const action=multi?group+(n^(1<<t)):n===t?zoom+t:grid+t;
     link(action,(multi?'切换选择':n===t?'放大':'选择')+'第 '+(t+1)+' 张图片',6+118*t,61,114,81);
    });
    if(multi){
     link(group+((1<<photos.length)-1),'选本页',122,230,79,38);
     link(group+'0','全不选',205,230,79,38);
     link(grid+'0','取消多选',288,230,85,38);
     if(n)remove(n,379,230,95,38);
     tip.textContent='点各张图片切换勾选，或点「选本页」。点「删除」会先列出选中的文件。';
    }else{
     link('gal-p0','手机图片',6,26,98,32);link('gal-r0','收到的图片',108,26,98,32);
     link(zoom+n,'放大查看',122,230,79,38);
     link(photos[n],'选用当前图片',205,230,79,38);
     link(group+'0','进入多选',288,230,85,38);
     remove(1<<n,379,230,95,38);
     tip.textContent='点图选中，再点一次放大。选用返回 SSTV。也可点「多选」或「删除」。';
    }
   }else if(kind==='zoom'){
    if(n>0)link(zoom+(n-1),'上一张',311,117,78,33);
    if(n+1<photos.length)link(zoom+(n+1),'下一张',395,117,78,33);
    link(photos[n],'选用当前图片',311,155,162,34);
    remove(1<<n,311,194,162,34);
    link(grid+n,'返回图库',311,233,162,34);
    tip.textContent='选择左右箭头查看其他图片，或选用当前图片。这里不会发射。';
   }else if(kind==='multi-ask'){
    const one=(n&(n-1))===0, i=one?Math.log2(n):0;
    const valid=[group+n,...(one?[grid+i,zoom+i]:[])];
    const cancel=valid.includes(confirmOrigin)?confirmOrigin:group+n;
    link('done-'+src+n,'模拟确认删除',15,227,218,40);
    link(cancel,'取消并返回',247,227,218,40);
    tip.textContent='演示已进入可确认状态。左侧模拟删除，右侧取消。真实 SD 卡上的删除不可撤销。';
    confirmOrigin='';
   }else{
    link(grid+'0','重置这组示例',383,26,91,32);
    tip.textContent='这是模拟删除后的画面。点右上角「返回」重置示例。';
   }
  }else{
   link('gal-p0','返回小相册演示',383,26,91,32);
   if(key==='wall'){
    link('page2','查看下一页',325,26,46,32);link('all8','演示多选整页',288,230,85,38);
   }else if(key==='page2'){
    link('wall','查看上一页',215,26,46,32);
   }else if(key==='all8'||key==='expired8'){
    link('all8ask','核对本页的 8 张照片',379,230,95,38);link('wall','取消',288,230,85,38);
   }else if(key==='all8ask'){
    link('gone8','模拟删除本页',15,227,218,40);link('all8','取消',247,227,218,40);
   }
   tip.textContent='多页示例只演示翻页和整页删除。完整选图操作请打开「手机图库」。';
  }
 }else{
  const n=key==='pick'?1:key==='avt3'?16:key==='r12p'?2:key.startsWith('mode')?Number(key.slice(4)):0;
  if(n>=1&&n<=28){
   const mode=v=>v===1?'pick':'mode'+v;
   link(mode(n===1?28:n-1),'上一制式',253,180,152,34);
   link(mode(n===28?1:n+1),'下一制式',253,214,152,32);
   if(n===2)link(key==='r12p'?'mode2':'r12p','切换 Robot 12 时序',408,45,72,38);
   if(n===16)link(key==='avt3'?'mode16':'avt3','切换 AVT 90 前导',408,45,72,38);
   link(activePhoto||'saved','取消选择，返回原图',410,231,65,35);
   tip.textContent='点上一制式、下一制式切换。'+([2,16].includes(n)?'右上角可切换发送格式。':'')+'点右下角回到原图。预览中禁用发射。';
  }
 }
}
function show(j,k,menu=false,photo=activePhoto){
 const s=groups[j], size=s.items.length;
 i=(k+size)%size;
 if(j!==g){
  g=j;
  Array.from(tabs.children).forEach((b,t)=>b.setAttribute('aria-pressed',String(t===j)));
  list.replaceChildren();select.replaceChildren();
  s.items.forEach((p,t)=>{
   const b=button(p.title,()=>show(j,t));
   const num=document.createElement('span');num.className='num';num.textContent=pad(t+1);
   b.prepend(num);list.append(b);
   select.append(new Option(pad(t+1)+' / '+pad(size)+'　'+p.title,String(t)));
  });
  byId('source').textContent=s.brief;byId('category').textContent=s.title;
 }
 const p=s.items[i];
 activePhoto=p.photos && Object.hasOwn(p.photos,photo)?photo:'';
 const img=byId('screen');img.alt=s.title+' · '+p.title+(menu?' · 波段选择':'');
 if(activePhoto){
  const [a,b]=index.get(activePhoto);
  img.alt+=' · '+groups[a].items[b].title;
 }
 img.src=menu?p.menu:activePhoto?p.photos[activePhoto]:p.url;
 controls(p.key,menu);
 byId('title').textContent=p.title;byId('caption').textContent=p.text;
 byId('count').textContent=pad(i+1)+' / '+pad(size);
 byId('legend').hidden=!['传播','频段','数据回放'].includes(s.title);
 select.value=String(i);
 Array.from(list.children).forEach((b,t)=>b.setAttribute('aria-pressed',String(t===i)));
 const active=list.children[i],a=active.getBoundingClientRect(),r=list.getBoundingClientRect();
 if(a.top<r.top) list.scrollTop-=r.top-a.top;
 if(a.bottom>r.bottom) list.scrollTop+=a.bottom-r.bottom;
 try{history.replaceState(null,'','#'+(menu?'menu'+p.band:p.key)+(activePhoto?'~'+activePhoto:''))}catch(_){}
}
byId('prev').onclick=()=>show(g,i-1);byId('next').onclick=()=>show(g,i+1);
select.onchange=()=>show(g,Number(select.value));
document.addEventListener('keydown',e=>{
 if(e.target===select || e.altKey || e.ctrlKey || e.metaKey)return;
 if(e.key==='ArrowRight'||e.key==='ArrowLeft'){e.preventDefault();show(g,i+(e.key==='ArrowRight'?1:-1))}
});
function start(){
 const item=bands.find(p=>location.hash==='#menu'+p.band);
 if(item){show(...index.get(item.key),true);return}
 const [key,photo='']=location.hash.slice(1).split('~');
 if(index.has(key)){show(...index.get(key),false,photo);return}
 show(0,0);
}
window.addEventListener('hashchange',start);start();
</script></body></html>"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ui", required=True, type=Path)
    parser.add_argument("--online", type=Path)
    parser.add_argument("--sample", type=Path)
    parser.add_argument("--region", nargs=3, action="append", default=[],
                        metavar=("KEY", "DIRECTORY", "SAMPLE"), help="extra wx, hf and vu replay")
    parser.add_argument("--out", required=True, type=Path)
    a = parser.parse_args()
    if bool(a.online) != bool(a.sample):
        parser.error("--online and --sample must be used together")
    if a.region and not a.online:
        parser.error("--region requires --online and --sample")
    keys = [key for key, _, _ in a.region]
    if len(set(keys)) != len(keys) or any(not key.isalnum() or key == "online" for key in keys):
        parser.error("use distinct alphanumeric region keys other than online")
    data = sections(a.ui, a.online, a.sample, a.region)
    body = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    with a.out.open("x", encoding="utf-8") as f:
        f.write(HTML.replace("__DATA__", body))
    frames = sum(1 + ("menu" in item) + len(item.get("photos", {})) for g in data for item in g["items"])
    print(len(data), "groups,", frames, "images,", a.out.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
