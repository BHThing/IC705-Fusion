#!/usr/bin/env python3
"""Build a self-contained, host-only Chinese/English guide from simulator captures."""
import argparse
import json
from pathlib import Path
import re

from fusion_gallery import pack_png as png_uri

import lang
import kit_language

# Each entry identifies both languages in the same scene. Do not mix the
# "missing card app" main-menu fixture with the app's own simulator.
SCENES = [
    ("设置", "语言选择", "Language", "ui", "cn_set_display",
     "从 SET → Display → Language 选择 Chinese (SC) 或 English，关机再开机。中文需要卡上的 LANG.TXT 和 LANG.FNT。"),
    ("设置", "开机与回退", "Stock boot", "ui", "home-stock",
     "SET → Others → 启动与回退。画面是操作提示。仅适用于已经安装标准 ShackBox 引导的机器，先断开 USB 和外部电源。"),
    ("设置", "无线网络", "WLAN", "menu", "WLAN_SET",
     "开启 WLAN，扫描并连接可信网络。天气与传播数据源的证书要求见使用说明，联网前先校时。"),
    ("设置", "时钟", "Time", "menu", "TIME_SET",
     "检查日期、UTC 和时区。卫星位置与传播缓存有效期都依赖正确的时钟。"),
    ("设置", "卫星定位", "GPS", "menu", "GPS",
     "出门后确认电台实际定位状态。此处是 GPS 设置，业余卫星过境列表在 SAT。"),
    ("设置", "存储卡", "SD card", "menu", "SD_CARD",
     "更换版本前，在电脑上备份整张卡。相册中的文件、设置及程序文件需要分开管理。"),
    ("设置", "电台资料", "My station", "menu", "MY_STATION",
     "使用时请核对本台呼号和实际位置。示例卡中的资料仅用于模拟。"),
    ("相册", "手机传图入口", "SSTV", "menu", "app_SSTV",
     "打开 SSTV 的「手机传图」后再用 ST-4001A/I 传送。先核对发件设备和接收提示。官方手机端兼容性待实机验证。"),
    ("相册", "图库首页", "Gallery", "ui", "page1",
     "点左上角的「照片」或「收图」切换来源。每页 8 张。先点缩略图，再点「查看」或再点一次缩略图。"),
    ("相册", "图库翻页", "Next page", "ui", "page2",
     "顶部的左右箭头切换页面。旋转 MULTI 也可以跨页选图。角标和下方序号用于核对当前选中的文件。"),
    ("相册", "大图与选用", "Picture detail", "ui", "zoom9",
     "左右箭头换图。「选用」把图片送回 SSTV 预览，仍须选制式并单独确认发射。"),
    ("相册", "选择制式", "Select mode", "ui", "picker-start",
     "选好图片，点「发送」进入准备页，再点蓝色的「选择制式」打开列表。图像和文件名保持不变。"),
    ("相册", "滑动选择制式", "Swipe, then tap", "ui", "mode-list",
     "上下滑动浏览全部 28 种制式，每行显示序号、名称、分辨率和时长。点选一行回到原图。点「取消」或按 EXIT 保留原选择。"),
    ("相册", "核对发射限时", "Check TX timeout", "ui", "picker-p7",
     "第 28 种 Pasokon P7 约需 408 秒，含余量至少需要 7 分钟的 TOT。限时不足时不能发射。选中制式不会发射。"),
    ("相册", "多选图片", "Select several", "ui", "all8",
     "点「多选」后按缩略图勾选，或点「选本页」。绿色边框和叉号标识待删项。一次最多处理当前页的 8 张。"),
    ("相册", "确认删除", "Confirm deletion", "ui", "all8ask",
     "逐项核对缩略图、文件名和目录。左侧确认会从 SD 卡永久删除，右侧取消或按 EXIT 保留。等待 15 秒也会取消。"),
    ("相册", "D-STAR 图片", "D-STAR picture", "menu", "PICTURE",
     "D-STAR 页记录原始数据。手机照片请用「扩展 → 手机传图」接收，再从相册选用并准备 SSTV。"),
    ("传播", "天气预报", "Weather", "weather", "wx",
     "温度、风、湿度和气压位于上方，下方按小时显示气温与降水概率。底栏核对来源与缓存时间。这里是固定示例。"),
    ("传播", "短波昼夜", "HF outlook", "weather", "hf",
     "按波段组查看 N0NBH 全球昼夜参考。绿色良好、黄色一般、红色较差、灰色未知。不能据此判断某一条路径一定能通联。"),
    ("传播", "附近传播", "VHF / UHF", "weather", "vu",
     "50、144、430 MHz 分别展示近期观测或可用的估算。WSPR、PSK 对应通联报告，Tropospheric estimate 表示气象推算。无报告不等于传播差。"),
    ("传播", "路径估算", "Path estimate", "menu", "app_PROP",
     "PROP 根据起点、目标和太阳活动参数估算路径。这里的色块按页面下方的开放、吸收、关闭图例读取。"),
    ("卫星", "过境预报", "Passes", "sat", "sat_1_passes",
     "检查位置、时间、TLE 与下行频率表。列表默认跟随近期过境目标。点选行后可以锁定目标。"),
    ("卫星", "接收跟踪", "Tracking", "sat", "sat_3_track",
     "跟踪中只调整接收频率，补偿下行多普勒偏移。这里用 2026 年 12 月 16 日格林尼治的历史数据回放。"),
    ("卫星", "北偏西方位", "Northern sky", "sat", "north",
     "方位角从正北顺时针计。342° 在正北偏西约 18°。图形和下行频率均由模拟器生成。"),
    ("数传", "弱信号", "FT8 / FT4", "menu", "FT8",
     "查看瀑布图、解码和时隙状态。使用前检查模式、UTC 和工作频率，示例频率只用于界面说明。"),
    ("数传", "位置报告", "APRS", "menu", "APRS",
     "上方是当前电台频率，底部可以提示 APRS 设置的频率。实际使用需要匹配当地频率和台站设置。"),
    ("数传", "数字语音列表", "DV modes", "menu", "DV_MODES",
     "DMR、YSF (C4FM)、P25、NXDN 等是不同的数字语音制式。此图只演示菜单，未逐项做实机收发。"),
    ("数传", "数字语音参数", "DV mode", "menu", "DV_MODE",
     "核对当前制式和接收状态。具体选项随制式和电台设置变化。"),
    ("数传", "语音模式", "Voice modes", "menu", "VOICE_MODES",
     "逐项检查自动增益和接收滤波器。麦克风和发射参数请按设备状态设置。"),
    ("数传", "录音", "Record", "menu", "RECORD",
     "录音前核对存储空间和格式。录制的 WAV 文件可在电脑上检查。"),
    ("数传", "莫尔斯练习", "Morse practice", "menu", "app_MORSE",
     "这是扬声器练习页面。与接收信号的 CW 解码功能分开。"),
    ("报文", "航空报文", "ACARS", "menu", "app_ACARS",
     "列表中的长消息会省略尾部。点击相应行可以进入阅读页。"),
    ("报文", "航空报文详情", "Read ACARS", "menu", "read_ACARS",
     "阅读页展开所选消息，按返回键回到列表。示例数据来自模拟器。"),
    ("报文", "船舶信息", "AIS", "menu", "app_AIS",
     "点选列表中感兴趣的船舶，进入详细页面查看。"),
    ("报文", "船舶详情", "Read AIS", "menu", "read_AIS",
     "长名称请以详情页为准。画面中的船舶信息由测试程序提供。"),
    ("报文", "寻呼信息", "POCSAG", "menu", "app_POCSAG",
     "模拟寻呼报文按行排列。仅应接收、查看获准处理的通信。"),
    ("报文", "寻呼详情", "Read POCSAG", "menu", "read_POCSAG",
     "阅读页显示所选测试消息。按返回键可继续查看其他消息。"),
    ("报文", "航行警告", "NAVTEX", "menu", "app_NAVTEX",
     "持续接收时文本向上滚动，旧行可能超出显示区。完整报文请进入阅读页查看。"),
    ("报文", "航行警告详情", "Read NAVTEX", "menu", "read_NAVTEX",
     "这是模拟接收的消息，不能用于实际航行决策。"),
]


STANDALONE = [
    ("独立应用", "自动链路建立", "2G ALE", "arm", "ALE-listen",
     "只接收。在 ALE 呼叫频率使用 USB。接收列表显示电台、类型、质量、次数及时间。"),
    ("独立应用", "CW 扫描", "CW Skimmer", "arm", "CWSKIM-listen",
     "在 CW 或 USB 模式收听，点「下一条」查看信号位置。监看表位于卡上的 SKIMCALL.TXT。"),
    ("独立应用", "数字语音", "FreeDV", "arm", "FREEDV-main",
     "下方可选 700D、700E 或 1600。示例停在电台启动阶段，发射关闭。发射条件由原有保护逻辑判断。"),
    ("独立应用", "日夜线与电台", "HamClock", "arm", "HAMCLOCK-world",
     "亮点是示例台站。太阳用实心标出，月球用空心环。截图只载入了模拟时间和三处坐标，未加载陆地轮廓。"),
    ("独立应用", "短消息", "JS8", "arm", "JS8-main",
     "点「速度」选择接收速度，「偏移」调整音频偏移。呼号、消息原文和模式名保留原始格式。"),
    ("独立应用", "弱信号接收", "JT9", "arm", "JT9-main",
     "等待 UTC 同步后再查看解码结果。此页面用于 JT9 接收，FT8 和 FT4 在另外的页面。"),
    ("独立应用", "离线地图", "Map", "arm", "MAP-main",
     "右侧可放大、缩小和居中。示例尚无定位，也没有载入本地地图。地图文件和定位信息需要另外准备。"),
    ("独立应用", "气象广播警报", "NOAA SAME", "arm", "NWRSAME-tone",
     "模拟 1050 Hz 提示音。该功能面向 NOAA 气象广播覆盖地区，与在线天气分开。警报仅供功能验证。"),
    ("独立应用", "天气传真收图", "WEFAX", "arm", "WEFAX-main",
     "等待起始音时，按发射台的时间表选择行速并接收。这里的气象传真与 SSTV 图片相册分开。"),
    ("独立应用", "数据链路", "XARA", "arm", "XARA-main",
     "先核对本台呼号、对方和模式。图中没有活动连接，按钮的出现不代表电台已经开放发射。"),
    ("应用操作", "暂停 CW 扫描", "Pause CW Skimmer", "arm", "CWSKIM-pause",
     "按「暂停」后，底部同一位置改为「继续」。主屏仍可看到接收状态和列表。"),
    ("应用操作", "查看电台信息", "Station details", "arm", "CWSKIM-stn",
     "点呼号查看详情。未定位时不计算本台到对方的距离。示例呼号仅用于界面验证。"),
    ("应用操作", "输入对方呼号", "Call entry", "arm", "CWSKIM-key",
     "呼号栏为空时进入输入键盘。「删除」退一格，右下角箭头取消输入，不影响相册照片。"),
    ("应用操作", "保存通联日志", "Log a QSO", "arm", "CWSKIM-qso",
     "确认呼号与模式后点「保存」，或点返回箭头取消。此操作不发射无线电信号。"),
    ("应用操作", "查询卡内记录", "Offline lookup", "arm", "HAMCLOCK-lookup",
     "点击地图上的台站后可以查看卡内已有的记录。画面显示的是未命中缓存时的提示。"),
    ("应用操作", "天气传真未启动", "WEFAX unavailable", "arm", "WEFAX-error",
     "模拟接收器启动失败。可以点「退出」检查 DSP 程序和可用内存。"),
]


def standalone_entries():
    """Reference indexes only. Local app prompts are absent from LANG.TXT."""
    entries = []
    for app, path in kit_language.SCREENS.items():
        text = (kit_language.SRC / path).read_text(encoding="utf-8")
        pairs = kit_language.prompt_pairs(text)
        for i, (en, zh) in enumerate(dict.fromkeys(pairs), 1):
            entries.append([f"KIT_{app}_{i:03d}", zh, en])
    return entries


def pack_png(path):
    return png_uri(path).split(",", 1)[1]


# Searchable routes for P2 controls. Kept off the radio and out of LANG.TXT.
P2_ROUTES = [
    ("起步", "boot", "开机系统选择", "Choose system", "从 SD 冷启动", "SD cold start",
     "轻点 POWER 从卡启动。进入选择页后，点左侧 Fusion P2 继续。右上角可切换本页语言。"),
    ("起步", "stock", "回到原厂的确认页", "Start Icom 1.40", "启动页 → 原厂 1.40", "Choose system → Icom 1.40",
     "选择原厂后先确认关机。待屏幕完全熄灭，再按住 POWER 至少半秒开机。1.40 是这台电台的已知原厂版本。"),
    ("起步", "home", "首页频谱", "Home", "启动页 → Fusion P2", "Choose system → Fusion P2",
     "左上角选择制式。点主频率进入波段寄存器，右侧查看 VFO 与步进。底部是频谱功能键。"),
    ("起步", "menu1", "MENU 第一页", "MENU 1", "按 MENU → 1", "MENU → 1",
     "常用功能保留分页操作，从这里进入主屏仪表。"),
    ("起步", "menu2", "MENU 第二页", "MENU 2", "按 MENU → 2", "MENU → 2",
     "点击图片打开传图方式选择。进入页面本身不会发射。"),
    ("起步", "more", "MENU 扩展", "More", "按 MENU → 扩展", "MENU → More",
     "天气和传播合用一个按键。相册、手机传图、卫星、地图和显示均可直接进入。"),
    ("起步", "display", "显示与语言", "Display & language", "扩展 → 显示", "More → Display",
     "可选简体中文和 English。保存语言后正常关机重启。更多设置保留原详细选项。"),
    ("起步", "contrast-home", "户外模式首页", "High contrast", "显示 → 户外高对比 → 主屏", "Display → High contrast → Home",
     "高对比配色强化频谱曲线和数字读数。实际亮度还受液晶屏及环境光影响。"),
    ("选频", "meters", "多功能仪表", "Meter", "菜单 1 → 仪表", "MENU 1 → Meter",
     "MENU 第 1 页选择仪表。主频率保持可见，测量值随状态刷新。短横线表示暂无数据，TEMP raw 是原始读数。"),
    ("选频", "bands", "波段寄存器", "Band register", "主屏 → 点频率或波段", "Home → Frequency or band",
     "点主频率打开。绿色、黄色、红色表示良好、一般、较差，灰色表示缺少数据或不适用。通用下方可直达传播信息。"),
    ("选频", "slots", "同波段的三个寄存器", "Three registers", "波段寄存器 → 长按波段", "Band register → Hold band",
     "长按波段打开寄存器列表。数据在正常关机或切换应用时保存在 SD 卡。"),
    ("选频", "input", "直接输入频率", "Direct entry", "波段寄存器 → F-INP", "Band register → F-INP",
     "点击波段寄存器右上角 F-INP。先核对数值与单位，再确认应用。"),
    ("选频", "reject", "越界输入保护", "Out of range", "F-INP → ENT", "F-INP → ENT",
     "输入不在可用范围时显示提醒。返回后继续使用原有接收频率。"),
    ("模式", "mode", "MODE 快捷选择", "MODE", "主屏 → 左上角模式", "Home → Mode",
     "点主屏左上角模式。右上角直达 FT8/FT4，第二行 DV 展开数字语音。"),
    ("模式", "dv", "数字语音", "Digital voice", "模式 → DV", "MODE → DV",
     "数字模式集中选择。可用的收发能力取决于具体模式、硬件和当前设置。"),
    ("模式", "nxdn", "NXDN 两种速率", "NXDN variants", "模式 → DV → NXDN", "MODE → DV → NXDN",
     "NXDN 按键再展开 48 和 96。"),
    ("模式", "freedv", "FreeDV 三种制式", "FreeDV variants", "模式 → DV → FreeDV", "MODE → DV → FreeDV",
     "按下 FreeDV 后选择 700D、700E 或 1600。"),
    ("模式", "ft8", "FT8 接收列表", "FT8 receive", "模式 → FT8/FT4 → FT8", "MODE → FT8/FT4 → FT8",
     "顶部直接切换 FT8、FT4、JT65。图中为模拟报文，进入页面不会开启自动通联。"),
    ("模式", "ft4", "FT4 接收列表", "FT4 receive", "模式 → FT8/FT4 → FT4", "MODE → FT8/FT4 → FT4",
     "FT4 周期为 7.5 秒。切换模式会停止当前通联，首次测试请保持发射关闭。"),
    ("模式", "digital-group1", "数字模式目录", "Digital", "扩展 → 数字模式", "More → Digital",
     "扩展菜单中的数字模式共七页，显示内置、已安装或未安装状态。底部可跳转图片、相册和手机传图。"),
    ("图传", "picture", "图片方式自动匹配", "Picture mode", "菜单 2 → 图片", "MENU 2 → Picture",
     "MENU 第 2 页点图片。根据当前模式预选 SSTV、D-STAR 或 C4FM，也可以手动改选。"),
    ("图传", "phone", "ST-4001A/I 接收确认", "Phone", "扩展 → 手机传图", "More → Phone",
     "核对手机地址和文件大小后接收。图中为本地模拟请求，实际手机和电台互通待验证。"),
    ("图传", "photos", "手机照片", "Album", "扩展 → 相册", "More → Album",
     "从相册查看、选用、翻页或删除。测试照片使用色块和彩条。"),
    ("图传", "dstar-rx", "D-STAR 接收记录", "D-STAR receive", "图片 → D-STAR → 收图", "Picture → D-STAR → Receive",
     "保留接收原始数据供检查。尚不能从这些记录重建完整图片。"),
    ("图传", "c4fm-rx", "C4FM 接收", "C4FM receive", "图片 → C4FM → 收图", "Picture → C4FM → Receive",
     "实验支持部分 YSF Data FR 图片。只保存完整、校验通过且可解码的基线 JPEG，最大 64 KiB。"),
    ("图传", "c4fm-prep", "C4FM 发图准备", "Prepare picture", "图片 → C4FM → 发图准备", "Picture → C4FM → Prepare",
     "可本地选图预览。数字图片发射保持锁定，尚未验证空中兼容性。"),
    ("图传", "sstv-source", "SSTV 选图准备", "Select image", "相册 → 选用 → 选择制式", "Album → Use → Select mode",
     "在相册中选用图片后进入预览。发送有独立确认及发射限制。画面为本地测试状态。"),
]


def build(args):
    english = dict(lang.load_english())
    zh_file = Path(__file__).resolve().parents[1] / "src/ui/lang/zh.txt"
    parsed = lang.read(zh_file.read_bytes(), english)
    if parsed.bad or parsed.unknown or set(parsed.entries) != english.keys():
        raise ValueError("the reference requires matching English and Chinese tables")
    entries = [[key, parsed.entries[key], text] for key, text in english.items()]
    entries.extend(standalone_entries())
    screens = []
    scenes = []
    if args.p2:
        for group, key, zh, en, z_route, e_route, hint in P2_ROUTES:
            ident = "P2_" + key.replace("-", "_").upper()
            entries.append([ident, zh + "　·　" + z_route, en + "  ·  " + e_route])
            scenes.append((group, zh, en, "p2", key, z_route + "。 " + hint))
    for group, title, caption, where, key, hint in scenes + SCENES + (STANDALONE if args.arm else []):
        def file(code):
            if where == "p2":
                return args.p2 / (("en-" if code == "en" else "") + key + ".png")
            if where == "arm":
                return args.arm / code / (key + ".png")
            if where == "weather":
                return args.ui / (key + ("-en" if code == "en" else "") + ".png")
            if where == "ui":
                return args.ui / (("en-" if code == "en" else "") + key + ".png")
            return (args.sat if where == "sat" else args.pages) / code / (key + ".png")
        codes = [pack_png(file(code)) for code in ("zh", "en")]
        if codes[0] == codes[1]:
            raise ValueError(f"{key}: identical captures for both languages")
        if where == "p2":
            key = "P2_" + key.replace("-", "_").upper()
        screens.append([group, title, caption, key, hint, *codes])
    data = json.dumps([screens, entries], ensure_ascii=False, separators=(",", ":"))
    if len({s[3] for s in screens}) != len(screens):
        raise ValueError("duplicate screen identifier")
    if re.search(r"[\u3040-\u30ff]", data):
        raise ValueError("unexpected kana in the two-language text tables")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(HTML.replace("@@DATA@@", data.replace("<", r"\u003c")), encoding="utf-8")
    print(f"{args.out.name}: {len(screens)} screen pairs and {len(entries)} entries")


HTML = r'''<!doctype html>
<html lang="zh-Hans"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; base-uri 'none'; form-action 'none'">
<title>IC-705 Fusion P2 · 中英操作对照</title>
<style>
:root{color-scheme:light;--ink:#132e3b;--muted:#526978;--line:#cbd9dd;--wash:#eaf1f2;--teal:#026861;--white:#fff}
*{box-sizing:border-box}body{font:16px/1.6 system-ui,"PingFang SC","Microsoft YaHei",sans-serif;background:#f4f7f7;color:var(--ink);margin:0}
main,header>div,footer{max-width:1180px;margin:auto;padding:0 24px}
header{background:#102e3d;color:white}header>div,.row,.between,nav,.control,.tags,.steps,.pager,figure div{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.between,header>div,.steps,figure div{justify-content:space-between}
header>div{padding-block:26px 20px}header b{font:600 13px ui-monospace,monospace;letter-spacing:1.9px;color:#90dcd2}
h1{font-size:clamp(23px,3vw,30px);margin:4px 0 0;letter-spacing:.03em}h2{font-size:22px;margin:0;line-height:1.35}
nav{background:#08202c;padding:5px;border-radius:10px;gap:3px}
button,input,select{font:inherit;color:inherit;padding:8px 14px;border:1px solid var(--line);border-radius:8px;background:white;min-height:44px}
button,select{cursor:pointer}button:enabled:hover{border-color:var(--teal);color:var(--teal);background:#effaf8}
button:disabled{opacity:.42;cursor:default}
.route{border:0;background:transparent;padding:4px 0;text-align:left;color:#04615a;min-height:40px;
  max-width:100%;overflow-wrap:anywhere;text-decoration:underline;text-underline-offset:4px}
button:focus-visible,input:focus-visible,select:focus-visible{outline:3px solid #e08b26;outline-offset:3px}
nav button{background:transparent;color:#d2e3e8;border:0;border-radius:6px;min-height:40px;padding:7px 17px}
nav button[aria-pressed=true]{color:#102e3d;background:#a0eee0;font-weight:650}
main{padding-top:24px}.intro,.muted,footer{color:var(--muted);font-size:14px}.intro{margin:0 0 17px}
.tags{gap:7px;margin-bottom:16px}.tags button{border-radius:24px;font-size:15px;min-height:39px;padding:6px 16px}
.tags [aria-pressed=true]{color:white;background:var(--teal);border-color:var(--teal)}
.steps{border-top:1px solid var(--line);padding:17px 0 12px}.steps .row{gap:8px}.steps select{min-width:220px}
.number,output,.key{font-family:ui-monospace,"SFMono-Regular",Consolas,monospace;font-variant-numeric:tabular-nums}
.number{color:var(--teal);font-size:14px}.caption{font-size:15px;margin-left:12px;font-weight:500;color:var(--muted)}
.frames{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:20px}figure{margin:0}
figure div{margin:4px 0 8px}figure b{font-size:14px}figure small{font:13px ui-monospace,monospace;color:var(--muted)}
img{display:block;width:100%;height:auto;aspect-ratio:480/272;background:#071219;border:6px solid #18333f;border-radius:9px}
.note{padding:13px 17px;border-left:4px solid var(--teal);margin:19px 0 13px;background:#e4efee;line-height:1.8}
.tools{display:flex;flex-wrap:wrap;gap:10px;align-items:center;margin-bottom:14px}.tools input{flex:1;min-width:min(100%,290px)}
.tools label{display:flex;align-items:center;gap:9px}input[type=checkbox]{min-height:20px;width:18px;accent-color:var(--teal)}
.tools .muted{margin:0}.tools button{background:var(--teal);color:#fff;border-color:var(--teal)}
table{width:100%;background:#fff;text-align:left;border-spacing:0;border:1px solid var(--line);border-radius:10px;table-layout:fixed;margin:14px 0}
th,td{padding:10px 14px;font-size:15px;overflow-wrap:anywhere;vertical-align:top;white-space:pre-wrap}
th{background:var(--wash);font-size:13px;color:var(--muted)}
th:first-child{width:35%;border-top-left-radius:9px}th:last-child{width:24%;border-top-right-radius:9px}
td{border-top:1px solid #dfe7e9}tbody tr:hover{background:#f3faf9}.key{color:var(--teal);font-size:13px;padding-top:12px}
.pager{gap:10px;justify-content:center}.pager output{min-width:80px;text-align:center}
mark{background:#ffdf91;color:#202b31;border-radius:3px}
footer{padding-block:20px 30px;border-top:1px solid var(--line);margin-top:24px}kbd{font:13px ui-monospace,monospace;background:white;border:1px solid var(--line);border-radius:5px;padding:2px 6px}
[hidden]{display:none!important}
@media(max-width:820px){.frames{grid-template-columns:1fr;gap:13px}.steps .row{width:100%}.steps select{flex:auto;min-width:0}main,header>div,footer{padding-inline:15px}
h2{font-size:20px}.caption{font-size:14px}.tags{gap:6px}.tags button{padding-inline:11px}footer{margin-top:16px}}
@media(max-width:640px){.tools>*{font-size:16px}.tools input{flex-basis:100%}.caption{display:block;margin-left:0}th,td{font-size:14px;padding:9px}
thead{position:absolute;overflow:hidden;width:1px;height:1px;clip-path:inset(50%)}table,tbody,tr,td{display:block;max-width:100%}
tr{border-bottom:1px solid var(--line);padding:7px}tr:last-child{border-bottom:none}td,.key{padding:3px 8px;border:0}
td:first-child{font-weight:600}td:nth-child(2){color:var(--muted)}.steps .row{flex-wrap:nowrap}.steps select{max-width:calc(100% - 112px)}}
@media print{body{background:white}header{color:#102e3d;background:white}nav,.tools,.pager,.tags,.steps .row,footer,.skip{display:none!important}tr,figure{break-inside:avoid}.frames{grid-template-columns:1fr 1fr}.steps{border:0}}
</style></head>
<body>
<header><div><div><b>IC-705 &nbsp;/&nbsp; FUSION P2</b><h1>中英操作对照</h1></div>
<nav aria-label="查阅方式"><button id="shots" aria-pressed="true" aria-controls="panels">画面对照</button><button id="terms" aria-pressed="false" aria-controls="lex">双语词表</button></nav>
</div></header>
<main>
<section id="panels" aria-label="中英文画面对照">
<p class="intro" id="heading"></p>
<div id="tabs" role="group" class="tags" aria-label="主题"></div>
<div class="steps"><div aria-live="polite"><div class="number" id="position"></div><h2><span id="title"></span><span id="caption" class="caption" lang="en"></span></h2></div>
<div class="row"><button id="prev" aria-label="上一组画面">←</button><select id="scene" aria-label="选择画面"></select><button id="next" aria-label="下一组画面">→</button></div></div>
<div class="frames"><figure><div><b>简体中文</b><small>ZH</small></div><img id="zh" width="480" height="272" alt=""></figure>
<figure><div><b lang="en">English</b><small>EN</small></div><img id="en" width="480" height="272" lang="en" alt=""></figure></div>
<p class="note" id="hint"></p>
<div class="between"><span class="muted">模拟器画面 · 非实时观测 · 在此操作不会连接电台或修改存储卡</span>
<button class="skip" id="searchPage">查相关词条</button></div>
</section>
<section id="lex" hidden aria-label="双语词表">
<p class="intro" id="legend"></p>
<div class="tools">
<input type="search" aria-label="查找中文、英文或资源名" placeholder="查找中文、英文或资源名，例如 删除、GPS、SAT_UP" id="q" autocomplete="off" spellcheck="false">
<select id="type" aria-label="筛选词条"><option value="all">全部词条</option><option value="diff">中英不同</option><option value="same">两种语言通用</option></select>
<button id="clear">清除</button>
</div>
<div class="between"><span class="muted" role="status" id="result"></span><div class="pager"><button id="prevpage" aria-label="上一页词条">上一页</button>
<output id="page"></output><button id="nextpage" aria-label="下一页词条">下一页</button></div></div>
<table aria-label="中英文与固件资源名"><thead><tr><th>简体中文</th><th lang="en">English</th><th>资源名</th></tr></thead><tbody id="rows"></tbody></table>
<p class="muted" id="empty" hidden>没有找到对应词条。可尝试较短的关键词，或选择「全部词条」。</p>
<p class="muted">%s、%d 等占位符运行时会替换为呼号、数值或其他文本。KIT_ 开头的是独立应用的提示，P2_ 开头的是快捷路径，编号仅用于检索。其余词条来自共用词表。表内没有外部数据和用户输入。</p>
</section>
</main>
<footer class="between"><span>离线查阅 · 不需要安装到电台</span><span><kbd>←</kbd> <kbd>→</kbd> 翻页　<kbd>/</kbd> 搜词　<kbd>Esc</kbd> 回到画面</span></footer>
<script id="data" type="application/json">@@DATA@@</script>
<script>
'use strict';
const byId=id=>document.getElementById(id);
const [scenes,entries]=JSON.parse(byId('data').textContent);
const fmt=x=>x.toLocaleString('en-US');
const same=entries.filter(item=>item[1]===item[2]).length;
byId('heading').textContent=fmt(scenes.length)+' 组电台画面，来自同一开发版的中文和英文模拟器。按主题切换，或用箭头依次查看。';
byId('legend').textContent=fmt(entries.length)+' 条词条和操作路径中有 '+fmt(same)+' 条两种语言通用。多个关键词用空格分隔，点击带下划线的 P2 路径可查看操作画面。';
let current=0,offset=0;
const size=30;
const groups=new Map();
for(const [i,s] of scenes.entries()){
  const [theme,name,caption]=s;
  if(!groups.has(theme)){
    const group=document.createElement('optgroup');group.label=theme;byId('scene').append(group);
    const btn=document.createElement('button');btn.textContent=theme;btn.addEventListener('click',()=>show(i));byId('tabs').append(btn);
    groups.set(theme,{group,btn});
  }
  const opt=document.createElement('option');opt.value=String(i);opt.textContent=name;groups.get(theme).group.append(opt);
}
function show(index){
  current=Math.max(0,Math.min(scenes.length-1,index));
  const [theme,name,caption,key,hint,zh,en]=scenes[current];
  for(const [g,item] of groups)item.btn.setAttribute('aria-pressed',String(theme===g));
  byId('position').textContent=String(current+1).padStart(2,'0')+' / '+scenes.length+'  ·  '+theme;
  byId('scene').value=String(current);
  byId('title').textContent=name;byId('caption').textContent=caption;byId('hint').textContent=hint;
  byId('zh').src='data:image/png;base64,'+zh;byId('en').src='data:image/png;base64,'+en;
  byId('zh').alt=name+' · 中文界面';byId('en').alt=caption+' · English interface';
  byId('prev').disabled=current===0;byId('next').disabled=current===scenes.length-1;
}
entries.sort((a,b)=>Number(b[0].startsWith('P2_'))-Number(a[0].startsWith('P2_')));
const searchIndex=entries.map(a=>a.join('\n').toLowerCase());
function write(cell,value,parts){
  if(!parts.length){cell.textContent=value;return}
  const low=value.toLowerCase();let start=0;
  while(start<value.length){
    let pos=-1,span=0;
    for(const word of parts){const j=low.indexOf(word,start);if(j<0)continue;
      if(pos<0||j<pos){pos=j;span=word.length}}
    if(pos<0){cell.append(value.slice(start));break}
    cell.append(value.slice(start,pos));
    const mark=document.createElement('mark');mark.textContent=value.slice(pos,pos+span);
    cell.append(mark);start=pos+span;
  }
}
function filter(page){
  const words=byId('q').value.trim().toLowerCase().split(/\s+/).filter(Boolean);
  const type=byId('type').value;
  const items=entries.filter(([key,zh,en],i)=>(type==='all'||(type==='same')===(zh===en))&&words.every(w=>searchIndex[i].includes(w)));
  const pages=Math.ceil(items.length/size);
  offset=Math.max(0,Math.min(page,pages-1));
  byId('rows').replaceChildren();byId('empty').hidden=!!items.length;
  for(const [key,zh,en] of items.slice(offset*size,offset*size+size)){
    const row=document.createElement('tr');
    for(const [i,v] of [zh,en,key].entries()){
      const cell=document.createElement('td');write(cell,v,words);
      if(i===2)cell.className='key';else if(i===1)cell.lang='en';
      if(i===0&&key.startsWith('P2_')){
        const pos=scenes.findIndex(s=>s[3]===key);
        if(pos!==-1){
          const btn=document.createElement('button');btn.className='route';btn.type='button';
          btn.title='打开对应的中英文画面';btn.append(...Array.from(cell.childNodes));cell.append(btn);
          btn.onclick=()=>{show(pos);toggle(false);byId('shots').focus();window.scrollTo(0,0)};
        }
      }
      row.append(cell);
    }
    byId('rows').append(row);
  }
  byId('result').textContent=fmt(items.length)+' 条匹配';
  byId('page').textContent=(pages?offset+1:0)+' / '+pages;
  byId('prevpage').disabled=offset===0;byId('nextpage').disabled=offset+1>=pages;
}
function toggle(terms){
  byId('terms').setAttribute('aria-pressed',String(terms));
  byId('shots').setAttribute('aria-pressed',String(!terms));
  byId('lex').hidden=!terms;byId('panels').hidden=terms;if(terms)filter(offset);
}
function jump(word){
  byId('type').value='all';byId('q').value=word;offset=0;toggle(true);byId('q').focus();byId('q').select();
}
byId('shots').onclick=()=>toggle(false);byId('terms').onclick=()=>toggle(true);
byId('scene').onchange=e=>show(Number(e.target.value));
byId('prev').onclick=()=>show(current-1);byId('next').onclick=()=>show(current+1);
byId('q').oninput=()=>filter(0);byId('type').onchange=()=>filter(0);
byId('prevpage').onclick=()=>filter(offset-1);byId('nextpage').onclick=()=>filter(offset+1);
byId('clear').onclick=()=>jump('');
const topic={
  cn_set_display:'语言','home-stock':'回退',WLAN_SET:'WLAN',TIME_SET:'时间',GPS:'GPS',SD_CARD:'SD',MY_STATION:'呼号',
  PICTURE:'图片',app_PROP:'传播',wx:'天气',hf:'HF',vu:'WSPR',FT8:'FT8',APRS:'APRS',DV_MODE:'DV',DV_MODES:'DV',
  VOICE_MODES:'语音',RECORD:'录音',app_MORSE:'莫尔斯',all8ask:'删除',
  'picker-start':'SSTV_MODE_', 'mode-list':'SSTV_MODE_', 'picker-p7':'SSTV_TX_NEED_TOT'
};
byId('searchPage').onclick=()=>{
  const [theme,name,caption,key]=scenes[current];
  if(key.startsWith('P2_')){jump(key);return}
  if(theme==='独立应用'||theme==='应用操作'){
    const extra={'CWSKIM-key':'ENTRY_', 'CWSKIM-qso':'QSO_', 'CWSKIM-stn':'STN_'};
    jump(extra[key]||'KIT_'+key.split('-')[0]+'_');return;
  }
  jump(topic[key]||({相册:'SSTV',卫星:'SAT_'})[theme]||key.split('_').pop());
};
document.addEventListener('keydown',e=>{
  if(e.ctrlKey||e.altKey||e.metaKey||e.isComposing)return;
  if(e.key==='Escape'){toggle(false);byId('shots').focus();return}
  if(['INPUT','SELECT'].includes(e.target.tagName))return;
  if(e.key==='/'){e.preventDefault();toggle(true);byId('q').focus();byId('q').select();return}
  const d=e.key==='ArrowRight'?1:e.key==='ArrowLeft'?-1:0;
  if(d){e.preventDefault();if(byId('lex').hidden)show(current+d);else filter(offset+d)}
});
const start=scenes.findIndex(s=>s[3]===location.hash.slice(1));show(start<0?0:start);
</script>
</body></html>
'''


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--p2", type=Path, help="test_fusion_p2.py bilingual captures")
    parser.add_argument("--ui", type=Path, required=True, help="test_fusion_ui.py output")
    parser.add_argument("--pages", type=Path, required=True, help="test_fusion_bilingual.py output")
    parser.add_argument("--sat", type=Path, required=True, help="test_fusion_sat.py output")
    parser.add_argument("--arm", type=Path, help="standalone app display captures, zh/ and en/")
    parser.add_argument("--out", type=Path, required=True)
    build(parser.parse_args())
