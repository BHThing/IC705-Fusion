#!/usr/bin/env python3
"""Build a self-contained, bilingual radio screen viewer. Use the actual PNG
captures of the P2.4 host and ARM suites, with no network calls."""
import argparse
import base64
import json
import struct
import zlib
from pathlib import Path
from PIL import Image

GROUPS = [
    ('网络校时','点首页顶部时钟，或从 MENU → SET → 时间设置进入。这里用 ARM 回放和本地授时测试包演示，日期和往返时间是测试值。',[
        ('%time-ntp','自动获取网络时间','首次使用默认打开 NTP 自动。成功连网后查询，通常每小时更新，FT8、FT4 或卫星使用网络时间时约每 15 分钟更新。查看上次校时的 UTC 时间与往返毫秒数。'),
        ('%time-wlan','先连 WLAN','点右上角 Wi-Fi 或联网，扫描并连接可信的无线网络。未连接时等待，不会自行选择陌生热点。'),
        ('%time-server','选择服务器','默认为 ntp.nict.jp，也可指定可信的域名或局域网 IPv4 地址。使用 UDP 123，无需填写协议、路径和端口。'),
        ('%time-zone','设置本地时差','设置 UTC 偏移，步进 5 分钟。图中为测试值。北京时间选 UTC+08:00，日本时间选 UTC+09:00。'),
        ('%time-gps','GPS 与网络同时开启','使用有效的 GPS 时间。GPS 失效后，可使用近期有效且与 GPS 一致的网络样本。'),
        ('%time-manual','按本地日期和时间输入','转 MAIN 或 MULTI 修改，按 MULTI 换项。保存会关闭 GPS 和 NTP 两种自动校时，可在时间页重新打开。'),
        ('%time-offline','没有可用网络','离线时不会刷新成功时间。点立即校时可单次查询，先确认已连接 WLAN。'),
        ('%time-retry','查询失败后再试','自动模式遇到一般网络错误时，依次等 1、5、15、60 分钟重试。连续超时请确认路由器和网络允许 UDP 123。'),
        ('%time-deny','服务器拒绝请求','不再自动重试该服务器。核对地址，改用可信的其他时间源。'),
        ('!sat-ntp','网络校时后跟踪','有有效星历、下行频率表和精确位置时，近期合格网络时间可用于接收跟踪。手动时间只供预览。'),
    ]),
    ('主页与仪表','按当前工作方式区分短按、长按和旋转。首页与日版说明书的逐项对应及尚未恢复的部分见操作对照表。',[
        ('%home-jp','日版测试场景','画面来自软件测试。频率和模式请以自己实机为准。点击 MHz 位选波段、kHz 位切换 TS，长按 Hz 位切换精调。'),
        ('%home-vm','VFO 与存储操作','点右侧 VFO 或存储标记。点 A/B 切换，长按复制。选择 MEMO 后用 MULTI 选信道。'),
        ('%home-call1','调用 C1','在 144 或 430 MHz 波段按 CALL 调出呼叫信道，再按可返回。'),
        ('%home-call2','C2 数字呼叫','呼叫状态下转 MULTI 选择 C1、C2 及相应波段。操作前保持发射关闭。'),
        ('%home-mw','存储写入确认','长按 MW 后选目标。先核对将被覆盖的内容再确认，EXIT 可退出。'),
        ('%home-select','选择扫描标记','选择存储信道后点 SELECT 轮换标记。长按可设置选择扫描条件。'),
        ('%home-mpad','临时记忆','长按 MPAD 保存，短按依次调出。临时记录与常规存储信道分开。'),
        ('%home-locked','主旋钮锁定','长按 SPEECH 切换主旋钮锁。短按在模拟接收条件允许时播报频率和模式。'),
        ('%home-quick','快捷菜单','通过 QUICK 查找接收回放、保存回放、仪表切换和 GPS 信息。'),
        ('%home-meter-options','仪表轮换范围','选要显示的项目。首页短点表头，按所选范围轮换发射仪表。'),
        ('%home-dashboard','主频率与多项仪表','长按表头或通过 MENU 打开仪表。无有效测量时显示短横线。点仪表返回。'),
    ]),
    ('滚轮调频差','先选 VFO 与 FM，关闭 SPLIT 和发射微调。以下只看预览，保持发射关闭。',[
        ('~func','打开 FUNCTION 第 2 页','按电台实体 FUNCTION，点底部的 2。第二页左上角为 DUP。'),
        ('~minus','短点 DUP 选择方向','OFF → DUP− → DUP+ → OFF。DUP− 让发射频率比接收低。短点立即选择方向，OFF 时编辑数值仍然同频。'),
        ('~offset','进入 OFFSET','长按 DUP 约 1 秒，或点频差和 TX 所在的一行。也可以直接转 MULTI，转动的第一格就生效。'),
        ('^arm-offset','每格 100 Hz','ARM 程序回放。示例接收 439.540 000 MHz，频差由 5.0000 调至 5.0001 MHz，预计 TX 降至 434.539 900 MHz。'),
        ('^arm-offset1k','更换步进与旋钮','ARM 程序回放。按 MULTI 换成 1 kHz，再逆转主旋钮三格。下划线指示调节位，旋钮只改变草稿。'),
        ('~digits','也可点选数位或输入','点数值上的某一位选步进。CE 清空输入，DEF 使用本波段默认值。键盘按 MHz 输入，最多四位小数。'),
        ('~saved','按 ENT 保存','按 ENT 会保存本波段的频差和所选方向。EXIT 或返回只放弃草稿。'),
        ('^arm-tag','点主屏数值重新编辑','ARM 程序回放。DUP 数值显示在右上角，点它即可打开编辑器。'),
        ('~homeboth','与 RIT 配合','启用微调时，右上角缩写 D− 或 D+ 给 RIT 留空间。RIT 只影响接收，发射微调参与预计 TX 计算。'),
        ('~invalid','检查范围','70 cm 的可输入频差最大 10.0000 MHz。输入超限，按 ENT 也不会写入。红色预计 TX 表示超出本机频段计划。'),
        ('~retuned','电脑改频时保护原值','编辑期间换了频率，旧 TX 预览失效，保存被拒绝。返回并重新进入即可。'),
        ('~memory-locked','先切回 VFO','存储信道与专用信道有各自的设置，先切回接收中的 VFO。'),
    ]),
    ('滤波器','短点 FIL 选档，长按进入面板。BW 开启时用主旋钮调带宽。',[
        ('~fil1','短点循环三档','点主屏左上方 FIL，在 FIL1、FIL2、FIL3 间循环。每种模式保留选档。'),
        ('~filter','长按约 1 秒打开 FILTER','点 FIL 换槽。点 BW 后转主旋钮改变带宽。再次点 BW 或按 EXIT 结束调节。'),
        ('~bw','按主旋钮步进调宽度','例图 USB 的 FIL3 从 1.8 调到 2.1 kHz。星号表示自定义。按住 DEF 约 1 秒恢复本档默认宽度。'),
        ('^arm-pbt-home','在主页转 TWIN PBT','短按选择 PBT1 或 PBT2。旋转时浮窗显示所选边沿和实际 BW、SFT，停转后自动收起。'),
        ('^arm-pbt-shift','切换通带边沿','两路移动方向和距离共同决定通带。长按 TWIN PBT 约 1 秒清除两侧偏移，松手不再切换。'),
        ('^arm-twin','调节双 PBT','ARM 程序回放。短按 TWIN PBT 选择第 1 或第 2 路，转动移动边沿。2.7 kHz 滤波器两路分别 +150 和 −100 Hz，交集为 2.45 kHz。'),
        ('~sft','整体平移','两侧同向同量，宽度不变。长按 TWIN PBT 约 1 秒，两路一起回零。'),
        ('~def','选择 SHARP 或 SOFT','SSB 和 CW 可调形状，点 SHARP 或 SOFT 切换。长按 DEF 不会误改已选形状。'),
        ('~bpf','窄带 BPF','SSB、CW 或 RTTY 模式在标称带宽不超过 500 Hz 时显示 BPF。'),
        ('~am-pbt','AM 双 PBT','AM 每步 200 Hz。例图两路为 +400 与 −200 Hz，实际带宽 5.4 kHz，平移 +100 Hz。'),
        ('~cw','CW','可调范围为 50–3600 Hz。窄档每步 50 Hz，超过 500 Hz 每步 100 Hz。'),
        ('~cwr','CW-R 接收','随卡 DSP 支持反向 CW 接收，此模式限制发射。'),
        ('~rtty','RTTY','RTTY 与 RTTY-R 的可调范围为 50–2700 Hz。'),
        ('~fixed-fm','FM 固定宽度','选择 15、10、7 kHz。BW、形状和双 PBT 不可调。'),
        ('~fixed-dstar','D-STAR 固定宽度','使用随附 DSP 时有 15、10、7 kHz 三档。模拟画面不能证明空中解码效果。'),
    ]),
    ('MULTI','认右上角标记。退出菜单、微调、频谱调节与固定项目后，回到 kHz 调谐。',[
        ('~khz','在 VFO 调频','右上角 kHz 表示每格 1 kHz。保留比 1 kHz 更低的频率位。'),
        ('~vfotune','与主旋钮的步长分开','示例由 7.07240 MHz 顺转一格，再逆转三格，到 7.07040 MHz。'),
        ('~mem','转动选频道','存储模式显示 M-CH，转动跳过空频道。回 VFO 恢复原频率。'),
        ('~rit','接收微调','短按 RIT/ΔTX 后转 MULTI。按住 MULTI 约 1 秒清零，功能保持开启。'),
        ('~dtx','发射微调','长按 RIT/ΔTX 开关 ΔTX。检查显示即可，不必发射。'),
        ('~column','快捷调节栏','按一下 MULTI，先点选项目再转动。可以长按支持的项目，把它固定给 MULTI。'),
        ('~bound','解除固定功能','点右上角的 MIC G 等标记，或按住 MULTI 约 1 秒解除绑定。'),
    ]),
    ('接收调整','通过 FUNCTION 选择当前模式支持的功能。信号、历史呼号和电平都来自测试输入。',[
        ('%control-function','第一组功能','选择 P.AMP/ATT、AGC、NOTCH、NB 或 NR。第二组由底部 2 进入。'),
        ('%control-agc','AGC 时间常数','短点 AGC 选择快、中、慢。长按打开各档时间常数，转 MAIN 调整，长按 DEF 恢复默认。'),
        ('%control-nb','脉冲抑制','长按 NB，选中电平、深度或宽度再转 MULTI。'),
        ('%control-nr','降噪','长按 NR 后转 MULTI 调整降噪级别。'),
        ('%control-notch','手动陷波','支持 MN 的模式可以选择中心频率和宽度。自动陷波 AN 与手动陷波的可用性随模式而变。'),
        ('%rx-cw','CW 自动对准','在 CW 接收中，短按 AUTO TUNE。检测到稳定单音才更改频率。可按 EXIT 取消。'),
        ('%rx-cwr','反向 CW','CW-R 接收时使用反向频率修正，测试不需要发射。'),
        ('%rx-data','数据模式','在模式页点 DATA。SSB-D、AM-D、FM-D 分别保留滤波器设置，音频接口需单独配置。'),
        ('!quarter','四分之一速度','在适用模式下关闭 TS 再选 1/4，便于主旋钮微调。'),
        ('%rx-dsql','D-STAR 数字静噪','FUNCTION 中短点 D.SQL 切换关闭、呼号静噪和数字码静噪。'),
        ('%rx-code','选择 CSQL 数字码','长按 D.SQL 打开 00 至 99 数字码选择。可以旋转或点加减，长按 DEF 恢复 00。'),
        ('%rx-cs','D-STAR 回叫对象','在 D-STAR 下按 RX→CS，选择接收历史中的对象。确认会写入目标呼号，退出不会自动发射。'),
        ('%control-ovf','输入过载','有过载报告时显示 OVF。核对接收信号强度、前置放大和衰减设置。'),
    ]),
    ('频谱','按 M.SCOPE 控制显示面积。图中频谱为模拟信号，固定量程的边界以 kHz 输入。',[
        ('!scope-mini','迷你频谱','短按 M.SCOPE 可在迷你频谱和隐藏之间切换。'),
        ('!scope-full','展开频谱','长按 M.SCOPE 打开完整视图。SPAN 轮换范围，HOLD 暂停，CENT/FIX 在中心和固定之间切换。'),
        ('%control-scope','第二排按键','用左下角页码切换。可以设置参考电平、速度和标记。'),
        ('%control-ref','参考电平','打开 REF，用 MAIN 或 MULTI 调整，步进 0.5 dB。长按 DEF 复位。'),
        ('%scope-scroll-c','中心滚动','中心模式下长按 CENT/FIX 进入滚动。仍可改 SPAN。'),
        ('%scope-scroll-f','固定滚动','固定模式下长按 CENT/FIX 进入滚动。点 EDGE 轮换四组边界。'),
        ('%scope-editor','编辑上下边界','长按 EDGE，选择槽位和上下限。可转 MAIN 或 MULTI，按 MULTI 切换 1、10、100 kHz。'),
        ('%scope-invalid','拒绝无效范围','核对上下界顺序、频段和跨度。长按 DEF 恢复草稿，按 ENT 保存，EXIT 取消。'),
        ('%scope-far','超出硬件可用范围','远离当前接收频率时不能把旧频谱当成当前读数。请先返回有效范围。'),
    ]),
    ('关机充电','两种顺序都自动尝试。先用原厂验证供电。接线前关闭外部电源，接好后再打开。真实电流、亮灯和满充停充待验证。',[
        ('extension','查看 DC 检测','MENU → 扩展 → 关机充电。仅作开机检查，不必每次进入或启用。'),
        ('charge','只用电池正常关机','先拔掉 USB、DC，正常长按 POWER 关机并松开。等待完全关机后，随时可接入符合手册要求的直流电源，没有两分钟限制。'),
        ('supply','识别 DC 插孔','开机时已接 DC，正常关机并松开 POWER，保持 DC 接通。程序自动尝试一次芯片复位以交接充电，可能短暂停充。'),
        ('both','断开 USB 后再测','关机后的橙灯、电流和停充需实机验证。电脑无法通过断开的 USB 继续监测。'),
        ('high','充满与熄灯','由原厂充电程序接管是设计目标。灯灭还可能是温度或供电异常。需对照电池电量和外部供电读数。'),
        ('low','电池与温度','使用健康、未满电的原装电池，环境 10–40 °C。图中为模拟电压，不要故意放空电池。'),
        ('lost','未取得有效读数','首次全程看护，出现告警、异常发热、异味或异常灯态时立即断开 DC，使用已验证可充电的原厂模式。'),
    ]),
    ('固定坐标','地点可切回实时 GPS，真实定位和时钟仍独立工作。',[
        ('gps','打开 GPS 面板','MENU → 第 2 页 → GPS。点底部「位置」进入坐标设置。'),
        ('position','选择坐标来源','可以保留一个固定点。选择「保存当前位置」获取这一次有效定位，或选择手动输入。'),
        ('freeze','保存当前位置','确认方向、数值和网格。移动电台不会改变这一次待确认的采样。'),
        ('fixed','保存并使用','显示已保存到 SD 卡后，固定位置生效。真实 GPS 行仍显示传感器数据。'),
        ('live','切回实时 GPS','固定点不会随模式切换丢失。需要时点「固定位置」即可重新使用。'),
        ('manual','手动输入经纬度','依次选择纬度、经度。数字采用十进制度，最多 6 位小数。方向使用北 N、南 S、东 E、西 W。'),
        ('entered','选择方向','点过输入框后的第一个数字会替换现有值。可退格，也可以只清空当前输入框。'),
        ('review','核对再保存','核对两行数据与方向，确认后覆盖之前保存的点。示例为模拟坐标。'),
        ('manual-saved','无 GPS 也可定位','手动坐标不伪造 GPS 数据或 UTC。天气、传播、地图和卫星可使用保存的位置。'),
        ('bad-lat','越界提示','纬度为 0 至 90，经度为 0 至 180。方向不需要输入正负号。'),
        ('write-error','写卡失败','写入失败时保留旧位置。正常关机后检查 SD 卡，请勿在电台开机时拔卡。'),
        ('clear-confirm','清除已保存的坐标','清除需要第二次确认。若只希望停用固定位置，切成实时 GPS 即可。'),
    ]),
    ('菜单和工具','常用三页由主程序打开，按 EXIT 逐级返回。',[
        ('extension','保持原菜单','天气/传播、卫星和地图在主程序中直接打开。独立应用仍有加载和程序切换时间。'),
        ('weather','天气概览','本页使用测试天气缓存，非实时数据。上方切换 HF 与 V/U。'),
        ('wx-fixed','使用固定位置','网格下方有固定位置标记。位置改变后不能把原地点的天气当成当前结果。'),
        ('hf-fixed','HF 传播','核对更新时间、来源以及各频段颜色。无数据时不当作传播差。'),
        ('vu-fixed','V/U 传播','显示参考观测与资料状态。联网数据不能替代当地实际收听。'),
        ('passes','卫星过境','需准确 UTC 和有效的 TLE 文件。此处用历史资料回放。'),
        ('track','下行跟踪','目标接收频率随多普勒变化，离开页面会停止跟踪。此功能不发射。'),
        ('map-fixed','离线地图','示例为测试海域数据。需自行放入适用的 O7M 地图文件，可拖动、缩放、居中。'),
        ('after-map','退出后返回菜单','菜单语言与进入前一致，不需要返回主屏后重开。'),
        ('return-4450-initial','独立应用返回中','对于需要切换程序的应用，显示返回画面，同时等待读卡。'),
        ('return-4450-grid','慢卡的菜单','这里模拟了 4.45 秒加载延迟。内置菜单文字可先显示，资源就绪后刷新。'),
        ('restored-app-grid','应用安装状态刷新','卡片资源读取完成，应用状态更新为已安装。'),
    ]),
    ('常用操作','仅供查看操作路径，点击本页面不会控制电台。',[
        ('@boot','启动选择','断开外接电源和 USB，装好已验证的卡，仅用电池轻按 POWER。选择 Fusion P2.4。'),
        ('@stock','切换原厂','断开 USB 和 DC。启动选择页点原厂并确认关机，再用电池按住 POWER 至少 0.5 秒后松开。'),
        ('@home','接收主页','首次验证保持发射关闭。频率、呼号及状态均来自测试环境。'),
        ('@meters','多项仪表','MENU 第 1 页 → 仪表。主频率保留，显示多个仪表。'),
        ('@bands','波段寄存器','点频率打开波段寄存器。通用键下方可查看传播，F-INP 用于直接输入。'),
        ('@input','直接输入频率','可在 MHz 和 kHz 之间切换，再确认输入。'),
        ('@mode','选择模式','右上方为 FT8/FT4，DV 可打开数字模式列表。'),
        ('@dv','数字模式','有多种制式的模式会进入下一层选择。入口不代表已经完成所有协议。'),
        ('@picture','图片收发','菜单第 2 页 → 图片。根据当前模式预选传图方式，确认前不发射。'),
        ('@photos','相册','查看或选用测试图片。删除只对无需保留的文件进行。'),
        ('@profiles','SSTV 制式列表','在弹窗中滑动或转 MULTI 选择制式。此图用于说明操作，未验证空中收发。'),
    ])
]

PAGE = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:">
<title>IC-705 · Fusion P2.4 界面与操作</title><style>
*{box-sizing:border-box}body{margin:0;color:#e3edf8;background:#08121e;font:16px/1.6 system-ui,"Microsoft YaHei",sans-serif}main{max-width:1180px;padding:34px 32px 36px;margin:auto}header,.row,.foot,nav,.choice{display:flex;align-items:center;gap:12px}header,.row,.foot{justify-content:space-between}
b,button,h1,h2{font-weight:600}b{color:#5ce8f9;letter-spacing:1.6px;font-size:14px}h1{font-size:clamp(23px,3vw,34px);line-height:1.35;letter-spacing:.02em;margin:8px 0}p{margin:6px 0}button{cursor:pointer;font:inherit;color:#aec6dc;background:#142639;border:1px solid transparent;border-radius:10px;padding:9px 16px}button:hover{color:#ecf6ff;background:#1f364e}button:focus-visible{outline:2px solid #73d6ff;outline-offset:3px}button[aria-pressed=true]{color:#041623;background:#62e1f4}button:disabled{opacity:.42;cursor:default}
.small,.foot{font-size:14px;color:#99b2ca}.choice{gap:4px;padding:4px;border:1px solid #25394c;border-radius:14px}.choice button{padding:5px 13px;font-size:14px}
nav{flex-wrap:wrap;margin:23px 0 16px;border-bottom:1px solid #263c50;padding-bottom:18px}
#tip{color:#ffcb71;margin-bottom:16px;font-size:15px}.grid{display:grid;grid-template-columns:minmax(0,1.92fr) minmax(265px,1fr);gap:24px;align-items:start}
figure{background:#030912;border-radius:18px;padding:13px;border:1px solid #27384a;margin:0}img{width:100%;height:auto;display:block;border-radius:7px;aspect-ratio:480/272;object-fit:contain}
article{padding:18px 4px 0}h2{font-size:22px;margin:2px 0 7px}article p{color:#bdd1e3;min-height:3.3em}article button{padding:7px 14px;min-width:43px}#count{font-variant-numeric:tabular-nums;font-size:14px;color:#5ce8f9}
aside{background:#0e1e2d;border:1px solid #213447;border-radius:16px;padding:8px}aside button{display:flex;align-items:center;text-align:left;width:100%;gap:14px;background:none;border-radius:8px;padding:9px 12px;line-height:1.48}aside span{font-size:13px;letter-spacing:.08em;font-variant-numeric:tabular-nums}aside button[aria-pressed=true]{color:#78ecff;background:#143a4a;box-shadow:inset 3px 0 #53daee}
.foot{border-top:1px solid #263c50;padding-top:18px;margin-top:24px;flex-wrap:wrap}
@media(max-width:750px){main{padding:18px 14px}.grid{grid-template-columns:1fr;gap:13px}header{flex-wrap:wrap}nav{gap:6px;margin-top:17px;padding-bottom:14px}button{font-size:14px;padding:8px 10px}figure{padding:7px}h2{font-size:19px}article p{font-size:15px}aside{display:grid;grid-template-columns:1fr 1fr}aside button{padding:9px;gap:7px}.choice button{padding:4px 9px}#tip{font-size:14px}}
details{border:1px solid #264359;border-radius:12px;background:#0d1e2d;margin-top:18px;padding:12px 16px}
summary{cursor:pointer;color:#79e3f3}summary:focus-visible{outline:2px solid #73d6ff;outline-offset:3px}
#calc{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:10px;padding:8px 0}
#calc label{font-size:13px;color:#a6bfd5}#calc output{display:block;color:#52ebc4;font-size:clamp(16px,2.4vw,25px);font-weight:600;font-variant-numeric:tabular-nums}
#calc label:first-child output{color:#71e6ff}#calc .actions{grid-column:1/-1;display:flex;gap:6px;flex-wrap:wrap}
.actions button{font-size:14px;padding:6px 12px}#dialkeys{outline-offset:4px}#dialkeys:focus-visible{outline:2px solid #73d6ff}
#dialkeys .small{margin:4px 0}#dialkeys output{letter-spacing:.01em}
@media(max-width:540px){#calc{grid-template-columns:1fr}#calc output{font-size:21px}details{padding:10px 12px}main{padding-top:18px}nav{gap:6px}nav button{padding:7px 10px}}
</style></head>
<body><main><header><div><b>IC-705　/　FUSION P2.4</b><h1>电台界面与操作</h1><p class="small">480 × 272 模拟器与 ARM 回放　·　离线浏览</p></div><div class="choice" aria-label="屏幕语言"><button id="zh">中文</button><button id="en">English</button></div></header>
<nav aria-label="功能"></nav><p id="tip"></p><div class="grid"><section><figure><img id="shot" width="480" height="272" alt=""></figure>
<article aria-live="polite"><div class="row"><span id="count"></span><div class="choice"><button id="prev" aria-label="前一页">←</button><button id="next" aria-label="下一页">→</button></div></div><h2 id="name"></h2><p id="detail"></p></article>
<details id="practice"><summary>用鼠标滚轮试调频差</summary>
<div id="dialkeys" tabindex="0" aria-label="频差练习区，上下键或鼠标滚轮调值">
<p class="small">离线练习 · 接收 439.540 000 MHz · ΔTX 关闭 · 不连接电台</p>
<div id="calc" aria-live="polite">
<label>频差 MHz<output id="off"></output></label><label>预计 TX MHz<output id="out"></output></label>
<div class="actions"><button id="minus" aria-label="逆转一格">−</button><button id="plus" aria-label="顺转一格">＋</button><button id="inc"></button><button id="direction"></button><button id="reset">重置</button></div></div>
<p class="small">在此区域滚动，或用 ↑ ↓ 调整。点 MULTI 换步进。这里只演示数值计算，不能用于判断是否允许发射。</p></div></details>
</section><aside aria-label="选择画面"></aside></div>
<div class="foot"><span>模拟画面仅说明操作，不能确认真实电流、充电灯或射频效果。</span><span>可用 ← → 键翻页</span></div></main>
<script>
const groups=__GROUPS__,imgs=__IMGS__,find=s=>document.querySelector(s);let group=0,index=0,lang=0;
function select(e,v){e.setAttribute("aria-pressed",String(v))}
function make(el,items,callback){
 el.replaceChildren();
 items.forEach((s,i)=>{const b=document.createElement('button');b.textContent=s;
 if(el.tagName==='ASIDE'){const n=document.createElement("span");n.textContent=String(i+1).padStart(2,"0");b.prepend(n)}
 b.onclick=()=>callback(i);el.append(b)})
}
function show(){
 const rows=groups[group][2], [id,title,body]=rows[index];
 find('#practice').hidden=groups[group][0]!=="滚轮调频差";
 const name=id.replace(/^[@~^%!]/,'');
 try{history.replaceState(null,'','#'+name+(lang?'-en':''))}catch(e){}
 find('#name').textContent=title;find('#detail').textContent=body;
 find('#shot').src=imgs[id][lang];find('#shot').alt=title+(lang?" English":" 中文");
 find('#count').textContent=String(index+1).padStart(2,'0')+'  /  '+String(rows.length).padStart(2,'0');
 find('#prev').disabled=!index;find('#next').disabled=index===rows.length-1;
 Array.from(find('aside').children).forEach((b,i)=>select(b,i===index));
 select(find('#zh'),!lang);select(find('#en'),!!lang)
}
function change(g){group=g;index=0;find('#tip').textContent=groups[g][1];
 Array.from(find('nav').children).forEach((b,i)=>select(b,i===g));
 make(find('aside'),groups[g][2].map(r=>r[1]),i=>{index=i;show();if(innerWidth<751)find('figure').scrollIntoView({block:"start"})});show()}
find('#zh').onclick=()=>{lang=0;show()};find('#en').onclick=()=>{lang=1;show()};
find('#prev').onclick=()=>{if(index){index--;show()}};
find('#next').onclick=()=>{if(index<groups[group][2].length-1){index++;show()}};
document.addEventListener("keydown",e=>{if(e.metaKey||e.ctrlKey||e.altKey)return;
if(e.key==="ArrowLeft")find('#prev').click();if(e.key==="ArrowRight")find('#next').click()});
const stepNames=['100 Hz','1 kHz','10 kHz','100 kHz','1 MHz'],steps=[1,10,100,1000,10000];
let value=50000,step=0,sign=1;
function calc(){
 const tx=439540000+value*100*[0,-1,1][sign];
 find('#off').value=(value/10000).toFixed(4);
 find('#out').value=(tx/1000000).toFixed(6);
 find('#inc').textContent='MULTI · '+stepNames[step];
 find('#direction').textContent=['OFF','DUP−','DUP+'][sign];
}
function turn(n){value=Math.max(1,Math.min(100000,value+n*steps[step]));calc()}
find('#inc').onclick=()=>{step=(step+1)%5;calc()};
find('#direction').onclick=()=>{sign=(sign+1)%3;calc()};
find('#minus').onclick=()=>turn(-1);find('#plus').onclick=()=>turn(1);
find('#reset').onclick=()=>{value=50000;step=0;sign=1;calc()};
find('#dialkeys').addEventListener('keydown',e=>{if(e.key==='ArrowUp'||e.key==='ArrowDown'){e.preventDefault();turn(e.key==='ArrowUp'?1:-1)}});
find('#dialkeys').addEventListener('wheel',e=>{if(!e.ctrlKey&&!e.metaKey&&e.deltaY){e.preventDefault();turn(e.deltaY<0?1:-1)}},{passive:false});
calc();
make(find("nav"),groups.map(g=>g[0]),change);
function route(){
 const id=location.hash.slice(1).replace(/-en$/,'');
 lang=Number(location.hash.endsWith('-en'));
 for(let g=0;g<groups.length;g++){
  const i=groups[g][2].findIndex(x=>x[0].replace(/^[@~^%!]/,'')===id);
  if(i>=0){change(g);index=i;show();return}
 }
 change(0)
}
window.addEventListener('hashchange',route);route()
</script></body></html>"""

def pack_png(data):
    # The simulator emits uncompressed PNG. Recompress its exact IDAT
    # bytes for a small offline page. Same scanlines, no pixel changes.
    out=data[:8]
    rest=data[8:]
    blocks=[]
    while rest:
        n=struct.unpack('>I',rest[:4])[0]
        if rest[4:8]==b'IDAT':
            blocks.append(rest[8:8+n])
        else:
            if blocks:
                original=zlib.decompress(b''.join(blocks))
                chunk=b'IDAT'+zlib.compress(original,9)
                assert zlib.decompress(chunk[4:])==original
                out+=struct.pack('>I',len(chunk)-4)+chunk+struct.pack('>I',zlib.crc32(chunk))
                blocks=[]
            out+=rest[:12+n]
        rest=rest[12+n:]
    assert not blocks
    return out


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tools',type=Path,required=True)
    parser.add_argument('--main',type=Path,required=True)
    parser.add_argument('--panel',type=Path,required=True)
    parser.add_argument('--arm',type=Path,required=True)
    parser.add_argument('--newarm',type=Path,required=True)
    parser.add_argument('--newpanel',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    a=parser.parse_args()
    imgs={}
    for _,_,rows in GROUPS:
        for name,_,_ in rows:
            if name in imgs:
                continue
            imgs[name]=[]
            for lang in ('zh','en'):
                p=a.main/(('en-' if lang=='en' else '')+name[1:]+'.png') if name.startswith('@') else a.tools/(lang+'-'+name+'.png')
                if name.startswith('~'): p=a.panel/(lang+'-'+name[1:]+'.png')
                if name.startswith('%'): p=a.newarm/(lang+'-'+name[1:]+'.png')
                if name.startswith('!'): p=a.newpanel/(lang+'-'+name[1:]+'.png')
                if name.startswith('^'): p=a.arm/(lang+'-'+name[1:]+'.png')
                with Image.open(p) as im:
                    assert im.size==(480,272) and im.format=='PNG'
                    im.verify()
                imgs[name].append("data:image/png;base64,"+base64.b64encode(pack_png(p.read_bytes())).decode('ascii'))
    page=PAGE.replace('__GROUPS__',json.dumps(GROUPS,ensure_ascii=False)).replace('__IMGS__',json.dumps(imgs))
    a.out.write_text(page,encoding='utf-8')
    print('Gallery:',len(imgs)*2,'distinct screen entries,',a.out.stat().st_size,'bytes')

if __name__=='__main__':
    main()
