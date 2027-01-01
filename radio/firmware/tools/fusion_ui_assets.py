#!/usr/bin/env python3
"""Regenerate the small compiled Source Han UI subsets and monochrome symbols.

The generated includes are in the source snapshot. Run with --fonts DIR to
regenerate the type from Source Han Sans CN 2.005 Medium.otf and Bold.otf.
Use --icons to rerasterize the original SVGs with Chromium.
"""
import argparse, base64, json, os, re
from pathlib import Path
from PIL import ImageFont
from mkfont import glyph
HERE = Path(__file__).resolve().parent
APP = HERE.parent / 'src/app'
def save(file, text):
    f = APP/file
    if not f.exists() or f.read_text()!=text:
        f.write_text(text)
def array(nums):
    return ''.join('    '+','.join(map(str,nums[i:i+32]))+',\n' for i in range(0,len(nums),32))
def fonts(d):
    # All in-firmware action labels are usable even before LANG.FNT is loaded.
    src='\n'.join(p.read_text() for p in list(APP.glob('p2_*.c'))+[APP/'menu_ui.c',APP/'radio_ui.c', APP/'pic_ui.c', APP/'ft8_ui.c', APP/'display_ui.c', APP.parent/'apps/sat/sat_ui.c'])
    src+='\n'.join(line for line in (APP.parent/'ui/lang/zh.txt').read_text().splitlines()
                   if line.startswith(('WX_','SSTV_','SAT_')))
    chars=set(range(32,127))|set(ord(c) for c in '°±·←→▲▼◀▶×…／，。：（）简体中文英文仅接收开关返回确认取消全频段通用 MHz')
    chars.update(ord(c) for c in src if 127<ord(c)<65535 and c not in '\uFEFF')
    chars=sorted(chars)
    txt='/* Generated via firmware/tools/fusion_ui_assets.py. Source Han Sans CN, SIL OFL 1.1. */\n'
    count=0
    for px,style,fallback in [(14,'Medium','semi_14'),(16,'Medium','bold_16'),(18,'Bold','bold_18'),(22,'Bold','bold_18'), (36,'Bold','freq_36'), (54,'Bold','freq_60')]:
        if px>=36: chars=sorted(map(ord,'+-.0123456789−'))
        f=ImageFont.truetype(str(d/(style+'.otf')),px)
        raw,idxs,desc=[],[],['    {0},']
        asc=des=0
        for c in chars:
            adv,w,h,x,y,pxs=glyph(f,chr(c),f.getmetrics()[0])
            desc.append('    {%s},'%(','.join(map(str,(len(raw),adv,w,h,x,y)))))
            if w and h:
                asc=max(asc,h+y)
                des=max(des,-y)
            if len(pxs)%2: pxs.append(0)
            raw.extend(16*pxs[i]+pxs[i+1] for i in range(0,len(pxs),2))
            idxs.append(c-32)
        assert len(raw)<2**20
        count+=len(raw)+len(chars)*10
        key='p2_f'+str(px)
        txt+=f'static const uint8_t {key}_bits[] = {{\n'+array(raw)+'};\n'
        txt+=f'static const uint16_t {key}_map[] = {{\n'+array(idxs)+'};\n'
        txt+=f'static const lv_font_fmt_txt_glyph_dsc_t {key}_desc[] = {{\n'+'\n'.join(desc)+'\n};\n'
        txt+=f'''static const lv_font_fmt_txt_cmap_t {key}_cmap = {{
    .range_start=32,.range_length={max(idxs)+1},.glyph_id_start=1,.unicode_list={key}_map,
    .list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY }};
static const lv_font_fmt_txt_dsc_t {key}_fmt = {{
    .glyph_bitmap={key}_bits,.glyph_dsc={key}_desc,.cmaps=&{key}_cmap,.cmap_num=1,
    .bpp=4,.bitmap_format=LV_FONT_FMT_TXT_PLAIN }};
const lv_font_t {key} = {{
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height={asc+des},.base_line={des},.subpx=LV_FONT_SUBPX_NONE,.dsc=&{key}_fmt,
    .fallback=&ui_font_{fallback} }};
'''
    save('p2_fonts.inc',txt)
    print('Four text subsets + two numeric faces,',count,'bytes')
def icons():
    from playwright.sync_api import sync_playwright
    src=json.loads((HERE/'fusion_icons.json').read_text())
    with sync_playwright() as pw:
        br=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True,args=['--disable-dev-shm-usage'])
        page=br.new_page(offline=True)
        a=page.evaluate("""async paths=>{const out=[];for(let s of paths){
        let im=new Image(); im.src='data:image/svg+xml;base64,'+btoa(s.replace('<svg ','<svg xmlns="http://www.w3.org/2000/svg" ').replaceAll('currentColor','#ffffff'));
        await im.decode();const w=im.naturalWidth,h=im.naturalHeight,c=document.createElement('canvas');
        c.width=w;c.height=h;const ctx=c.getContext('2d');ctx.drawImage(im,0,0);
        out.push([w,h,Array.from(ctx.getImageData(0,0,w,h).data).filter((v,i)=>i%4==3)]);
        }return out}""",list(src.values()))
        br.close()
    h='/* Generated. Original IC-705 Fusion icons. */\n'
    c='/* A8 masks. No file I/O or image decoder at boot. */\n'
    for k,(w,t,pixels) in zip(src,a):
        assert len(pixels)==w*t and max(pixels)>128
        # The LVGL ARM port uses unpadded A8 rows for constant images.
        name='p2_ic_'+k
        c+=f'static const uint8_t {name}_px[] = {{\n'+array(pixels)+'};\n'
        c+=f'const lv_image_dsc_t {name} = {{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.w={w},.h={t},.stride={w}}},.data_size={len(pixels)},.data={name}_px}};\n'
        h+=f'extern const lv_image_dsc_t {name};\n'
    save('p2_icons.inc',c)
    save('p2_icons.h',h)
    print('icons',len(src),sum(len(x[2]) for x in a),'bytes')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--fonts',type=Path)
    ap.add_argument('--icons',action='store_true')
    a=ap.parse_args()
    if a.fonts: fonts(a.fonts)
    if a.icons: icons()
