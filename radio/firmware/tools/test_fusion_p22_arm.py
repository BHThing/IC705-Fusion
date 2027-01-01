#!/usr/bin/env python3
"""Run the shipped ARM binaries through the WFI or internal reset boundary.
No hardware, boot ROM or vendor code. Model the keyed registers and clock,
including rejected writes. Reaching either boundary cannot prove charging.
"""
import argparse
import struct
from pathlib import Path
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, arm_const as a
import test_target_language as target

A = target.REGS
PC, LR, SP = a.UC_ARM_REG_PC, a.UC_ARM_REG_LR, a.UC_ARM_REG_SP
KEY, LED, RADIO, SD, STBY = 0xFCFE3220, 0xFCFE3128, 0xFCFE301C, 0xFCFE302C, 0xFCFE0020
PM7, PMC7, PIBC7, PIPC7, PPR7 = 0xFCFE331C,0xFCFE341C,0xFCFE701C,0xFCFE721C,0xFCFE321C
DSCTR, DSSSR, DSESR, DSFR = 0xfcff1802,0xfcff1804,0xfcff1806,0xfcff1808
GIC, PL310 = 0xe8202000,0x3fffff80
KEY_WAKE, DC_WAKE = 0x0400, 8
CTRL, CNT, RESET = 0xfcfe0000,0xfcfe0002,0xfcfe0004
TO_RESET={'connected','late','stale','wrap','connected-i2c-failure'}
TO_SLEEP={'normal','i2c-failure','bounce','unplug','new-key','key-stuck','wovf-stuck',
          'ctrl-denied','cnt-denied','reset-denied','tme-denied','timeout',
          'lost-at-arm','lost-during','press-during','clock-stopped'}



def exercise(case="normal", resume=None, name="APP"):
    assert case in TO_RESET | TO_SLEEP
    with_dc=case not in ('normal','late','i2c-failure')
    image=resume or target.Image(name)
    cpu=image.cpu
    for base,size in [(0xfcfe0000,0x20000),(0xe8200000,0x2000 if resume else 0x3000),(0x3ffff000,4096)]:
        cpu.mem_map(base,size)
    base,length=image.addr['power_off'],image.sizes['power_off']
    dcbase,dcsize=image.addr['dc_handoff'],image.sizes['dc_handoff']
    def set16(addr,n):
        image.put(addr,struct.pack('<H',n))
    def rd(addr,n=2):
        return int.from_bytes(image.get(addr,n),'little')
    def hook(what,cb):
        addr=image.addr[what] if isinstance(what,str) else what
        cpu.hook_add(UC_HOOK_CODE,cb,begin=addr,end=addr)
    def ret(v=0):
        cpu.reg_write(A[0],v)
        cpu.reg_write(PC,cpu.reg_read(LR))
    def stub(label):
        def fn(c,pc,n,_):
            history.append(label)
            ret()
        return fn
    history=[]
    # Pending POWER and USB in DSFR, opposite edges and the wrong port
    # mux deliberately left over. Check for an actual reconfiguration.
    for addr,val in ((KEY,128),(PPR7,0 if with_dc else 256),
                     (SD,8),(RADIO,0x8200),(PMC7,0x1100),(PIPC7,0x4100),
                     (PIBC7,2),(PM7,4),(DSSSR,0x2000),(DSESR,0x2418),
                     (DSFR,0x2400),(DSCTR,0xc0),(GIC,1)):
        set16(addr,val)
    if name=='APP' and not resume:
        for level,want in ((0x100,0),(0,1),(0x100,0)):
            set16(PPR7,level)
            assert image.call("power_dc_present")==want
        set16(PPR7,0 if with_dc else 256)
    events=[]
    actions=[]
    counters={'time':0,'sense':0,'start':None,'clear':0,'reset':0,'tried':0,'seen':0}
    regs={CTRL:0x5f, CNT:0xaa, RESET:0x9f if case in ('stale','wovf-stuck') else 0x1f}
    # The real instruction stream uses the cycle counter. Advance 100 us
    # per read and model overflow after the nominal 256 full input periods.
    def tick(c,pc,n,_):
        r=(image.integers(pc)[0]>>12)&15
        assert r<13
        if case!='clock-stopped': counters['time']+=600
        stamp=counters['time']
        c.reg_write(a.UC_ARM_REG_R0+r,(stamp+(0xffff5000 if case=='wrap' else 0))&0xffffffff)
        c.reg_write(PC,pc+4)
        if regs[CTRL]&0x20 and stamp-counters['start']>=196608 and case!='timeout':
            assert regs[RESET]==0x5f and regs[CTRL]==0x7e and regs[CNT]==0
            assert case in TO_RESET and counters['sense']>10 and counters['start']>=96000
            assert rd(DSFR)==0 and not rd(PPR7)&256 and rd(KEY)&128
            counters['reset']+=1
            end(c,'reset')
    tick_sites=[i for i in range(dcbase,dcbase+dcsize,4)
                if image.integers(i)[0]&0xffff0fff==0xee190f1d]
    assert len(tick_sites)>=2
    for i in tick_sites:
        hook(i,tick)
    def mmio(c,kind,address,size,value,_):
        if address==LED:
            assert size==4 and value==0x00200000, "no synthetic charge lamp"
            history.append('lamp-off')
        if address in (STBY,DSCTR,DSSSR,DSESR,DSFR,GIC,PL310):
            events.append(('w',address,value))
            if address==DSFR and case=='late': set16(PPR7,0)
        if address in regs:
            assert rd(DSCTR,1)==0 and rd(GIC,4)==0 and not rd(RADIO)&0x8000
            assert size==2 and history[-1]=='wdt_stop'
            assert c.reg_read(a.UC_ARM_REG_CPSR)&0xc0==0xc0
            actions.append((address,value))
            if address==CTRL:
                assert value in (0xA55E,0xA57E)
                if value==0xA57E:
                    counters['tried']+=1
                    assert regs[RESET]==0x5f and regs[CNT]==0 and regs[CTRL]==0x5e
                    assert counters['start'] is None and not rd(PPR7)&256
                    assert rd(KEY)&128 and rd(DSFR)==0
                    counters['start']=counters['time']
                    if case=='tme-denied': return
                if case!='ctrl-denied': regs[CTRL]=value&255
            elif address==CNT:
                assert value==0x5a00 and not regs[CTRL]&0x20 and regs[RESET]==0x1f
                if case!='cnt-denied': regs[CNT]=0
            elif value==0xa500:
                assert counters['seen'] and regs[RESET]==0x9f
                if case!='wovf-stuck': regs[RESET]&=0x7f
                counters['clear']+=1
            else:
                assert value in (0x5a1f,0x5a5f)
                if value==0x5a5f and case=='reset-denied': return
                if value==0x5a5f and case=='lost-at-arm': set16(PPR7,256)
                regs[RESET]=(regs[RESET]&0x80)|(value&0x7f)
        assert address!=PPR7
    def read(c,kind,address,size,value,_):
        if address in regs:
            assert size==1
            if address==RESET and regs[address]&0x80: counters['seen']=1
            image.put(address,bytes([regs[address]]))
        if address==PPR7:
            assert rd(DSSSR)==0x408 and rd(GIC,4)==0
            counters['sense']+=1
            if (case=='unplug' and counters['sense']==8 or
                case=='bounce' and counters['sense']==2 or
                case=='lost-during' and counters['start'] is not None and
                counters['time']-counters['start']>=24000):
                set16(PPR7,256)
        if address==DSFR and case=='key-stuck' and ('w',DSFR,0) in events:
            set16(DSFR,0x400)
        if address in (STBY,DSCTR,DSSSR,DSESR,DSFR,GIC,PL310):
            events.append(('r',address,rd(address,size)))
    for kind,cb in ((UC_HOOK_MEM_WRITE,mmio),(UC_HOOK_MEM_READ,read)):
        for lo,hi in ((0xfcfe0000,0xfcffffff),(GIC,GIC),(PL310,PL310)):
            cpu.hook_add(kind,cb,begin=lo,end=hi)
    for label in ('radio_tx_force_off','lcd_off','wdt_stop'):
        hook(label,stub(label))
    polls=[]
    def key(c,kind,address,size,value,_):
        polls.append(1)
        if len(polls)<=4:
            assert rd(RADIO)&0x8000 and rd(SD)&8
            set16(KEY,0)
        elif (case=='new-key' and len(polls)>7 or
              case=='press-during' and counters['start'] is not None):
            set16(KEY,0)
        else: set16(KEY,128)
    cpu.hook_add(UC_HOOK_MEM_READ,key,begin=KEY,end=KEY)
    def end(c,reason):
        assert c.reg_read(a.UC_ARM_REG_CPSR)&0xc0==0xc0
        assert rd(STBY,1)==0xc0 and rd(DSCTR,1)==0
        assert rd(DSSSR)==KEY_WAKE|DC_WAKE and rd(DSESR)==0x2010
        assert rd(DSFR)==(0x400 if case=='key-stuck' else 0)
        assert rd(GIC,4)==0 and rd(PL310,4)==1
        assert rd(PM7)==0x104 and rd(PIBC7)==0x102
        assert rd(PMC7)==0x1000 and rd(PIPC7)==0x4000
        assert rd(SD)&8==0 and rd(RADIO)==0x200 and len(polls)>=5
        assert counters['sense']>=1
        written=[a for what,a,_ in events if what=='w']
        assert written==[PL310,DSCTR,DSSSR,DSESR,STBY,DSFR,GIC],events
        for i,(what,addr,v) in enumerate(events):
            if what=='w':
                want=0x400 if case=='key-stuck' and addr==DSFR else v
                assert events[i+1]==('r',addr,want),events
                if addr==DSFR: assert events[i-1]==('r',DSFR,0x2400)
        assert counters['clear']==int(case in ('stale','wovf-stuck'))
        assert counters['tried']==int(case in TO_RESET|{'tme-denied','lost-during','press-during','timeout'})
        if reason=='deep':
            assert not regs[CTRL]&0x20 and not regs[RESET]&0x40
            assert not counters['reset'] and case in TO_SLEEP
            if case in ('normal','i2c-failure','unplug','bounce','clock-stopped','new-key','key-stuck'):
                assert not actions,actions
            if case=='timeout': assert counters['time']-counters['start']>=480000
            if counters['tried']: assert actions[-2:]==[(CTRL,0xa55e),(RESET,0x5a1f)]
        else:
            assert counters['reset']==1 and actions[-3:]==[(CNT,0x5a00),(RESET,0x5a5f),(CTRL,0xa57e)]
        history.append(reason)
        c.emu_stop()
    wfi,=[addr for addr in range(base,base+length,4) if image.integers(addr)[0]==0xe320f003]
    hook(wfi,lambda c,*_:end(c,'deep'))
    final=['radio_tx_force_off','lcd_off','wdt_stop','reset' if case in TO_RESET else 'deep']
    if not resume:
        cpu.reg_write(SP,target.STACK)
        cpu.emu_start(base,target.RETURN,count=30000000)
        assert history==final,(name,history)
    else:
        expected=[
            'tx_leave_for_good','gps_off_wait','bt_off_wait','hotspot_off_wait',
            'wifi_off_wait','upd_run_off_wait','vTaskSuspendAll','radio_tx_force_off',
            'charger_switch_off','lamp-off','watchdog_stop','remote_busy','upd_working',
            'settings_save','wifi_file_poll','p2_bank_flush','memory_flush',
            'mpad_flush','dtmf_flush','rec_flush','pic_flush','track_card_flush',
            'upd_run_leaving','log_write','log_card_save_all','usb_stop',
        ]
        for label in expected:
            if label=='charger_switch_off':
                hook(label,lambda *_: history.append('charger_switch_off'))
            elif label not in ('radio_tx_force_off','lamp-off'):
                hook(label,stub(label))
        # Run the real charger_switch_off but emulate transaction results.
        # The companion wire test goes down to individual SCL and SDA edges.
        charger_regs={0:0x060e,2:192}
        writes=[]
        def bus(c,pc,n,_):
            bus,dev,buf,size=(c.reg_read(i) for i in A)
            assert bus==image.addr['i2c_riic1'] and dev==0x6B
            key=image.get(buf,1)[0]
            if pc==image.addr['i2c_read']:
                assert size==1
                dst,length=image.integers(c.reg_read(SP),2)
                assert length==2 and key in charger_regs
                set16(dst,charger_regs[key])
            else:
                value=rd(buf+1)
                assert size==3 and (key,value) in ((0,0x860f),(2,0))
                writes.append((key,value))
                if case.endswith('i2c-failure'): return ret(0xffffffff)
                charger_regs[key]=value
            ret()
        hook('i2c_read',bus)
        hook('i2c_write',bus)
        fb=0x20800000
        image.put(fb,b'\x11'*(480*272*2))
        cpu.emu_start(image.addr['app_switch_off'],target.RETURN,count=7000000)
        assert not any(image.get(fb,480*272*2))
        assert writes==[(0,0x860f),(2,0)]*(3 if case.endswith('i2c-failure') else 1),writes
        assert history==expected+final,history
    print(name,case,final[-1],'| POWER+DC 0408 falling | attempts',counters['tried'],flush=True)



def coordinates():
    img=target.Image("APP")
    p=target.MEM
    for text,lon,neg,value in [("116.391234",1,0,116391234), ("0.000001",0,1,-1),
                               ("90",0,1,-90000000),("180.000000",1,1,-180000000),
                               ("0",0,0,0),("180.000001",1,1,None),("90.1",0,0,None),
                               (".",0,0,None),("12.3456789",0,0,None)]:
        img.put(p,text.encode()+b"\0")
        img.put(p+32,b'\x5a'*4)
        assert img.call('p2_coord_parse',p,lon,neg,p+32)==int(value is not None)
        assert struct.unpack('<i',img.get(p+32,4))[0]==(value if value is not None else 0x5a5a5a5a)
    for lat,lon,grid in [(0,0,'JJ00aa'),(90000000,180000000,'RR99xx'),
                         (-90000000,-180000000,'AA00aa'),(40000000,116000000,'ON80aa')]:
        img.call('p2_coord_grid',lat,lon,p)
        assert img.string(p)==grid
    # Pass a saved site and a distinct live position into the real ARM policy.
    img.put(p,struct.pack("<iiiBBH",-12340000,112000000,0,2,90,0x7051))
    img.put(p+32,struct.pack("<iiiBBH",40800000,-38000000,4,1,0,0x7051))
    assert img.call("p2_place_choose",p,p+32,p+64)==2
    assert img.get(p,16)==img.get(p+64,16)
    img.put(p+13,b'\0')
    assert img.call("p2_place_choose",p,p+32,p+64)==1
    assert img.get(p+32,16)==img.get(p+64,16)
    print("ARM coordinate parsing, limits, grid and source selection passed",flush=True)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd",type=Path,required=True)
    target.SD=parser.parse_args().sd.resolve()
    coordinates()
    if not __debug__: raise SystemExit('Run tests with assertions enabled')
    for scenario in sorted(TO_RESET|TO_SLEEP):
        exercise(scenario)
    names=sorted(p.stem for p in (target.SD/'IC-705/APPS').glob('*.BIN'))
    assert len(names)==42
    for name in names:
        exercise(name=name)
        exercise("connected",name=name)
    print("PASS 43 ARM payloads, both paths,",len(TO_RESET|TO_SLEEP),"main cases. Simulated WFI/reset only.")
