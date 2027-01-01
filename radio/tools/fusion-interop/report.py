#!/usr/bin/env python3
"""Build a self-contained, read-only viewer for trusted Fusion P1 test results.

Use the released Album ZIP to inspect the *different* picture sent in the FAT32
test. It is not the image used for PSNR. Requires Python 3.10+ and Pillow.
"""
import argparse
import base64
import csv
import hashlib
from html import escape
import io
from pathlib import Path
import zipfile

from PIL import Image


def records(data):
    return list(csv.DictReader(io.StringIO(data.decode("utf-8-sig"))))


def uri(data, kind):
    return 'data:image/' + kind + ';base64,' + base64.b64encode(data).decode('ascii')


def album_pictures(path):
    pictures = {}
    with zipfile.ZipFile(path) as z:
        prefix, = [name[:-9] for name in z.namelist() if name.endswith('ALBUM.csv')]
        for r in records(z.read(prefix+'ALBUM.csv')):
            original = z.read(prefix+'PHOTO/'+r['使用的测试照片'])
            received = z.read(prefix+'RX/'+r['相册样本'])
            assert hashlib.sha256(received).hexdigest() == r['SHA256']
            # Lossless representation of the RGB565 readback for browsers.
            with Image.open(io.BytesIO(received)) as bmp:
                assert bmp.size == (int(r['相册宽']), int(r['相册高']))
                stream = io.BytesIO()
                rgb = bmp.convert('RGB')
                rgb.save(stream, format='PNG')
                with Image.open(io.BytesIO(stream.getvalue())) as png:
                    assert png.tobytes() == rgb.tobytes()
            key = (r['制式'], r['发送格式'])
            assert key not in pictures
            pictures[key] = (uri(original, 'jpeg'), uri(stream.getvalue(), 'png'), r)
    return pictures


def case_name(r):
    label = r['条件']
    seed = r['噪声种子']
    if label == '带限噪声':
        return '噪声 '+r['音频信噪比_dB']+' dB'+(' · '+str(int(seed[-1])+1) if r['音频信噪比_dB'] == '20' else '')
    if label == '综合':
        return '综合 · '+str(int(seed[-1])+1)
    if label == '调谐偏差':
        return '频偏 '+format(int(r['调谐偏差_Hz']), '+d')+' Hz'
    if label == '采样时钟':
        return '时钟 '+format(int(r['采样偏差_ppm']), '+d')+' ppm'
    return '缺 9 点' if label == '缺失一块' else label


def measure(r):
    if r['整帧'] != '是':
        return 'miss', '失步'
    color = 'good' if r['画质大于25dB'] == '是' else 'mild'
    return color, f"{float(r['图像PSNR_dB']):.2f}"


def peers(m, opt):
    if opt == 'VIS x1':
        return ('默认前导', 'mmsstv-portable 收到 236 / 240 行。发送时点 VIS x1 切换到 VIS x3 可与该移植版互通。')
    if opt == 'B-ICAT':
        a, b = m['OnAir发本收PSNR_dB'], m['本发OnAir收PSNR_dB']
        return ('默认时序', f'OnAir 发给本机 {a} dB，反向 {b} dB，均未过线。与 nSSTV 对测时，发送端点 B-ICAT 切换到 nSSTV。')
    if m['外部对照']:
        app = m['外部对照']
        a, b = m['外发本收PSNR_dB'], m['本发外收PSNR_dB']
    else:
        app = 'OnAir'
        a, b = m['OnAir发本收PSNR_dB'], m['本发OnAir收PSNR_dB']
    assert float(a)>25 and float(b)>25
    return (app, f'外部发给本机 {a} dB，本机发给外部 {b} dB。'+m['对照说明'])


def item(m, opt, channel, images):
    name = m['模式']
    alt = opt in ('VIS x3', 'nSSTV')
    data_name = name + (' '+opt if alt else '')
    rows = [r for r in channel if r['模式'] == data_name]
    assert len(rows) == 15 and all(r['VIS'] == m['VIS'] for r in rows)
    assert rows[0]['条件'] == '原始'
    finished = sum(r['整帧']=='是' for r in rows)
    quality = sum(r['画质大于25dB']=='是' for r in rows)
    width, height = int(m['宽度']), int(m['行数'])
    ms = int(m['时长毫秒含前导']) + (1820 if opt=='VIS x3' else 0)
    secs = (ms+999)//1000
    vis, tot = int(m['VIS']), int(m['最少TOT分钟'])
    peer, note = peers(m, opt)
    photo, thumb, album = images[name, opt]
    assert (int(album['空中原宽']), int(album['空中原高'])) == (width, height)
    cells = []
    for r in rows:
        css, val = measure(r)
        seed = '种子 '+r['噪声种子'] if r['噪声种子'] else ''
        title = ' '.join(x for x in (seed, r['错误'], r['图像PSNR_dB']) if x)
        cells.append(f'<div class="{css}" title="{escape(title)}"><span>{escape(case_name(r))}</span><b>{val}</b></div>')
    side = '' if opt=='默认' else '<em>'+escape(opt)+'</em>'
    kind = 'bw' if 'BW' in name else 'rgb'
    key = f'vis-{vis:03d}'+('-'+opt.replace(' ', '-').lower() if alt else '')
    track = '不同软件' if kind=='bw' and vis in (2,10) else '同一软件'
    if opt in ('B-ICAT', 'VIS x1'):
        track = '见兼容格式'
    badge = 'pass' if track != '见兼容格式' else 'alt'
    search = ' '.join((name, peer, opt, str(vis), f'VIS {vis:03d}', f'{width}x{height}'))
    return f'''<details id="{key}" data-kind="{kind}" data-tot="{tot}" data-vis="{vis}"
 data-ms="{ms}" data-area="{width*height}" data-quality="{quality}" data-query="{escape(search.lower())}">
<summary class="row"><span class="mode">{escape(name)}{side}<small>VIS {vis:03d}　{width}×{height}</small></span>
<span>{secs} 秒<small>TOT ≥ {tot} 分</small></span>
<span class="rate">{finished}/15<small>过线 {quality}/15</small></span>
<span class="{badge} peer">{track}</span></summary>
<section><div class="explain"><b>{escape(peer)}</b>　{escape(note)}</div>
<div class="pics">
<figure><img loading="lazy" src="{photo}" alt="测试上传的彩条 JPEG"><figcaption>上传图 · {escape(album['使用的测试照片'])}</figcaption></figure>
<figure><img loading="lazy" src="{thumb}" alt="{escape(name)} 接收的 BMP 画面"><figcaption>收图册 · {escape(album['相册样本'])}</figcaption></figure>
</div>
<p>卡上读回 {album['相册宽']}×{album['相册高']}，保留原比例。发送帧约 {ms/1000:.3f} 秒。{'需二次确认。' if secs>118 else ''}</p>
<h3>独立测试图 · 图像 PSNR（dB）</h3>
<div class="cells">{''.join(cells)}</div>
</section></details>'''


PAGE = r'''<!doctype html>
<html lang="zh-Hans"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:">
<title>IC-705 Fusion P1 · SSTV 制式对照</title>
<style>
*{box-sizing:border-box}body{margin:0;color:#dcebf7;background:#061221;font:16px/1.6 system-ui,"Noto Sans CJK SC",sans-serif;font-variant-numeric:tabular-nums}
main{width:min(980px,94%);margin:auto;padding-bottom:48px}header{padding:38px 0 16px}
.logo{letter-spacing:.14em;color:#66eadc;font-weight:650;font-size:13px}
h1{font-size:clamp(25px,4vw,36px);line-height:1.28;margin:10px 0}p,h3{margin:10px 0;font-size:15px}
p,small,figcaption,footer{color:#a7c1d5}strong{color:#e5f7ff}small{display:block;font-size:13px;font-weight:400}
form{display:flex;align-items:end;gap:12px;flex-wrap:wrap;padding:16px 0;border-top:1px solid #28435b}
label{display:flex;flex-direction:column;gap:4px;font-size:14px;color:#b9daef;flex:1}
label:first-child{flex:1.65}button,input,select{width:100%;height:44px;background:#102739;color:#e3f3ff;border-radius:7px;min-width:0;padding:0 12px;border:1px solid #31516a;font:inherit;font-size:15px}
button{color:#73efdd;width:auto;cursor:pointer}select{cursor:pointer}button:hover,select:hover{border-color:#68c4c0}
:focus-visible{outline:2px solid #70f4e0;outline-offset:3px}
output{display:block;font-size:14px;color:#77e3d6;margin:4px 0 12px}
.row{display:grid;grid-template-columns:2fr 1fr 1fr 1.15fr 18px;gap:8px;align-items:center;padding:11px 20px}
.head{font-size:14px;color:#bfd6ea;background:#18384d;position:sticky;top:0;z-index:1;box-shadow:0 2px 6px #02081036;border-radius:6px}
details{border-bottom:1px solid #27415a;scroll-margin-top:64px}
details[open]{background:#0d2236;box-shadow:inset 3px 0 #4edcc3}
summary{list-style:none;cursor:pointer}summary:hover{background:#173249}summary::-webkit-details-marker{display:none}
summary:after{content:"＋";color:#78dbd1}details[open]>summary:after{content:"−"}
.mode{font-weight:620}em{display:inline-block;font:600 12px system-ui;color:#b8dafa;border:1px solid #5084aa;border-radius:4px;padding:2px 5px;margin-left:7px}
.pass,.alt{justify-self:start;display:inline-block;line-height:1.75;font-size:14px;padding:0 9px;border-radius:5px}
.pass,.good{color:#7aebcd;background:#0b3739}.alt,.mild{color:#ffda8e;background:#3e3123}.miss{color:#ffaaa9;background:#4b2432}
section{padding:2px 22px 22px}.explain{margin:6px 0 14px;font-size:15px;color:#c3dfef}.explain b{color:#90e6fb}
.pics{display:grid;grid-template-columns:1fr 1fr;gap:12px}figure{margin:0}
figure img{display:block;width:100%;object-fit:contain;aspect-ratio:4/3;background:#040d18;border-radius:4px}
figcaption{font-size:13px;text-align:center;margin-top:6px}
.cells{display:grid;grid-template-columns:repeat(5,1fr);gap:6px}.cells>div{display:grid;padding:9px 12px;border-radius:5px}
.cells span{font-size:13px}.cells b{font-size:18px}footer{margin-top:24px;font-size:14px}
@media(max-width:690px){header{padding:24px 0 8px}main{width:94%}label:first-child,label{flex:1 1 43%;min-width:0}form{gap:9px}
.row{grid-template-columns:1.6fr 1fr .95fr 14px;padding:11px 7px;gap:5px;font-size:14px}
.head{font-size:13px}.peer{display:none}em{display:block;margin:3px 0;width:fit-content}
section{padding:1px 10px 14px}.cells{grid-template-columns:repeat(3,1fr)}.cells>div{padding:7px 5px}.cells span,small{font-size:12px}
.explain,p{font-size:14px}.pics{gap:5px}figcaption{font-size:12px;overflow-wrap:anywhere}button{padding:0 8px}}
@media print{body{background:white;color:black}form{display:none}.head{position:static}details{break-inside:avoid}
details:not([open]) section{display:none}details[open],.head,.cells>div,.pass,.alt{background:none;color:black}
p,small,footer,figcaption,output,strong,.explain,.explain b,.logo,em{color:#28435b}figure img{max-height:160px}header{padding-top:0}}
</style></head>
<body><main>
<header><div class="logo">IC-705　/　FUSION P1　·　SSTV</div>
<h1>28 种制式怎么选</h1>
<p>先按电台设置的 <strong>发射限时 TOT</strong> 筛选，再点开制式看外部对测、相册收图和 15 次信道测试。彩色 Robot 12、AVT 90 各有两种发送格式，共 30 行。初次对测可先看 Martin M1 或 PD50。</p>
<p>本页离线运行，无法操作电台。主机音频测试通过的配置仍须实机核验，限时筛选只反映最低 TOT 要求。</p>
</header>
<form id="filters" autocomplete="off">
<label>制式、VIS 或对端软件<input id="q" type="search" placeholder="如 PD50、VIS 068" maxlength="60"></label>
<label>电台 TOT<select id="tot"><option value="99">全部时长</option>__TOT__</select></label>
<label>图像<select id="kind"><option value="">全部图像</option><option value="rgb">彩色</option><option value="bw">黑白</option></select></label>
<label>排序<select id="sort"><option value="ms">耗时最短</option><option value="area">像素最多</option><option value="quality">过线最多</option><option value="vis">VIS 从小到大</option></select></label>
<button type="reset">清除</button>
</form>
<output id="count" aria-live="polite"></output>
<noscript><p>未启用 JavaScript，可以直接点开每个制式查看详情。</p></noscript>
<div class="row head"><span>制式 / 原图尺寸</span><span>用时 / 限时</span><span>收齐 / 过线</span><span class="peer">外部收发</span></div>
<div id="items">__ITEMS__</div>
<footer>
<p><strong>怎么读结果</strong>　15 次包括原始音频、6 次带限噪声、2 次调谐偏差、2 次时钟偏差、1 次缺失 9 个采样点和 3 次综合条件。综合条件为 300～2700 Hz 滤波、+15 Hz、+10 ppm、25 dB 噪声。三组噪声按种子编号排列。</p>
<p>每格数值是整幅图像的 PSNR，越高表示与合成测试图越接近。青色表示大于 25 dB，黄色表示收齐但未过线，红色表示未收齐。音频信噪比与图像 PSNR 分开计算。相册中的两张明暗彩条图另用于验证文件保存和选图。</p>
<p>26 种制式可与同一外部软件双向达标，其中两种需选择兼容格式。Robot BW 8 和 BW 24 的两个方向由不同软件验证。详细方法和原始数值见同包的 TEST-REPORT.md、SSTV-28.csv、SSTV-CHANNEL.csv。</p>
</footer></main>
<script>
'use strict';
const byId=id=>document.getElementById(id);
const items=byId('items'), rows=Array.from(items.children), form=byId('filters');
function apply() {
  const key=byId('sort').value, q=byId('q').value.trim().toLowerCase().replace(/\s+/g,'');
  const limit=Number(byId('tot').value), kind=byId('kind').value;
  const order=(key==='ms'||key==='vis') ? 1 : -1;
  let visible=0; const modes=new Set();
  for (const el of [...rows].sort((a,b)=>order*(Number(a.dataset[key])-Number(b.dataset[key])))) {
    const d=el.dataset;
    el.hidden=Number(d.tot)>limit || (!!kind && kind!==d.kind) || !d.query.replace(/\s+/g,'').includes(q);
    if (!el.hidden) { visible++; modes.add(d.vis); }
    items.appendChild(el);
  }
  byId('count').textContent=visible ? '显示 '+modes.size+' 种制式 · '+visible+' 种发送配置' : '未找到匹配项，请调整筛选条件。';
}
form.addEventListener('input',apply);
form.addEventListener('change',apply);
form.addEventListener('submit',e=>e.preventDefault());
form.addEventListener('reset',()=>{ for(const r of rows) r.open=false; setTimeout(apply); });
apply();
function locate() {
  const target=byId(location.hash.slice(1));
  if (rows.includes(target)) { target.open=true; target.scrollIntoView?.({block:'start'}); }
}
if (location.hash) locate();
window.addEventListener('hashchange',locate);
</script>
</body></html>'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--modes', type=Path, default=Path('SSTV-28.csv'))
    parser.add_argument('--channel', type=Path, default=Path('SSTV-CHANNEL.csv'))
    parser.add_argument('--album', type=Path, default=Path('IC705-Fusion-P1-Album.zip'))
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    modes = records(args.modes.read_bytes())
    channel = records(args.channel.read_bytes())
    images = album_pictures(args.album)
    assert len(modes)==28 and len(channel)==450 and len(images)==30
    options = {'Robot 12': ('B-ICAT', 'nSSTV'), 'AVT 90': ('VIS x1', 'VIS x3')}
    parts = [item(m, variant, channel, images) for m in modes for variant in options.get(m['模式'], ('默认',))]
    assert len(parts)==30
    limits = ''.join(f'<option value="{i}">{i} 分钟</option>' for i in range(1,8))
    page = PAGE.replace('__TOT__', limits).replace('__ITEMS__', '\n'.join(parts))
    with args.out.open('x', encoding='utf-8', newline='\n') as stream:
        stream.write(page)
    print(f'{args.out}: {len(parts)} profiles, {len(channel)} measurements, {len(images)} pairs')


if __name__ == '__main__':
    main()
