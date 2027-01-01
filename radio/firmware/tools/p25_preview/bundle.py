#!/usr/bin/env python3
"""Bundle an offline instrument with the same mock street data as the simulator."""
from pathlib import Path
from base64 import b64encode
import sys,io,json,html,os
from fontTools import subset
from fontTools.ttLib import TTFont
from PIL import Image
root=Path(__file__).resolve().parent
screens,roads,font,out=map(Path,sys.argv[1:])
def inline(name):
    stream=io.BytesIO()
    with Image.open(screens/name) as image:
        assert image.size==(480,272)
        image.save(stream,'PNG',optimize=True)
    return 'data:image/png;base64,'+b64encode(stream.getvalue()).decode()
data={key:{lang:inline(lang+'-'+key+'.png') for lang in ('zh','en')} for key in ('home','gps','legacy','func1','func2')}
data['roads']=json.loads(roads.read_text())
def get(name):return (root/name).read_text()
page=get('layout.html').replace('__STYLE__',get('face.css')+'\n').replace('__APP__',get('controls.js').replace('/* MAIL26 */',get('mail.js')))
options=subset.Options()
options.layout_features=[];options.name_IDs=[0,1,2,3,4,5,6,13,14]
# Match the published P2.6 web font even when regenerated on another day.
os.environ.setdefault("SOURCE_DATE_EPOCH","1798692009")
ft=TTFont(font);ft.flavor='woff2'
sub=subset.Subsetter(options=options)
sub.populate(text=''.join(sorted(set(page+'模拟 APRS 网关 当前位置 关闭 信标 卫星 中文 0123456789')))+''.join(chr(x) for x in range(32,127)))
sub.subset(ft)
ft['name'].setName('Fusion UI Preview',1,3,1,1033)
ft['name'].setName('Fusion UI Preview Regular',4,3,1,1033)
ft['name'].setName('FusionUIPreview-Regular',6,3,1,1033)
buf=io.BytesIO();ft.save(buf)
page=page.replace('__FONT__',b64encode(buf.getvalue()).decode()).replace('__ASSETS__',json.dumps(data,separators=(',',':')))
page=page.replace('__OFL__',html.escape((root.parent/'fonts/OFL-Noto-CJK-SC.txt').read_text()))
out.write_text(page)
print(out,out.stat().st_size)
