#!/usr/bin/env python3
"""P2.6 panel and map acceptance. In-memory FAT, LVGL, real Rust O7M.
Synthetic frames and APRS-IS peer, no live socket, hardware or RF output.
"""
from pathlib import Path
import tempfile,subprocess,re,json,os,shutil,argparse
from PIL import Image
from test_fusion_ui import FW,SIM,STAMP
from p25_fixture import make
BIND=['!QUICK',(186,71),(96,176),(110,60)]
ASK=(360,226)
NO=(104,222)
BACK=(406,245)
SAMPLE=[
'p25rx RF BG1XYZ-9>APRS,WIDE1-1:!4000.80N/11558.20E>Mobile station',
'p25rx RF BH1ABC-3>APRS:!3959.15N/11601.60E_012/008g016t046',
'p25rx RF BI1TST-1>APRS::BI1QSO-7 :HELLO FROM TEST{01',
'p25rx RF BG1ABC-7>APRS:!4000.94N/11601.46E&IGATE TEST RF',
'p25rx IS JA1SIM>APRS,qAC,TEST:!3959.20N/11557.75E[TEST IS','wait 1000']
def typing(s,digits=False):
    if digits:
        return [(60+(i%3)*84,83+48*(i//3)) for i in ('123456789-0'.index(c) for c in s)]+[(309,90)]
    return [(142,240) if i==39 else (39+(i%10)*45,80+40*(i//10)) for i in
            ('1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM-< '.index(c) for c in s)]+[(320,237)]
LOGIN=[*BIND,(332,180),(109,54),*typing('BI1QSO-7')]
PASS=[(350,55),*typing('12345',True)]
DIAL=['ui dial MULTI 3','wait 140','ui dial MULTI 1','wait 330']
TRACE=['p25state','p2state']
def check(base,output):
    output.mkdir(parents=True,exist_ok=True)
    total=[]
    with tempfile.TemporaryDirectory() as name:
        work=Path(name);sd=work/'sd';nomap=work/'empty'
        for card in (sd,nomap):
            (card/'IC-705').mkdir(parents=True)
            for x in ('LANG.FNT','LANG.TXT'):
                if (base/'IC-705'/x).is_file(): shutil.copyfile(base/'IC-705'/x,card/'IC-705'/x)
        (sd/'SHACKBOX/MAPS').mkdir(parents=True)
        road=make(work/'demo',FW.parent/'target/release/mapbake')
        assert road.stat().st_size%512!=0,'must exercise a short final sector'
        shutil.copyfile(road,sd/'SHACKBOX/MAPS/DEMO.O7M')
        for lang in ('zh','en'):
            def run(tag,steps,expected,channel='144640000 FM',card=sd):
                shot=[];s=['sub J',STAMP,'radio '+channel,'busy 147000000','wait 3200']
                for a in steps:
                    if isinstance(a,tuple):
                        s+=['ui touch '+' '.join(str(v) for v in a),'wait %d'%(350+(a[2] if len(a)>2 else 0))]
                    elif a[0]=='!':s+=['ui key '+a[1:],'wait 340']
                    elif a=='?':s+=TRACE
                    elif a[0]=='_':
                        shot.append(lang+'-'+a[1:]+'.png');s+=['shot '+shot[-1],'fit text']
                    else:s.append(a)
                seq=output/(lang+'-'+tag+'.sim'); seq.write_text('\n'.join(s)+'\n')
                env={k:v for k,v in os.environ.items() if not k.startswith('FUSION_')}
                env['FUSION_TRACE']='1'
                result=subprocess.run([SIM/'shackbox-card','-o',output,'-c',card,
                                      *(['-l'] if lang=='zh' else []),seq],env=env,cwd=FW,
                                      capture_output=True,text=True,timeout=140)
                log=result.stdout+'\n'+result.stderr
                seq.with_suffix('.log').write_text(log)
                assert not result.returncode and log.count('fit: 0 faults')==len(shot),(tag,[x for x in log.splitlines() if x.startswith('fit:') and 'fit: 0' not in x],log[-240:])
                for n in shot:
                    with Image.open(output/n) as im: assert im.size==(480,272) and len(im.getcolors(65536))>7
                assert not any(key in log for key in ('TX=1','on_air=1','handover ','bad command','12345 vers','12345\n')),tag
                rows=[]
                for l in log.splitlines():
                    if l.startswith('P25 '):rows.append(dict(re.findall(r"(\w+)=(\S+)",l)))
                    if l.startswith(('P25MAP ','P26 ')):rows[-1].update(re.findall(r"(\w+)=(\S+)",l))
                    if l.startswith('Fusion boot='):
                        rows[-1]['hz']=l.split('TX=0 ')[1].split(' ')[0]
                assert len(rows)==len(expected),(tag,rows)
                for data,want in zip(rows,expected):
                    for key,v in want.items():
                        assert data.get(key)==str(v),(lang,tag,key,v,data)
                total.append(dict(lang=lang,test=tag,frames=len(shot),checks=sum(len(v) for v in expected)))
                return rows
            run('entry',['_home','!QUICK','_quick','?',*DIAL,'!MULTI_push','_empty-stations','?',
                '!EXIT','?','!QUICK',(446,171),'wait 370','_quick-2','!MULTI_push','_empty-messages',
                '!EXIT','!QUICK',(171,185),'_map-grid','?','!EXIT','?'],[
                dict(page='QUICK',rx=0),dict(page='APRS',rf=0),dict(page='none'),
                dict(page='MAP',map=0,hz=144640000),dict(page='none')],card=nomap)
            run('function',['!FUNCTION','_func1',(274,232),'_func2',(328,164),'_func-setup','?','!EXIT',
                '!FUNCTION',(274,232),(423,164),'_func-gate','?','!EXIT','?'],[
                dict(page='APRS',rx=0),dict(page='APRS',phase=0),dict(page='none',hz=144640000)])
            run('list', [*BIND,'_binding','?',*SAMPLE,(230,16),'_rx','?',(121,63),'_detail',
                (66,244),'_raw','!EXIT','_list-back',(303,22),'_stations',(290,19),'_bycall',(290,19),
                '_bydistance',(434,15),(434,15),'_weather',(434,15),'_objects',(434,15),
                (180,18),'_is',(180,18),'_combined','!EXIT','!EXIT','?'],[
                dict(rx=1,bind=144640000,watch=1,manual=0),dict(rx=1,watch=1,**{'is':1}),dict(page='none')])
            run('focus', [*BIND,*SAMPLE,(233,16),(115,56),(164,246),'wait 650','_target','?',
                (449,180),'wait 410','_follow','?',*DIAL,'_highlight','?'],[
                dict(follow=0,focus='BG1ABC-7',map=1),dict(follow=1,view='40000000,116000000',map=1),
                dict(follow=1,hz=144640000)])
            rows=run('map', [*BIND,*SAMPLE,(435,22),'wait 520','_map','?','ui dial MAIN 4',
                'wait 420','_zoom','?',(450,183,680),'_pad','?',(451,132),'wait 520','_pan','?',
                (172,74),'?', 'ui touch down 208 178','wait 80','ui touch move 182 154','wait 80',
                'ui touch up 182 154','wait 520','_drag','?','!EXIT','!QUICK',(162,182),'wait 540',
                '_resume','?',(449,185),'wait 450','?',(450,136),'wait 350','?',
                '!MULTI_push','_help','!EXIT','!EXIT','?'],[
                dict(mpp=60,marks=4,me=1,map=1),dict(mpp=30),dict(pad=1),dict(pad=1,follow=0),
                dict(pad=0),dict(follow=0),dict(follow=0),dict(view='40000000,116000000',follow=1),
                dict(mpp=60),dict(page='none')])
            assert rows[3]['view']!=rows[5]['view']==rows[6]['view']
            assert all(x['hz']=='144640000' for x in rows)
            run('monitor', [*BIND,'!EXIT','!EXIT','_ap-home','radio 144800000 FM','wait 700','?',
                '!QUICK',(173,239),(205,20),'_paused','!EXIT','!EXIT','radio 144640000 FM',
                'wait 500','?','radio 14200000 USB','wait 670','_usb','!QUICK','_usb-quick','?'],[
                dict(watch=0,bind=144640000),dict(watch=1),dict(watch=0,hz=14200000,page='QUICK')])
            run('readonly',[*LOGIN,'p25wifi 1',(335,128),'_connect',NO,'?',(335,128),ASK,
                'wait 850','_readonly','?',(92,184),'_noverify','?','wait 1800',(347,127),'?'],[
                dict(phase=0),dict(phase=5,**{'pass':0}),dict(relay=0),dict(phase=0,relay=0)])
            run('denied',[*LOGIN,*PASS,'p25wifi 2',(336,127),ASK,'wait 1040','_denied','?',
                *PASS,'p25wifi 3',(355,119),ASK,'wait 940','_retry','?','p25wifi 1',(172,246),ASK,
                'wait 920','_verified','?'],[dict(phase=7,**{'pass':0}),dict(phase=8),dict(phase=6)])

            run('network',[*LOGIN,*PASS,(330,178),'_nearby',ASK,'?',(327,118),ASK,'wait 870','_network-waiting','?',
                'p25wifi 1','wait 850',(117,189),'_igate-confirm',ASK,'_igate','?',
                'p25rx RF W8SRC>APRS:>TEST','wait 600','p25rx RF W8SRC>APRS,WIDE1-1*:>TEST',
                'p25rx RF W8BAD>APRS,NOGATE:>TEST','wait 1310','?',(302,247),'_services',
                (88,121),*typing('125',True),'?',(343,129),'_post',ASK,'wait 870','_posted','?',
                (105,187),'_auto',ASK,'?',(103,185),(312,166),'_auto30',ASK,'?',
                (105,187),(59,167),'_auto-off',ASK,'?',(345,184),'_forgot','?'],[
                dict(nearby=1,phase=0),dict(phase=1),dict(phase=6,relay=1),
                dict(dup=2),dict(km=125),dict(posts=1),dict(auto=10),dict(auto=30),dict(auto=0),dict(phase=0,auto=0,relay=0,nearby=0,**{'pass':0})])
            run('rf',[*BIND,(117,119),'_manual-confirm',NO,'?',(108,115),ASK,'_armed','?',
                (294,235),(116,55),*typing('BI1QSO-7'),'_beacon','busy all','wait 520',(291,243),'_busy',
                'wait 1850','busy 147000000','wait 410',(295,244),'_beacon-confirm',NO,'?',
                (299,246),ASK,'wait 470','_legacy','?',(343,35),'_panel-link','?'],[
                dict(manual=0),dict(manual=1),dict(page='APRS',hz=144640000),dict(page='APRS',viewid='closed'),dict(page='APRS',viewid='igate')])
            run('message',[*BIND,(119,112),ASK,(153,248),*SAMPLE,'_messages',(116,64),'_letter',(299,241),
                '_reply',(108,51),*typing('BI1QSO-7'),(271,152),*typing('TEST 01'),'_draft',(305,241),
                '_msg-confirm','?',NO,'!EXIT','!EXIT',(302,21),'_new','?'],[dict(viewid='ask',textlen=7),dict(page='APRS',manual=1,viewid='compose')])
            identify=[*BIND,(159,241),(308,247),(97,58),*typing('BI1QSO-7')]
            allow=['p26bench 1',*identify,(342,62),ASK]
            exit_home=['!EXIT','!EXIT','!EXIT','!EXIT','wait 920']
            letter='p25rx RF W8TEST-9>APRS::BI1QSO-7 :MEET ON THE HILL AT 1200 UTC{X4'
            remote='p25rx IS K8NET>APRS,TCPIP*,qAC,T2TEST::W8TEST-9 :HELLO{Ab123'
            ack=['p26receipt ack','wait 910']
            draft=[(284,22),(197,95),*typing('W8TEST-9'),(238,146)]
            send=[*typing('TEST 01'),(295,244),ASK,'wait 850']
            run('alert',[*identify,'_msgtools','?',letter,'wait 850','_deferred','?',*exit_home,
                 '_incoming','?','wait 10300','_arrow','?',letter,'wait 1210','?',(431,37),'_reopen','?',
                 '!EXIT','?',(429,38),(80,222),'_alert-detail','?',(185,245),'_unread','?',
                 (116,61),'?',(292,245),'_reply-alert','?'],[
                 dict(viewid='msgtools',ack=0),dict(unread=1,popup=0),dict(page='none',popup=1,unread=1,arrow=11),
                 dict(popup=0,unread=1,arrow=11),dict(popup=0,dupmsg=1,local=1,unread=1),dict(popup=1),
                 dict(popup=0,unread=1),dict(viewid='detail',unread=0),dict(viewid='messages',unread=1),
                 dict(viewid='detail',unread=0),dict(viewid='compose',box=0)])
            run('settings26',[*identify,(174,20),'_alert-options','?',(86,92),(96,196),'_alert-pos','?',
                 '!EXIT',*exit_home,SAMPLE[0],'wait 890','_position-pop','?',letter,'wait 1200','?',
                 '!EXIT','wait 1600','_incoming-two','?',(302,220),'_position-reopen','?',
                 (186,220),'wait 540','_position-map','?'],[
                 dict(viewid='alerts',alert=0),dict(alert=12),dict(loc=1,popup=2),dict(unread=1,popup=2),
                 dict(popup=1,unread=1),dict(popup=2),dict(page='MAP',focus='BG1XYZ-9')])
            run('alert-off',[*identify,(174,20),(392,143),'_no-pop','?','!EXIT',*exit_home,
                SAMPLE[0],letter,'wait 1900','_quiet','?',(423,39),'?',(183,225),'_direct-reply','?'],[
                dict(alert=5),dict(popup=0,unread=1),dict(popup=1),dict(viewid='compose',unread=0,box=0)])
            run('ack',[*allow,(370,125),'_retry-off','?',(371,123),(112,124),'_ack-confirm',ASK,
                '_auto-ack','?',letter,'wait 1000','_ack-sent','?',letter,'wait 1020','?',
                (299,17),'_personal','?',(401,23),'_box-empty','?',*draft,'_keyboard',*send,
                '_waiting','?','p26receipt wrong','wait 820','?',*ack,'_delivered','?',
                '!EXIT','_outbox','?',(114,59),(294,243),'_resend','?',(290,245),ASK,'wait 5250',
                'p26receipt rej','wait 830','_rejected','?'],[
                dict(retry=0),dict(ack=1,retry=1),dict(acks=1),dict(acks=1,dupmsg=1),
                dict(viewid='messages',unread=1),dict(viewid='outbox',box=0),dict(viewid='receipt',tries=1,mstate=1),
                dict(mstate=1),dict(mstate=2,waiting=0),dict(viewid='outbox',box=1),dict(viewid='compose',textlen=7),
                dict(box=2,mstate=3,waiting=0)])
            retry=run('retry26',[*allow,(397,16),*draft,*send,'?','wait 30400','_retrying','?',
                (286,244),'_cancel-dialog',ASK,'_cancelled','?',*ack,'?'],[
                dict(mstate=1,tries=1),dict(mstate=1,tries=2),dict(mstate=5,waiting=0),dict(mstate=5)])
            assert retry[0]['id']==retry[1]['id']!='-'
            run('gate26',[*allow,(176,240),(110,50),*typing('BI1QSO-7'),*PASS,'p25wifi 1',(332,112),ASK,
                'wait 1300','?',(98,182),(389,166),'_gate-two-confirm',ASK,'_gate-two','?',
                'p25rx RF W8TEST-9>APRS:>SEEN','wait 910',remote,'wait 1200','?',
                remote,'p25rx IS K5FAR>APRS,qAC,T2::W7FAR-12 :FAR{1','wait 900',(292,242),
                '_downlink','?',(430,18),(92,183),(245,163),ASK,'_gate-one','?',
                (89,170),(53,161),ASK,'_gate-off','?'],[dict(phase=6),dict(relay=2),
                dict(down=1,up=1),dict(down=1,mfilt=2),dict(relay=1),dict(relay=0)])
            run('locked26',[*identify,(342,62),ASK,(111,121),ASK,'_ack-locked','?',(380,18),*draft,*send,'_mail-locked','?'],
                [dict(ack=0,box=0),dict(viewid='compose',box=0)])
            run('gps',['!MENU',(263,245),(153,175),'_gps',(346,35),'_gps-aprs','?'],[dict(page='APRS',viewid='setup')])
            run('original',['!QUICK','_nonfm','!EXIT','?'],[dict(page='none',hz=14074000)],channel='14074000 USB')
    summary=dict(cases=len(total),frames=sum(t['frames'] for t in total),checks=sum(t['checks'] for t in total),
                 tests=total)
    (output/'p25-results.json').write_text(json.dumps(summary,indent=2)+'\n')
    print('Fusion P2.6 panel:',summary['cases'],'cases,',summary['frames'],'frames,',summary['checks'],'values, no RF')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('sd',type=Path);ap.add_argument('out',type=Path)
    opt=ap.parse_args();check(opt.sd.resolve(),opt.out.resolve())
