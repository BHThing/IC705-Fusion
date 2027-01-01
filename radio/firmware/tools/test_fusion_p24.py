#!/usr/bin/env python3
"""On-card indoor UI regression. Synthetic clock and orbit files, no PTT."""
import argparse, os, re, shutil, subprocess, tempfile
from pathlib import Path
from PIL import Image
from test_fusion_p21 import digits, MANUAL, REVIEW, SELECT, LIVE, CAPTURE
from test_fusion_p22 import STAMP, FW, SIM

def exercise(sd, out):
    out.mkdir(exist_ok=True,parents=True)
    stats=[0,0,0]
    def run(lang,case,steps,answers,sat=False):
        root=lang+'-'+case
        names=[]
        script=['sub J',STAMP,'radio '+('145520000 FM' if sat else '14074000 USB'),'wait 3200']
        for op in steps:
            if isinstance(op,tuple): script+=['ui touch %d %d'%op,'wait 340']
            elif op=='?': script+=['p24ref','p21live','p2state']
            elif op.startswith('_'):
                names.append(lang+'-'+op[1:]+'.png')
                script+=['shot '+names[-1],'fit text']
            elif op.startswith('!'): script+=['ui key '+op[1:],'wait 340']
            else: script.append(op)
        seq=out/(root+'.sim')
        seq.write_text('\n'.join(script)+'\n')
        p=subprocess.run([SIM/'shackbox-card','-o',out,'-c',sd,*(['-l'] if lang=='zh' else []),seq],
            env=dict(os.environ,FUSION_TRACE='1'),cwd=FW,text=True,capture_output=True,timeout=240)
        log=p.stdout+'\n'+p.stderr
        (out/(root+'.log')).write_text(log)
        assert not p.returncode and log.count("fit: 0 faults")==len(names),(root,log[-800:])
        assert not any(tag in log for tag in ('TX=1','on_air=1','handover ','faults = 1','bad command')),root
        for n in names:
            with Image.open(out/n) as im: assert im.size==(480,272) and len(im.getcolors(65536))>7
        lines=[dict(re.findall(r"(\w+)=(\S+)",s)) for s in log.splitlines() if s.startswith('P24 ')]
        health=[s for s in log.splitlines() if s.startswith('Fusion sync:')]
        assert len(lines)==len(answers)==len(health),(root,lines,health)
        for i,answer in enumerate(answers):
            rec=lines[i]
            assert 'grid=' not in health[i] and 'qso=0' in health[i] and len(health[i])<159
            for k,v in answer.items():
                assert rec[k]==str(v),(root,i,k,v,rec)
            stats[2]+=len(answer)
            if int(rec['precision'])==2: assert 0<=int(rec['ms'])<86400000
            if int(rec['precision']) in (0,3,4,5): assert rec['ms']=='-1'
            if rec['tuning']=='1':
                assert 'track=2' in health[i] and int(rec['down'])==436795000,rec
                assert abs(int(rec['heard'])-int(rec['hz']))<=250 and int(rec['hz'])!=145520000,rec
        stats[0]+=1
        stats[1]+=len(names)
        print(root,len(names),'screens',len(lines),'snapshots',flush=True)
        return lines
    pos=['!MENU',(263,245),(153,175),(358,248)]
    leave=['!EXIT','!EXIT','!EXIT']
    off=['gps off','wait 5000']
    enter=[(39,38),(425,182)]
    ntp='p24ntp 1797432420 475 42 0'
    orbit=['!MENU',(51,245),(333,78),'wait 2900']
    track=[(438,21),'wait 1600']
    captured=['pos 35.68 139.76','wait 1200',*pos,CAPTURE,SELECT,'wait 420',LIVE,
              'wait 420','p21reload',*leave,*off]
    indoor=[*off,*pos,MANUAL,*digits('51.4779'),(199,176),*digits('0.0015'),REVIEW,SELECT,
            'wait 470','p21reload','_manual-site',*leave]
    for lang in ('zh','en'):
        base=dict(precision=2,grid='PM95',loc=3)
        run(lang,'saved',[*captured,*enter,'_no-sync','?',ntp,'wait 850','_ntp-ft8','?',
            (442,205),'_ready','!EXIT',(151,20),'_ntp-ft4','?',(218,22),'_jt65','?',
            (84,21),'p23sample manual 1797432440','wait 360','_manual-clock','?'],
            [dict(precision=0,grid='PM95',loc=3),dict(base,ft=0),dict(base,ft=1),
             dict(ft=2,precision=0),dict(ft=0,precision=5)])
        run(lang,'manual-site',[*indoor,ntp,*enter,'_ft-fixed','?',
            'gps on','pos 40 116','wait 2100','_ft-pinned','?'],
            [dict(precision=2,loc=2,grid='IO91'),dict(loc=2,grid='IO91')])
        rows=run(lang,'track',[*indoor,ntp,*orbit,'_sat-ready','?',*track,'_sat-active','?',
            'wait 16000','_sat-later','?',(275,128),'wait 1100','_sat-switched','?',
            '!EXIT','wait 600','?'],[
            dict(satclock=2,site=3,preview=0,track=0,hz=145520000),
            dict(satclock=2,site=3,track=1,tuning=1),
            dict(satclock=2,track=1,tuning=1),dict(track=0,tuning=0),dict(track=0,tuning=0)],True)
        assert rows[1]['hz']!=rows[2]['hz'] and rows[2]['hz']==rows[3]['hz']==rows[4]['hz'],rows
        for case,sample,kind,preview in [('delay','p24ntp 1797432420 200 401 0',3,1),
                ('aged','p24ntp 1797430620 200 45 1800000',4,3),
                ('manual','p23sample manual 1797432420',5,2)]:
            run(lang,case,[*off,*pos,MANUAL,*digits('51.4779'),(199,176),*digits('0.0015'),
                REVIEW,SELECT,'wait 450',*leave,sample,*orbit,*track,'_sat-'+case,'?'],
                [dict(satclock=kind,preview=preview,track=0,tuning=0,hz=145520000)],True)
        run(lang,'expiry',[*captured,'p24ntp 1797430620 0 42 1797500',*enter,'?',
            'wait 3300','_expired','?',(443,206),'_expired-time'],
            [dict(precision=2),dict(precision=4,ms=-1)])
    print('P2.4 indoor UI: %d cases, %d screens, %d value checks; no RF'%tuple(stats))

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--package',type=Path,required=True)
    ap.add_argument('--out',type=Path,required=True)
    opt=ap.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        sd=Path(temp)/'sd'
        shutil.copytree(opt.package/'IC-705',sd/'IC-705')
        shutil.copytree(FW/'sim/card/IC-705/SAT',sd/'IC-705/SAT')
        (sd/'SHACKBOX/CONFIG').mkdir(parents=True,exist_ok=True)
        exercise(sd,opt.out.resolve())
