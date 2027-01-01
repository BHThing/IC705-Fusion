#!/usr/bin/env python3
"""Exercise Fusion P2.4 using the card-backed panel simulator, with real
LVGL, settings code, Rust weather/propagation, satellite and O7M readers.
No radio, remote connection, plug or battery is needed.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image,ImageChops
from test_fusion_ui import FW, SIM, STAMP, weather, reports

SITE=['MENU',(263,245),(153,175),'_gps',(358,248),'_position']
EXT=['MENU',(53,245)]
CAPTURE=(100,203)
MANUAL=(352,206)
SELECT=(341,242)
REVIEW=(116,245)
CANCEL=(110,242)
LIVE=(92,62)
FIXED=(349,63)
CLEAR=(412,21)
NAV={'WEATHER':(52,166),'SAT':(333,78),'MAP':(145,168),'DC CHARGE':(430,77)}
STATE='p21state'
POSITION='p21site'
POWER='p22power'

def digits(text):
    return [(278+78*(k%3),72+56*(k//3)) for k in ('123456789.0<'.index(c) for c in text)]

def check(output,package,tmp,loops):
    card=tmp/'sd'
    shutil.copytree(package/'IC-705',card/'IC-705')
    shutil.copytree(FW/'sim/card/IC-705/SAT',card/'IC-705/SAT')
    config=card/'SHACKBOX/CONFIG'
    config.mkdir(parents=True)
    weather(config)
    reports(config)
    maps=card/'SHACKBOX/MAPS'
    maps.mkdir()
    shutil.copyfile(FW.parent/'tools/mapbake/tests/ocean-tiles.o7m',maps/'TEST.O7M')
    env={k:v for k,v in os.environ.items() if not k.startswith('FUSION_')}
    env['FUSION_TRACE']='1'
    counts=[0,0,0]
    def run(label,*actions,back=None,delay=0):
        script=[] if back else [STAMP,'radio 7072400 USB','scope 1000 FIX','wait 3000']
        names=[]
        for a in actions:
            if isinstance(a,tuple):
                script+=['ui touch %d %d'%a,'wait 290']
            elif a.startswith('_'):
                name=prefix+a[1:]+'.png'
                names.append(name)
                script+=['shot '+name,'fit text']
            elif a in ('EXIT','MENU','MULTI_push'):
                script+=['ui key '+a,'wait 350']
            else: script.append(a)
        seq=output/(prefix+label+'.sim')
        seq.write_text('\n'.join(script)+'\n')
        settings=dict(env)
        if back:
            settings.update(FUSION_RETURN=back,FUSION_LANG_DELAY_MS=str(delay))
        result=subprocess.run([SIM/'shackbox-card','-o',output,'-c',card,
                              *(['-l'] if lang=='zh' else []),seq],
                              text=True,env=settings,cwd=FW,stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT,timeout=240)
        log=result.stdout
        (output/(prefix+label+'.log')).write_text(log)
        assert not result.returncode and 'handover ' not in log and 'on_air=1' not in log,(label,log[-1400:])
        assert log.count('fit: 0 faults')==len(names),(label,log[-1400:])
        for name in names:
            with Image.open(output/name) as im:
                assert im.size==(480,272) and len(im.getcolors(65536))>7,name
        counts[0]+=1
        counts[1]+=len(names)
        counts[2]+=log.count('UI ms=')
        print(prefix+label,len(names),'frames',flush=True)
        return log
    def same(a,b,expect=True):
        with Image.open(output/(prefix+a+'.png')) as im1,Image.open(output/(prefix+b+'.png')) as im2:
            identical=ImageChops.difference(im1.convert('RGB'),im2.convert('RGB')).getbbox() is None
            assert identical==expect,(a,b,expect)
    def states(log):
        result=[]
        for line in log.splitlines():
            if line.startswith('UI ms='):
                before,after=line.split(' page=')
                result.append(dict([x.split('=') for x in before.split()[1:]],page=after))
        return result
    def sites(log,*strings):
        records=[s for s in log.splitlines() if s.startswith('SITE ')]
        assert len(records)==len(strings),records
        for match,s in zip(strings,records):
            for token in match.split():
                assert token in s.split(),(token,s)
    def power(log,*values):
        observed=[int(s) for s in re.findall(r'DC sense=(\d+) wake=0408 auto=1',log)]
        assert observed==list(values),(values,observed)
    for lang in ('zh','en'):
        prefix=lang+'-'
        series=[*EXT,'_extension',STATE]
        for i in range(loops):
            for page,touch in NAV.items():
                tag=page.lower().split()[0]
                series+=[touch,STATE]
                if not i: series+=['wait 580','_'+tag]
                series+=['EXIT',STATE]
                if not i: series+=['_after-'+tag]
        series+=['_cycled']
        log=run('native',*series)
        st=states(log)
        assert len(st)==1+2*len(NAV)*loops and st[0]['page']=='MENU 3',st[:4]
        for i,s in enumerate(st):
            assert s['page']==(list(NAV)[(i//2)%len(NAV)] if i%2 else 'MENU 3'),s
            assert s['rx_only']==s['guard']==str(i%2),s
            assert s['lang']==lang and s['pending']=='0' and s['hz']=='7072400',s
            if i%2==0:
                assert s['free']==st[0]['free'],(i,s,st[0])
        for page in NAV:
            same('extension','after-'+page.lower().split()[0])
        same('extension','cycled')
        for delay in (0,1500,4450):
            tag='return-'+str(delay)
            log=run(tag,STATE,'_'+tag+'-initial','wait 2750',STATE,'_'+tag+'-grid',
                    'wait 2200',STATE,'_'+tag+'-finish',back='MENU 3',delay=delay)
            a,b,c=states(log)
            assert a['pending']==str(int(delay>0)) and b['pending']==c['pending']=='0',(a,b,c)
            assert b['page']==c['page']=='MENU 3' and c['lang']==lang,c
            same('extension',tag+'-grid')
            same('extension',tag+'-finish')
        log=run('cancel-return',STATE,'EXIT',STATE,'wait 5000',STATE,back='MENU 3',delay=4450)
        a,b,c=states(log)
        assert a['pending']=='1' and b['pending']==c['pending']=='0' and c['page']!='MENU 3',(a,b,c)
        log=run('move-during-load','wait 2800',STATE,(269,243),STATE,'wait 2200',STATE,
                '_second-grid',back='MENU 3',delay=4450)
        a,b,c=states(log)
        assert a['page']=='MENU 3' and b['page']==c['page']=='MENU 2' and c['lang']==lang,(a,b,c)
        log=run('digi-return','wait 2750',STATE,'_saved-app-grid',
                'wait 2200',STATE,'_restored-app-grid',back='SSTV',delay=4450)
        a,b=states(log)
        assert a['page']==b['page'] and b['lang']==lang,(a,b)
        # The app inventory legitimately changes from 'Checking' to
        # 'Installed' as the card is read. Compare all fixed labels.
        with Image.open(output/(prefix+'saved-app-grid.png')) as im1, \
             Image.open(output/(prefix+'restored-app-grid.png')) as im2:
            diff=ImageChops.difference(im1.convert('RGB'),im2.convert('RGB'))
            for box in [(0,0,480,106),(0,106,191,131),(0,132,480,192),(0,220,480,272)]:
                assert diff.crop(box).getbbox() is None,box
        # After the position is captured, the receiver moves or goes offline.
        # Neither operation may move the saved site. Card reload reads the
        # actual version-3 settings payload in the simulator's FAT medium.
        old='src=2 active=40000000,116000000 height=250 grid=ON80aa valid=1 saved=40000000,116000000 origin=1 fixed=1'
        fresh='src=1 active=40000000,116000000 valid=0 origin=0 fixed=0 live=1'
        live='src=1 active=41000000,117000000 fixed=0 saved=40000000,116000000 valid=1'
        snap='src=2 active=30030000,-40030000 fixed=1 origin=1'
        log=run('capture',*SITE,POSITION,CAPTURE,'_freeze','pos 41 117','wait 550',SELECT,
                'wait 300','_fixed',POSITION,'p21reload',POSITION,LIVE,'_live',POSITION,
                FIXED,POSITION,'gps off','wait 950',POSITION,'_offline',CAPTURE,'_no-fix',POSITION,
                CLEAR,'_clear-confirm',CANCEL,POSITION,CLEAR,SELECT,'wait 300','p21reload',POSITION,'_cleared')
        sites(log,fresh,old+' raw=41000000,117000000',old,live,old,old+' live=0',old,old,
              'src=0 valid=0 saved=0,0 fixed=0')
        log=run('rollback',*SITE[0:3],(358,248),CAPTURE,SELECT,'pos 41 117','wait 1100',
                CAPTURE,'card writefail',SELECT,'wait 300','_write-error',POSITION,
                'card ok','p21reload',POSITION,CAPTURE,SELECT,'wait 300','p21reload',POSITION)
        sites(log,old,old,'src=2 saved=41000000,117000000 valid=1 fixed=1')
        neg='src=2 active=-12345678,-179987654 valid=1 origin=2 fixed=1 live=0'
        log=run('manual','gps off',*SITE[:3],(358,248),CAPTURE,'_gps-off',FIXED,'_empty',
                MANUAL,'_manual',(197,95),*digits('91'),REVIEW,'_bad-lat',CLEAR,*digits('12.3456789'),
                '_too-long',(199,176),*digits('181'),REVIEW,'_bad-lon',CLEAR,*digits('179.987654'),
                '_entered',REVIEW,'_review',CANCEL,POSITION,REVIEW,SELECT,'wait 300','p21reload',
                '_manual-saved',POSITION,'EXIT','_gps-mark','EXIT',STATE)
        sites(log,'src=0 fixed=0 valid=0',neg)
        log=run('zero','gps off',*SITE[:3],(358,248),MANUAL,*digits('0'),(60,163),*digits('0'),
                REVIEW,SELECT,'wait 300','p21reload',POSITION,MANUAL,*digits('90'),(60,163),
                *digits('180'),REVIEW,SELECT,'wait 300','p21reload',POSITION)
        sites(log,'src=2 active=0,0 grid=JJ00aa valid=1','src=2 active=90000000,180000000 grid=RR99xx valid=1')

        log=run('fixed-tools','pos 30.03 -40.03',*SITE[:3],(358,248),CAPTURE,SELECT,'wait 220',
                'pos 40 116','wait 850',POSITION,'EXIT','EXIT',(51,245),NAV['WEATHER'],'wait 600',
                '_wx-fixed',STATE,'p21live',(141,21),'_hf-fixed',STATE,(260,21),'_vu-fixed',STATE,
                'EXIT',NAV['SAT'],'wait 750','_sat-fixed',STATE,'EXIT',NAV['MAP'],'wait 550',
                '_map-fixed',STATE,(432,84),'_map-zoom','EXIT',STATE,POSITION)
        record,=[x for x in log.splitlines() if x.startswith('Fusion live:')]
        assert 'lang='+lang.upper()+' page=WEATHER site=FIXED' in record and '30030000' not in record,record
        sites(log,snap+' raw=40000000,116000000',snap)
        assert [x['page'] for x in states(log)]==['WEATHER']*3+['SAT','MAP','MENU 3'],log[-1550:]
        same('map-fixed','map-zoom',False)
        log=run('tracking','utc 2026-12-16 14:30:00','pos 51.4779 -0.0015',*EXT,NAV['SAT'],
                'wait 6000','_passes','utc 2026-12-16 14:47:00','wait 2000',(438,21),'wait 2700',
                # P2.4+ cancels automatic tracking across a four-minute time
                # jump. Check the cancellation, then re-arm at the new UTC.
                '_track',STATE,'utc 2026-12-16 14:51:00','wait 3000','_disarmed',STATE,
                (438,21),'wait 1900','_doppler',STATE,
                'EXIT',STATE,'utc 2026-12-16 14:52:00','wait 2000',STATE)
        a,stopped,b,c,d=states(log)
        assert a['hz']==stopped['hz'] and stopped['guard']=='1',(a,stopped)
        assert a['guard']==b['guard']=='1' and a['hz']!=b['hz'] and b['hz']==c['hz']==d['hz'],(a,b,c,d)
        assert c['page']==d['page']=='MENU 3' and c['guard']==d['guard']=='0',(c,d)
        log=run('power','p21dc 0 7552',*EXT,NAV['DC CHARGE'],STATE,POWER,'p21live','_charge',
                'wait 31000',POWER,'EXIT',POWER,STATE,NAV['DC CHARGE'],POWER,(100,240),POWER)
        assert 'Fusion live: ready=1 src=BAT input=0 pack=7552' in log
        assert ' page=CHARGE site=GPS dcin=0 usb=0 wake=0408' in log, log[-1200:]
        power(log,0,0,0,0,0)
        a,b=states(log)
        assert a['page']=='DC CHARGE' and a['guard']=='1' and b['guard']=='0',(a,b)
        log=run('source','p21dc 0 7552',*EXT,NAV['DC CHARGE'],POWER,
                'p21dc 5000 7510','wait 2050',POWER,'_usb','p21live',
                'p21dc 13800 7510 1','wait 2050',POWER,'_both','p21live',
                'p21dc 13800 7510','wait 2050',POWER,'_supply','p21live',
                'p21dc 0 8064','wait 2050',POWER,'_high',
                'p21dc 0 6848','wait 2050',POWER,'_low',
                'p21dc 0 -1','wait 2050',POWER,'_lost',
                'p21dc 0 7552','wait 450',POWER)
        power(log,0,0,1,1,0,0,0,0)
        for dc,usb in [(0,1),(1,1),(1,0)]:
            assert f"dcin={dc} usb={usb} wake=0408" in log
    print('PASS. %d scenarios, %d fitted screens and %d UI samples. No app handover.'%tuple(counts))
    print('%d entries into each of four guarded pages per language, with matching exit frames and heap.'%loops)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--loops',type=int,default=10)
    args=parser.parse_args()
    if not __debug__ or args.loops<1:
        raise SystemExit('Use Python assertions and at least one iteration')
    args.out.mkdir(parents=True,exist_ok=False)
    with tempfile.TemporaryDirectory() as tmp:
        check(args.out.resolve(),args.package.resolve(),Path(tmp),args.loops)

if __name__=='__main__':
    main()
