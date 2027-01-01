#!/usr/bin/env python3
"""Replay real Fusion P2 UI and serialized launch records in the headless simulator.
Only a disposable RAM card and test pictures are used. No connected hardware.
"""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
from PIL import Image, ImageChops
from test_fusion_ui import SIM, FW, STAMP, weather, reports, same
from test_fusion_transfer import fixture
import fusion_sd as sd

def keys(keypad):
    actions=[]
    for c in keypad:
        i="123456789.0C".index(c)
        actions.append((53+118*(i%3),86+51*(i//3)))
    return actions

def main(package, dest, tmp):
    sd.package(package)
    dest.mkdir(parents=True,exist_ok=True)
    card=tmp/'card'
    base=card/'IC-705'
    shutil.copytree(package/'IC-705',base)
    cfg=card/'SHACKBOX/CONFIG'
    cfg.mkdir(parents=True)
    weather(cfg)
    reports(cfg)
    orig=base/'PICTURE'
    orig.mkdir()
    rx=cfg.parent/'SSTV'
    rx.mkdir()
    for i,colour in enumerate(("red","green","blue","black")):
        Image.new("RGB",(320,240),colour).save(orig/f'PH{i+1:06}.JPG')
        Image.new("RGB",(320,240),("cyan","yellow","magenta","blue")[i]).save(rx/f'SSTV{i+1:04}.BMP')
    (orig/'PH000005.JPG').write_bytes(fixture(320))
    jpeg=tmp/'test.jpg'
    jpeg.write_bytes(fixture(640))
    stats=[0,0,0]
    transcript=[]
    def run(*actions,app='',arg='',lang='zh',cold=False,radio='7072400 USB',expected=()):
        prefix='en-' if lang=='en' else ''
        script=[STAMP]
        if not app: script+=['radio '+radio,'scope 1000 FIX']
        script+=['wait 3000']
        names=[]
        for a in actions:
            if isinstance(a,tuple):
                script+=['ui touch '+' '.join(str(v) for v in a),'wait 310']
            elif a.startswith('_'):
                name=prefix+a[1:]
                names.append(name)
                script+=['shot '+name+'.png','fit text']
            elif a in ('EXIT','MENU','MULTI_push'):
                script+=['ui key '+a,'wait 340']
            else: script+=[a]
        if not app: script+=['p2state']
        input_file=tmp/'sequence.sim'
        input_file.write_text('\n'.join(script)+'\n')
        env=dict(os.environ,FUSION_TRACE='1')
        for k in ('FUSION_BOOT','SIM_WX_WORLD','SSTV_SIM_JPEG'):env.pop(k,None)
        if cold:env['FUSION_BOOT']=lang
        if app=='SSTV':env['SSTV_SIM_JPEG']=str(jpeg)
        binary=app+'-sim' if app else 'shackbox-sim'
        if app=='WEATHER':binary='WEATHER-card'
        args=[SIM/binary,'-o',dest,'-c',card]
        if lang=='zh':args.append('-l')
        if arg:args+=['-a',arg]
        if app:args+=['-f','14230000','USB']
        args.append(input_file)
        result=subprocess.run(args,cwd=FW,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                              timeout=75,text=True)
        s=result.stdout
        if result.returncode or s.count('fit: 0 faults')!=len(names):
            raise AssertionError((names,s[-1760:]))
        if 'Fusion boot=' in s:
            assert all(' TX=0 ' in x for x in s.splitlines() if x.startswith('Fusion boot=')),s[-650:]
        for msg in expected:assert msg in s,(msg,s[-1200:])
        for name in names:
            with Image.open(dest/(name+'.png')) as im:
                assert im.size==(480,272) and len(im.getcolors(65536))>7, name
        n=s.count('handover ')
        stats[0]+=1
        stats[1]+=len(names)
        stats[2]+=n
        transcript.append(' '.join([lang,binary,arg]+names)+'\n'+'\n'.join(
            v for v in s.splitlines() if v.startswith(('Fusion boot=','handover ','register ','PICTURE '))))
        return s

    band=(42,79)
    inp=(428,82)
    ent=(416,195)
    mode=(39,38)
    dv=(142,234)
    back=(427,240)
    p2=('MENU',(263,246))
    pic=p2+((53,175),)
    more=('MENU',(52,245))
    for language in ('zh','en'):
        prefix='' if language=='zh' else 'en-'
        run('_boot','p2state','MENU','_blocked',(438,21),'_other-language',(438,20),
            (350,128),'_stock','EXIT','_cancel',(122,128),'wait 800','_home',
            lang=language,cold=True,expected=('Fusion boot=1 off=0','Fusion boot=0 off=0 TX=0'))
        same(dest,prefix+'boot',prefix+'cancel',(0,0,480,272))
        same(dest,prefix+'boot',prefix+'blocked',(0,0,480,272))
        run('ui dial MAIN 1','wait 250','_dial','MULTI_push','_stock-dial',(347,243),
            '_shutdown','p2state','EXIT','_shutdown-blocked',lang=language,cold=True,
            expected=('Fusion boot=1 off=1 TX=0',))
        same(dest,prefix+'stock',prefix+'stock-dial',(0,0,480,272))
        same(dest,prefix+'shutdown',prefix+'shutdown-blocked',(0,0,480,272))
        run('MENU','_menu1',(264,247),'_menu2',(52,243),'_more',(213,244),(340,96),
            '_meters','p2state',mode,'_mode-meter','EXIT','EXIT','_meter-exit',
            lang=language,expected=('meters=1','meters=0'))
        run(mode,'_mode',dv,'_dv',(58,234),'_nxdn','EXIT','_dv-back',(221,237),
            '_freedv','EXIT','EXIT','_mode-back','EXIT','_mode-exit',
            lang=language,expected=('7072400 USB',))
        same(dest,prefix+'mode',prefix+'mode-back',(0,128,480,272))
        same(dest,prefix+'dv',prefix+'dv-back',(0,59,480,272))
        run(mode,(425,182),'_ft8-wait',
            'p2line 11480 1442 -9 CQ N0ABC KN45','p2line 11480 2204 -13 N4ABC K5XYZ +21',
            'p2line 11495 1407 -17 CQ N2XYZ FN20','wait 850',(171,130),'_ft8',
            (148,19),'_ft4','p2state',(221,18),'_jt65','p2state',(84,18),'_ft-again',
            'EXIT','_ft-back',lang=language,expected=('FT=1','FT=2','FT=0'))
        same(dest,prefix+'home',prefix+'ft-back',(70,56,380,104))
        run((156,76),'_bands',(140,136,1350),'_slots','EXIT',inp,'_input',
            *keys('14.025'),'_mhz',ent,'_14025','p2state',band,inp,*keys('.245'),ent,
            '_14245','p2state',band,inp,(212,44),*keys('14230'),'_khz',ent,'_14230','p2state',
            band,inp,*keys('999.9'),ent,'_reject','p2state','EXIT','EXIT',
            lang=language,expected=('14025000 USB','14245000 USB','14230000 USB'))
        run((413,78),'_vfo','EXIT',(47,251),'_soft2',(48,251),(426,249),'_expanded',
            mode,'_mode-expanded','EXIT',(430,248),'_normal',lang=language)
        run(*pic,'_picture',(237,123),'_manual-dstar',(381,136),'_manual-c4fm',
            (53,244),'_pic-cancel',lang=language,expected=('7072400 USB',))
        same(dest,prefix+'menu2',prefix+'pic-cancel',(0,0,480,272))
        run((214,36),'_auto-dstar',(274,239),'_dstar-rx',(399,245),'_dstar-prep',
            (62,244),'_dstar-files',(115,73),'_dstar-view',(110,129),'_dstar-zoom','EXIT',
            (401,243),'_locked','wait 1900','p2air report','EXIT','_dstar-back',radio='435000000 DV',
            lang=language,expected=('PICTURE view 2 PH000005.JPG 320x240','435000000 D-STAR'))
        run((121,36),'_auto-c4fm',(274,240),'_c4fm-rx','p2air report',(401,244),
            '_c4fm-prep','p2air report',(63,242),(128,76),'_c4fm-view','p2air report',
            radio='435000000 YSF',lang=language,expected=('C4FM RX 1','C4FM RX 0','435000000 C4FM'))
        run('_wx',(145,21),'_hf',(246,23),'_vu',app='WEATHER',arg='tab=local',lang=language)
        run('_sstv',app='SSTV',arg='view=rx',lang=language)
        # Digital dashboard, both directions, all seven groups, modal and Home.
        run(*more,(54,88),'_digital-group1',
            *[a for i in range(2,8) for a in ((449,21),'_digital-group'+str(i))],
            (453,22),'_digital-wrap',(358,22),'_digital-prev',(51,241),'_digital-image',
            'EXIT',(420,248),'_digital-home',lang=language)
        same(dest,prefix+'digital-group1',prefix+'digital-wrap',(0,0,480,272))
        same(dest,prefix+'digital-group7',prefix+'digital-prev',(0,0,480,272))
        run(*more,(240,179),'_display',(440,179),'_brighter',(425,240),'_automatic',
            (380,120),'_contrast',(399 if language=='zh' else 185,77),'wait 3100','_language-change',
            (430,21),'_contrast-home','MENU','_contrast-menu',lang=language)
        run(*more,(244,180),(345,25),'_display-extra','EXIT','_display-back',lang=language)
        run('_photos',(149,40),'_received',app='SSTV',arg='view=album',lang=language)
        run('_phone',(334,228),'wait 3100','_photo-saved',(440,208),'_sstv-source',
            (330,204),'_profiles',app='SSTV',arg='view=phone',lang=language)
        print(f'{language}: startup, blocked inputs, tabs, menus, VFO, F-INP, digital picture pages, SSTV and weather OK.')
    for x,label in [(63,'700D'),(182,'700E'),(295,'1600')]:
        run(mode,dv,(239,241),(x,226),expected=('FREEDV.BIN 7072400 2 back=0 tx=0 mode='+label,))
    for x,label in [(77,'NXDN48'),(241,'NXDN96')]:
        run(mode,dv,(60,239),(x,226),'_'+label,expected=('435025000 '+label,),radio='435025000 FM')
    for x,y,label in [(75,127,'D-STAR'),(223,127,'C4FM'),(381,130,'DMR'),(75,180,'P25'),(212,186,'M17')]:
        run(mode,dv,(x,y),expected=('435025000 '+label,),radio='435025000 FM')
    run(mode,dv,(401,180),expected=('handover DPMR.BIN 7072400 2 back=0 tx=0',))
    for path,app,arg in [
        (more+((152,85),),'SSTV','view=album'),(more+((239,85),),'SSTV','view=phone'),
        (more+((55,178),),'WEATHER','tab=local'),(more+((333,79),),'SAT',''),
        (more+((144,174),),'MAP',''),(pic+((149,240),),'SSTV','view=album'),
        (pic+((265,245),),'SSTV','view=rx'),(pic+((408,246),),'SSTV','view=send'),
        ((band,(344,240)),'WEATHER','tab=hf'),(((34,75,1320),),'WEATHER','tab=hf')]:
        if app in ('WEATHER','SAT','MAP'):
            s=run(*path,'p21state','EXIT','p21state',
                  expected=('page='+app,'rx_only=1 guard=1 on_air=0','rx_only=0 guard=0 on_air=0',arg))
            assert 'handover ' not in s
        else:
            s=run(*path,expected=('handover '+app+'.BIN','tx=0',arg))
            assert s.count('handover ')==1
    s=run(band,(344,245),'p21state',radio='435800000 FM',expected=('page=WEATHER','tab=vu'))
    assert 'handover ' not in s
    run(band,(148,135),'p2bank save','p2bank reload','p2bank get 5 0','p2bank get 2 0',
        band,(148,135,1250),(195,234),'p2bank save','p2bank reload','p2bank get 5 1',
        'p2bank truncate B','p2bank reload','p2bank get 5 0','p2bank get 5 1',
        expected=('register 5/0 = 14200000 1, active 0','register 2/0 = 7072400 1, active 0',
                  'register 5/1 = 14200000 1, active 1','register 5/1 empty'))
    for tag in ('hf','vu'):
        run('_direct-'+tag,app='WEATHER',arg='tab='+tag)
        same(dest,tag,'direct-'+tag,(0,0,480,232))
    run(*more,(54,88),'_digital',(48,77),'_ft-from-more','EXIT','_digital-back','EXIT','_more-back')
    same(dest,'digital','digital-back',(0,23,480,272))
    same(dest,'more','more-back',(0,0,480,272))
    (dest/'test-log.txt').write_text('\n'.join(transcript)+'\n')
    print('Fusion P2: %d scenarios, %d screens with fit checks, %d real launch records verified.' % tuple(stats))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        main(args.package.resolve(),args.out.resolve(),Path(work))
