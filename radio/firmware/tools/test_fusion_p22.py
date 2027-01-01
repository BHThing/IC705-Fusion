#!/usr/bin/env python3
"""Replay IC-705 panel operations against the real LVGL code and settings
reader with a temporary FAT medium. Test inputs only. No RF, USB or radio.
"""
import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path
from PIL import Image
from test_fusion_ui import FW, SIM, STAMP

FUNC=['!FUNCTION',(274,232)]
DUP=(49,96)
EDIT=(49,96,1120)
ENT=(416,195)
DIRECTION=(416,103)
DEFAULT=(416,149)
CE=(306,240)
FIL=(122,36)
FILTER=(*FIL,1100)
BW=(281,167)
DEF=(282,235,1100)
MAIN='MAIN'
MULTI='MULTI'
PBT='PBT'
S='p22panel'
RELOAD=['wait 5700','p22reload','wait 450',S]

def digits(text):
    return [((68,187,306)[i%3],(103,149,195,240)[i//3])
            for i in ('123456789.0'.index(c) for c in text)]

def dial(name,delta):
    return [f'ui dial {name} {delta}','wait 260']

def hold(name):
    return [f'p22key {name} 1','wait 1180',f'p22key {name} 0','wait 300']

def check(package,out,scratch,loops):
    counts=[0,0,0,0]
    env={k:v for k,v in os.environ.items() if not k.startswith('FUSION_')}
    env['FUSION_TRACE']='1'
    sd=scratch/'sd'
    shutil.copytree(package/'IC-705',sd/'IC-705')
    config=sd/'SHACKBOX/CONFIG'
    config.mkdir(parents=True)
    (config/'MEMORY.CSV').write_text('CH,FREQUENCY,MODE,NAME\n2,145.500000,FM,V\n7,432.500000,FM,U\n')
    def run(case,radio,*actions,tests=()):
        script=[STAMP,'radio '+radio,'scope 1000 FIX','wait 3000']
        names=[]
        for a in actions:
            if isinstance(a,tuple):
                script+=['ui touch '+' '.join(str(v) for v in a),'wait '+str((a[2] if len(a)>2 else 0)+300)]
            elif a.startswith('_'):
                name=prefix+a[1:]+'.png'
                names.append(name)
                script+=['shot '+name,'fit text']
            elif a.startswith('!'): script+=['ui key '+a[1:],'wait 340']
            else: script.append(a)
        seq=out/(prefix+case+'.sim')
        seq.write_text('\n'.join(script)+'\n')
        p=subprocess.run([SIM/'shackbox-card','-o',out,'-c',sd,
                    *(['-l'] if lang=='zh' else []),seq],env=env,cwd=FW,text=True,
                    stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=300)
        (out/(prefix+case+'.log')).write_text(p.stdout)
        assert not p.returncode and 'on_air=1' not in p.stdout and 'handover ' not in p.stdout,(case,p.stdout[-1250:])
        if case in ('rotary','twin'):
            lines=[s for s in p.stdout.splitlines() if s.startswith(('Fusion live:','Fusion panel:','Fusion IF:'))]
            assert len(lines)==3 and max(map(len,lines))<159, lines
            if case=='rotary': assert 'off=5000000 dir=1 val=5000100 step=100 tx=434539900' in lines[1],lines
            else: assert 'nominal=2100 bw=1850 sft=25 a=150 b=-100' in lines[2],lines
        assert p.stdout.count('fit: 0 faults')==len(names),(case,p.stdout[-1200:])
        for name in names:
            with Image.open(out/name) as image:
                assert image.size==(480,272) and len(image.getcolors(65536))>7,name
        rows=[dict(re.findall(r'(\w+)=(.*?)(?= \w+=|$)',s)) for s in p.stdout.splitlines() if s.startswith('PANEL ')]
        assert len(rows)==len(tests),(case,len(rows),len(tests),p.stdout[-650:])
        for i,(real,want) in enumerate(zip(rows,tests)):
            assert real['on_air']=='0'
            if int(real['offset']) or int(real['if']): assert real['guard']=='1',(case,i,real)
            for k,v in want.items():
                assert real.get(k)==str(v),(case,i,k,v,real)
            counts[3]+=len(want)
        counts[0]+=1
        counts[1]+=len(names)
        counts[2]+=len(rows)
        print(prefix+case,len(names),'frames',len(rows),'states',flush=True)
        return rows
    for lang in ('zh','en'):
        prefix=lang+'-'
        fm='439540000 FM'
        usb='7072400 USB'
        run('rotary',fm,S,*FUNC,'_func',DUP,'_minus',S,
            *dial(MULTI,4),'_step100','p21live',S,'!MULTI_push',*dial(MAIN,-12),'_step1k',S,ENT,S,
            '_saved','!EXIT','_duphome',S,*RELOAD,tests=[
                dict(hz=439540000,dup=0,stored=5000000),
                dict(func=2,dup=1,tx=434540000),
                dict(offset=1,step=100,draft=5000100,stored=5000000,hz=439540000),
                dict(step=1000,draft=4997100,tx=434540000),
                dict(offset=0,dup=1,tx=434542900,stored=4997100),
                dict(func=0,hz=439540000,dup=1,tx=434542900),
                dict(hz=439540000,dup=1,tx=434542900,stored=4997100)])
        run('typed',fm,*FUNC,DUP,EDIT,'_offset',S,*digits('5.0123'),'_digits',S,
            DIRECTION,ENT,S,DUP,'_off',S,DUP,'_plus',S,DUP,S,'!EXIT',S,
            'radio 145500000 FM','wait 300',S,*FUNC,EDIT,CE,*digits('.6001'),ENT,'!EXIT',S,
            'radio 439540000 FM','wait 300',S,*RELOAD,tests=[
                dict(offset=1,step=100,draft=5000000),
                dict(draft=5012300,stored=5000000),
                dict(dup=2,stored=5012300,tx=444552300),
                dict(dup=0,tx=439540000),dict(dup=1,tx=434527700),
                dict(dup=2,tx=444552300),dict(func=0),dict(stored=600000),
                dict(stored=600100),dict(stored=5012300),dict(stored=5012300)])
        run('homequick',fm,*FUNC,DUP,'!EXIT',S,(425,36),S,
            *dial(MAIN,-8),S,ENT,S,'_hometag','!RIT/dTX',*dial(MULTI,4),'_homeboth',S,
            '!RIT/dTX',(419,38),S,'!EXIT',S,tests=[
                dict(dup=1,offset=0),dict(draft=5000000,preview=434540000,step=100),
                dict(draft=4999800,preview=434540200,stored=5000000,hz=439540000),
                dict(offset=0,stored=4999800,tx=434540200),
                dict(riton=1,rit=10,dup=1,tx=434540200),
                dict(offset=1,step=100,draft=4999800),dict(offset=0,hz=439540000)])
        run('cancel',fm,*FUNC,DUP,EDIT,*dial(MULTI,3),*dial(MAIN,-2),S,
            *dial(MULTI,1),S,*dial(MAIN,-2),S,'!EXIT',S,EDIT,
            *digits('10.0001'),ENT,'_invalid',S,CE,ENT,S,DEFAULT,CE,
            *dial(MULTI,-32760),S,*dial(MULTI,32760),S,
            *digits('1.0000'),(110,55),S,*dial(MULTI,4),S,
            '!EXIT','!EXIT',S,*RELOAD,tests=[
                dict(draft=5000000),dict(draft=5000100),dict(draft=5000000),
                dict(offset=0,tx=434540000),dict(offset=1,draft=10000100),
                dict(offset=1,draft=0),dict(draft=100),dict(draft=819100),
                dict(step=1000000,draft=1000000),dict(draft=2000000),
                dict(tx=434540000),dict(tx=434540000)])
        run('places',fm,*FUNC,EDIT,*digits('10.0000'),(120,54),S,(140,54),S,(152,54),S,
            (165,54),S,(178,54),S,*dial(MAIN,-4),S,'!EXIT','!EXIT',S,
            tests=[dict(step=n) for n in (1000000,100000,10000,1000,100)]+[
                dict(draft=9999900),dict(stored=5000000)])
        run('steps',fm,*FUNC,EDIT,S,
            '!MULTI_push',S,'!MULTI_push',S,'!MULTI_push',S,'!MULTI_push',S,
            *dial(MAIN,60),S,(198,20),S,*dial(MAIN,-4),S,'!EXIT','!EXIT',S,
            tests=[dict(step=n) for n in (100,1000,10000,100000,1000000)]+[
                dict(draft=10000000),dict(step=100),dict(draft=9999900),dict(stored=5000000)])
        run('stale',fm,*FUNC,DUP,EDIT,*digits('3.9999'),S,'radio 145500000 FM',
            'wait 400',S,*dial(MULTI,8),ENT,S,'_retuned','radio 439540000 FM','wait 450',ENT,S,
            '!EXIT','!EXIT',S,tests=[dict(draft=3999900,preview=435540100),
                dict(hz=145500000,offset=1,stored=600000,preview=0),
                dict(hz=145500000,offset=1,stored=600000,preview=0,draft=3999900),
                dict(hz=439540000,offset=1,stored=5000000,preview=0),
                dict(hz=439540000,offset=0,stored=5000000)])
        run('multivfo',usb,'_khz',S,*dial(MULTI,3),S,*dial(MULTI,1),S,
            *dial(MULTI,-12),'_vfotune',S,'!RIT/dTX',*dial(MULTI,-8),'_rit',S,
            *hold('MULTI_push'),S,'!RIT/dTX',*hold('RIT/dTX'),*dial(MULTI,12),'_dtx',S,
            *hold('MULTI_push'),S,*hold('RIT/dTX'),S,*dial(MULTI,8),S,tests=[
                dict(hz=7072400,role='kHz'),dict(hz=7072400),dict(hz=7073400),
                dict(hz=7070400),dict(role='RIT',rit=-20,riton=1,hz=7070400,tx=7070400),
                dict(rit=0,riton=1),dict(role='dTX',dtx=1,rit=30,hz=7070400,tx=7070430),
                dict(dtx=1,rit=0),dict(dtx=0,role='kHz'),dict(hz=7072400)])
        run('memblock',fm,'!MIC_V/M',*FUNC,DUP,EDIT,*dial(MULTI,4),S,'_memory-locked',
            '!EXIT','!MIC_V/M',S,tests=[dict(offset=0,mem=1,hz=145500000,stored=600000,dup=0),
            dict(mem=0,hz=439540000,dup=0,stored=5000000)])
        run('detents',fm,*dial(MAIN,3),*dial(MULTI,3),*FUNC,DUP,*dial(MULTI,3),S,*dial(MULTI,1),S,
            '!EXIT','!EXIT',*dial(MAIN,1),*dial(MULTI,1),S,tests=[
                dict(offset=0,stored=5000000,hz=439540000),
                dict(offset=1,step=100,draft=5000100,hz=439540000),
                dict(offset=0,hz=439540000,stored=5000000)])
        run('mem',usb,'!MIC_V/M',S,*dial(MULTI,4),S,'_mem',*dial(MULTI,4),S,
            *dial(MULTI,-12),S,'!MIC_V/M',S,tests=[dict(role='M-CH',mem=1,hz=145500000),
            dict(hz=432500000),dict(hz=145500000),dict(hz=432500000),dict(mem=0,role='kHz',hz=7072400)])
        run('assign',usb,'!MULTI_push','_column',(419,85,1100),S,
            *dial(MULTI,8),S,'_bound',(450,12),S,*dial(MULTI,4),S,
            '!MULTI_push',(419,85,1100),*hold('MULTI_push'),S,tests=[
                dict(role='MIC G'),dict(role='MIC G',hz=7072400),dict(role='kHz'),
                dict(hz=7073400),dict(role='kHz')])

        run('twin',usb,S,FIL,S,FILTER,S,'_filter',BW,*dial(MAIN,12),S,'_bw',
            *dial(PBT,6),'!TWIN_PBT_push',*dial(PBT,-4),'_twin','p21live',S,(436,201),S,
            '!EXIT',S,'!EXIT',S,*RELOAD,*hold('TWIN_PBT_push'),S,FILTER,
            (282,235),S,DEF,S,'_def',(436,159),S,'!EXIT',S,
            tests=[dict(fil=2,nominal=2400),dict(fil=3,nominal=1800),
             {'fil':'3','if':1,'guard':1},dict(nominal=2100,width=2100,bw=1,hz=7072400),
             dict(pbt1=150,pbt2=-100,width=1850,shift=25,select=2,low=600,high=2450),
             dict(soft=1),{'if':1,'bw':0},{'if':0,'guard':0},
             dict(nominal=2100,pbt1=150,pbt2=-100,width=1850,shift=25,soft=1,fil=3),
             dict(pbt1=0,pbt2=0,width=2100,shift=0),dict(nominal=2100),
             dict(nominal=1800,width=1800,soft=1),dict(soft=0),dict(guard=0)])
        run('ssb',usb,FIL,FIL,'_fil1',S,*dial(PBT,-4),S,FIL,S,FILTER,BW,*dial(MAIN,-76),S,
            *dial(MAIN,-4),S,*dial(MAIN,-40),S,'_bpf',*dial(MAIN,4),S,
            *dial(MAIN,256),S,'_wide',*dial(PBT,4),S,*dial(MAIN,-4),S,
            '!EXIT','!EXIT',S,*RELOAD,tests=[
                dict(fil=1,nominal=3000),dict(width=2900,shift=-50,pbt1=-100),
                dict(fil=2,nominal=2400,pbt1=0),dict(width=500),dict(width=450),
                dict(width=50),dict(width=100),dict(width=3600),dict(pbt1=100),
                dict(pbt1=0,width=3500),dict(width=3500,guard=0),dict(width=3500)])
        for label,mode,maximum,defaults in [('lsb','LSB',3600,(3000,2400,1800)),
            ('cw','CW',3600,(1200,500,250)),('cwr','CW-R',3600,(1200,500,250)),
            ('rtty','RTTY',2700,(2400,500,250)),('rttyr','RTTY-R',2700,(2400,500,250)),
            ('am','AM',10000,(9000,6000,3000))]:
            step=200 if mode=='AM' else 50
            run('variable-'+label,'7072400 '+mode,FIL,S,FIL,S,FIL,S,FILTER,BW,
                *dial(MAIN,-400),S,*dial(MAIN,400),S,*dial(PBT,2),S,'_'+label,
                *hold('TWIN_PBT_push'),S,DEF,S,'!EXIT','!EXIT',S,
                tests=[dict(fil=3,nominal=defaults[2]),dict(fil=1,nominal=defaults[0]),
                    dict(fil=2,nominal=defaults[1]),dict(width=step),dict(width=maximum),
                    dict(pbt1=step,pbt2=0,shift=step//2,width=maximum-step),
                    dict(pbt1=0,shift=0,width=maximum),dict(width=defaults[1]),dict(guard=int(mode=="CW-R"))])
        for label,mode in [('fm','FM'),('dstar','DV')]:
            run('fixed-'+label,'145500000 '+mode,S,FIL,S,FILTER,BW,*dial(PBT,6),S,
                '_fixed-'+label,(350,195),S,'!EXIT',S,*RELOAD,FIL,S,tests=[
                    dict(fil=1,nominal=15000),dict(fil=2,nominal=10000),
                    dict(width=10000,pbt1=0,pbt2=0,bw=0,guard=1),dict(width=7000,fil=3),
                    dict(guard=int(mode=="DV")),dict(fil=3,nominal=7000),dict(fil=1,width=15000)])
        run('twin-centred',usb,FILTER,*dial(PBT,4),'!TWIN_PBT_push',*dial(PBT,4),'_sft',S,
            *hold('TWIN_PBT_push'),S,'!EXIT',*RELOAD,
            tests=[dict(width=2400,shift=100,pbt1=100,pbt2=100),
                   dict(width=2400,shift=0,pbt1=0,pbt2=0),dict(pbt1=0,pbt2=0,shift=0)])
        run('am-pbt','7100000 AM',FILTER,*dial(PBT,4),'!TWIN_PBT_push',*dial(PBT,-2),'_am-pbt',S,
            '!EXIT',*RELOAD,tests=[dict(low=-2600,high=2800,shift=100,pbt1=400,pbt2=-200,width=5400)]*2)
        actions=[S]
        for i in range(loops):
            actions.extend([*FUNC,EDIT,*dial(MULTI,-12),'!EXIT','!EXIT',FILTER,'!EXIT',S])
        states=run('cycles',fm,*actions,tests=[dict(guard=0,offset=0,func=0,stored=5000000,hz=439540000)]*(loops+1))
        assert all(r['free']==states[0]['free'] for r in states[1:])
    print('PASS %d front-panel scenarios, %d fitted screens, %d sampled states, %d field checks.'%tuple(counts))
    print('No RF. %d open/cancel/return cycles per language.'%loops)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--loops',type=int,default=10)
    args=parser.parse_args()
    if not __debug__ or args.loops<1: raise SystemExit('Enable assertions and run at least one cycle.')
    args.out.mkdir(exist_ok=False,parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        check(args.package.resolve(),args.out.resolve(),Path(tmp),args.loops)

if __name__=='__main__':
    main()
