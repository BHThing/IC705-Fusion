"""Create the optional offline user guide, with local integration captures.
Usage: python3 scripts/guide.py PATH_TO_TEST_ARTIFACTS Guide.zh-CN.html
Requires Pandoc with GFM support. Nothing is fetched over the network.
"""
from pathlib import Path
import base64, re, subprocess, sys
root=Path(__file__).resolve().parents[1]
src=Path(sys.argv[1])
output=Path(sys.argv[2])
def data(path):
    raw=path.read_bytes()
    if path.suffix=='.png': assert raw[:8]==b'\x89PNG\r\n\x1a\n'
    return 'data:image/'+('png' if path.suffix=='.png' else 'svg+xml')+';base64,'+base64.b64encode(raw).decode('ascii')

body=subprocess.check_output(['pandoc','-f','gfm','-t','html5','--wrap=none',str(root/'README.zh-CN.md')]).decode('utf-8')
body=body[body.index('<h2'):]
parts=re.split(r'<h2 id="[^"]+">',body)
titles=['数字模式补件','安装与恢复','连接与首测','自动检查范围','异常与报告','工作副本','官方资料']
assert len(parts)==len(titles)+1
toc=''.join(f'<a href="#p{i}"><span>0{i}</span>{name}</a>' for i,name in enumerate(titles,1))
article=''
for i,p in enumerate(parts[1:],1):
    title,rest=p.split('</h2>',1)
    article+=f'<section id="p{i}"><div class="over">0{i}　/　0{len(titles)}</div><h2>{title}</h2>{rest}<a class="back" href="#top">回到顶部 ↑</a></section>'
article=article.replace('<table>', '<div class="scroll"><table>').replace('</table>', '</table></div>')
article=article.replace('href="https://','rel="noreferrer noopener" target="_blank" href="https://')
shots=[
 ('aprs-popup','来信弹窗','选择「来信弹窗」。按 EXIT 暂时收起，点 VFO 上方的「▶ 未读」重新打开，再点回复。示例在电脑内运行，不会发射。'),
 ('apps-home','首页提示','首页会显示缺件数量和目标盘符，可直接补齐，也可查看详情。图为隔离的模拟卡。'),
 ('apps-two','数字模式补件','插入演练卡后，已核对 6 个系统文件和 40 个应用。查看缺失清单并点击「一键补齐 2 个应用」。'),
 ('apps-ok','补件结果','新增 ACARS 和 RTTY 后，48 项文件全部通过回读。可导出本次补件记录。'),
 ('aprs-links','APRS 与地图','使用指南内可打开独立预览与制图工具，两个入口均不连接电台。'),
 ('aprs-tool','按键预览','从模拟的 FM 主屏按 QUICK 进入 iGate。只使用页面提供的演示验证码。'),
 ('map-tool','离线制图','用本地数据生成并回读校验 O7M。示例道路不代表实际地理位置。'),
 ('prepare','首次检查','演练中选择一张备用卡。真实环境先在电台保存设置，并单独备份整张卡。'),
 ('provision','安装 Fusion','只在同一台电台已验证兼容 SD 冷启动时选择制卡。原厂 1.40 不能直接启动 P2.6。'),
 ('restore','恢复原厂','图中为模拟恢复文件。实际原厂 DAT 需自行从对应地区的 Icom 官网取得，最终在机身确认。'),
 ('monitor','监测','模拟电台接收状态。实机数值来自目标 CI-V 口。'),
 ('settings','设置','从只读自检进入原厂设置快照，检查 USB 键控和调制源。'),
 ('validation','用例','演练中注入丢包和无效数据，观察自动用例结果。'),
 ('incident','异常','展开异常可查看首次触发前后采样、可用帧与复测建议。'),
 ('comparison','对比','演练报告显示两轮均可读取的设置、差异项和新增异常。'),
 ('screens','屏幕','选择静态区域。示例中模拟更改了 78 × 52 个像素。'),
 ('editor','编辑','导入随附 Fusion P2.6，修改副本的标题和 SSTV 应用版本。'),
 ('card','写卡','演练仅操作临时目录。实机必须核对盘符和卡片身份。')
]
radio=buttons=panes=active=''
for i,(file,tab,caption) in enumerate(shots):
    checked=' checked' if i==0 else ''
    radio+=f'<input type="radio" name="shot" aria-label="{tab}" id="s{i}"{checked}>'
    buttons+=f'<label for="s{i}">{tab}</label>'
    panes+=f'<figure id="f{i}"><img width="1366" src="{data(src/(file+".png"))}" alt="{caption}"><figcaption>{caption}</figcaption></figure>'
    active+=f'#s{i}:checked~#f{i}{{display:block}} #s{i}:checked~div label[for="s{i}"]{{color:#fff;background:#056c66}} #s{i}:focus-visible~div label[for="s{i}"]{{outline:3px solid #e19a18}}\n'
icon=data(root/'web/station.svg')
page="""<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'; base-uri 'none'">
<title>IC-705 Station Desk │ 使用指南</title>
<link rel="icon" href="ICON_DATA">
<style>
*{box-sizing:border-box}html{scroll-behavior:smooth;scroll-padding-top:18px}
body{margin:0;color:#173044;background:#f2f6f8;font:15px/1.82 "Microsoft YaHei UI", "Microsoft YaHei","Noto Sans CJK SC",sans-serif}
.frame{display:grid;grid-template-columns:212px minmax(0,1fr);max-width:1230px;padding:0 40px;gap:40px;margin:auto}
aside{padding:42px 0;align-self:start;position:sticky;top:0}
main{min-width:0;padding:36px 0 64px}a{color:#056865;text-underline-offset:4px;text-decoration-thickness:1px}a:hover{color:#052e51}
.brand{display:flex;align-items:center;gap:12px;margin:6px 6px 34px;font-weight:750;font-size:19px;line-height:1.45}
.brand small,aside p{display:block;color:#546a7c;font-size:12px;font-weight:500;line-height:1.6}aside p{margin:15px}
nav a,.back{display:block;padding:9px 14px;text-decoration:none;color:#284a5d;font-weight:600;font-size:14px;border-radius:8px}nav a:hover,.back:hover{background:#e2ecef;color:#006e65}
nav span{font:12px Consolas,monospace;color:#637a8a;margin-right:13px}.back{display:inline-block;margin:12px 0 0;padding:5px 0;color:#007569}
header{background:#122c40;color:#eff8ff;padding:31px 40px;border-radius:17px}
.over{font:600 12px/1.6 "Segoe UI",sans-serif;color:#08776c;letter-spacing:1.6px}
header .over{color:#79e0c3}h1{font-size:clamp(23px,3vw,34px);line-height:1.4;margin:11px 0} header p{color:#cbdae7;max-width:670px;margin:0}
header a{display:inline-block;margin-top:18px;color:#0c3535;background:#9de8d3;border-radius:8px;padding:7px 17px;font-weight:700;text-decoration:none}
section,.preview{background:white;border:1px solid #d5e0e7;border-radius:16px;margin-top:25px;padding:30px 38px;overflow-wrap:anywhere}
h2,h3{line-height:1.4;margin:8px 0 18px;font-size:24px;color:#122c40}h3{font-size:18px;margin:30px 0 14px}li{margin:11px 0}ol,ul{padding-left:24px}li::marker{font-weight:bold;color:#07746c}
pre,code{font:0.92em/1.6 Consolas,"Microsoft YaHei",monospace;background:#eff4f7;color:#164763;padding:.15em .24em;border-radius:4px}strong{color:#03675d}
#p1>p:first-of-type,#p2>p:first-of-type{background:#edf8f6;padding:14px 18px;border-left:3px solid #1b8678;border-radius:6px}
table{width:100%;border-collapse:collapse;font-size:14px;min-width:555px}th,td{border-bottom:1px solid #dfe7ed;text-align:left;vertical-align:top;padding:10px 12px}th{background:#edf3f7}td:first-child{width:23%;font-weight:650}td:nth-child(2){width:34%}.scroll{overflow:auto}
.preview{padding:18px 22px 10px}.preview input{width:1px;height:1px;opacity:0;position:absolute}.tabs{display:flex;gap:3px;align-items:center;flex-wrap:wrap;margin:0 0 14px}.tabs b{font-size:13px;margin:3px 12px 3px 2px;color:#627280}.tabs label{cursor:pointer;padding:5px 13px;border-radius:7px;font-size:14px;font-weight:600}.tabs label:hover{background:#e9f2f4}
figure{margin:0;display:none}figure img{display:block;width:100%;height:auto;border-radius:8px;border:1px solid #dae4ed}figcaption{font-size:13px;color:#415f75;padding:10px 1px}
footer{padding-top:22px;text-align:center;color:#55718a;font-size:13px}
ACTIVE_RULES
@media(max-width:980px){.frame{display:block;padding:0 18px}aside{padding:22px 0 4px;position:static}.brand{margin:0 0 12px}.brand img{width:35px}nav{display:flex;flex-wrap:wrap}nav a{font-size:13px;padding:5px 9px}nav a span,aside p{display:none}main{padding-top:16px}section,header{padding:23px}.preview{padding:12px}.tabs label{padding:5px 11px}}
@media(max-width:560px){body{font-size:14px}.frame{padding:0 10px}section{padding:18px 16px}h2{font-size:20px}.tabs b{width:100%}header{padding:22px}.preview,section{margin-top:15px}.tabs label{padding:4px 9px}li{margin:9px 0}}
@media(prefers-reduced-motion:reduce){html{scroll-behavior:auto}}
@media print{body{background:white;font-size:10pt}.frame{display:block;padding:0}aside,.back,.tabs,header a{display:none}main{padding:0}section,header,.preview{margin:0;border:0;padding:12px 0;color:black;background:white}header p{color:black}figure{max-width:640px}h2,h3{break-after:avoid}li,tr,figure{break-inside:avoid}table{font-size:9pt;min-width:0}.scroll{overflow:visible}}
</style></head>
<body id="top">
<div class="frame"><aside><div class="brand"><img width="42" src="ICON_DATA" alt=""><div>Station Desk<small>IC-705　/　使用指南</small></div></div>
<nav><a href="#top"><span>00</span>界面预览</a>TABLE_OF_CONTENTS</nav>
<p>Windows 10 / 11 x64<br>桌面软件 1.2.7<br>中文离线指南</p></aside>
<main><header><div class="over">IC-705　/　STATION DESK　1.2.7</div>
<h1>IC-705 升级、APRS 与实机验证</h1>
<p>先在「使用指南 → APRS 与离线地图」试用来信弹窗、主页小箭头、回执重发和双向网关。旧卡请走「安装与恢复 → 安装 Fusion」。已有 Fusion P2.6 卡，插入读卡器后即可核对 42 个应用和 6 个系统文件。点击补齐缺少的应用，查看回读结果并导出记录。旧版卡的完整升级、原厂恢复和电台测试请查看下方对应章节。</p>
<a href="#p2">查看升级和 APRS 操作　↓</a></header>
<div class="preview">RADIOS<div class="tabs"><b>演练界面</b>BUTTONS</div>PANES</div>
ARTICLE<footer>IC-705 Station Desk　·　独立开发的验证工具　·　实际升级请遵循 Icom 说明</footer>
</main></div></body></html>"""
for a,b in [('ICON_DATA',icon),('ACTIVE_RULES',active),('TABLE_OF_CONTENTS',toc),('RADIOS',radio),('BUTTONS',buttons),('PANES',panes),('ARTICLE',article)]:
    page=page.replace(a,b)
output.write_text(page,encoding='utf-8')
print("Generated offline guide:",len(shots),"screens,",len(titles),"sections")

