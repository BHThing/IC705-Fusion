#!/usr/bin/env python3
"""Build a self-contained, bilingual radio screen viewer. Use the actual PNG
captures of test_fusion_p21.py and test_fusion_p2.py, with no network calls."""
import argparse
import base64
import json
import struct
import zlib
from pathlib import Path
from PIL import Image

GROUPS = [
    ('关机补电', '只在看护下测试，日常充电请用原厂系统。', [
        ('extension','从扩展菜单进入','仅用健康原装电池，先断开 USB、DC，保持接收。打开 MENU → 扩展，点右上角「关机充电」。'),
        ('charge','读数和限制','核对设置 → 电池 → 开机充电。仅限 10 至 40 °C，保持全程看护。按钮不可用时先按提示处理。'),
        ('armed','本次启用','点「本次启用」，停留在本页，30 秒内长按实体 POWER，松开等关机。退出此页或倒计时结束会撤销。'),
        ('expired','等待与结束','正常关机后 2 分钟内接入 13.8 V 稳压 DC。首次只观察几秒，短按 POWER 停止，再断开 DC。若约 10 秒仍无橙灯，请拔下 DC 并改用原厂。图中为授权超时后重新待选。'),
        ('both','检测到 USB','即使 DC 电压正常，同时连接 USB 也不启动试验。电脑不能代替关机后的实机测量。'),
        ('high','电池电压偏高','高电量不做补电试验。正常试验的目标电流为 64 mA，最长 30 分钟，橙灯熄灭不表示已充满。'),
        ('low','电池电压偏低','不做过放恢复。不要为测试故意把电池放空，请用原厂模式或原厂充电器。'),
        ('lost','未取得有效读数','不使用旧读数启动补电。异常发热、异味或异常灯态时立即断开 DC 并停止测试。'),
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
        ('write-error','写卡失败','写入失败时保留旧位置。正常关机后检查 SD 卡，请勿带电拔卡。'),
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
        ('@boot','启动选择','断开外接电源和 USB，装好已验证的卡，仅用电池轻按 POWER。选择 Fusion P2.1。'),
        ('@stock','切换原厂','结束补电，断开外部供电。启动选择页点原厂并确认关机，再用电池按住 POWER 至少 0.5 秒后松开。'),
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
<title>IC-705 · Fusion P2.1 界面与操作</title><style>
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
</style></head>
<body><main><header><div><b>IC-705　/　FUSION P2.1</b><h1>电台界面与操作</h1><p class="small">480 × 272 模拟器原始画面　·　离线浏览</p></div><div class="choice" aria-label="屏幕语言"><button id="zh">中文</button><button id="en">English</button></div></header>
<nav aria-label="功能"></nav><p id="tip"></p><div class="grid"><section><figure><img id="shot" width="480" height="272" alt=""></figure>
<article aria-live="polite"><div class="row"><span id="count"></span><div class="choice"><button id="prev" aria-label="前一页">←</button><button id="next" aria-label="下一页">→</button></div></div><h2 id="name"></h2><p id="detail"></p></article></section><aside aria-label="选择画面"></aside></div>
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
make(find("nav"),groups.map(g=>g[0]),change);change(0)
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
                with Image.open(p) as im:
                    assert im.size==(480,272) and im.format=='PNG'
                    im.verify()
                imgs[name].append("data:image/png;base64,"+base64.b64encode(pack_png(p.read_bytes())).decode('ascii'))
    page=PAGE.replace('__GROUPS__',json.dumps(GROUPS,ensure_ascii=False)).replace('__IMGS__',json.dumps(imgs))
    a.out.write_text(page,encoding='utf-8')
    print('Gallery:',len(imgs)*2,'distinct screen entries,',a.out.stat().st_size,'bytes')

if __name__=='__main__':
    main()
