#!/usr/bin/env python3
"""Run the shipped ARM binaries through WFI, with simulated hardware only.
No device I/O, boot ROM or vendor code. The optional hand-off starts at
the actual POWER task's decision. Never infer a battery result from WFI.
"""
import argparse
import struct
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, arm_const as a
import test_target_language as target

A = target.REGS
PC, LR, SP = a.UC_ARM_REG_PC, a.UC_ARM_REG_LR, a.UC_ARM_REG_SP
KEY, LED, RADIO, SD, STBY = 0xFCFE3220, 0xFCFE3128, 0xFCFE301C, 0xFCFE302C, 0xFCFE0020
PM7, PMC7, PIBC7, PIPC7, PPR7 = 0xFCFE331C,0xFCFE341C,0xFCFE701C,0xFCFE721C,0xFCFE321C
DSCTR, DSSSR, DSESR, DSFR = 0xfcff1802,0xfcff1804,0xfcff1806,0xfcff1808
GIC, PL310 = 0xe8202000,0x3fffff80
KEY_WAKE, DC_WAKE = 0x0400, 8


def exercise(case="normal", resume=None, name="APP"):
    image=resume or target.Image(name)
    cpu=image.cpu
    for base,size in [(0xfcfe0000,0x20000),(0xe8200000,0x2000 if resume else 0x3000),(0x3ffff000,4096)]:
        cpu.mem_map(base,size)
    # The static Bluetooth power_off is a different symbol.
    elf=target.ROOT / 'firmware/src/build' / ('app' if name=='APP' else 'apps') / (name+'.elf')
    with elf.open('rb') as f:
        sym=ELFFile(f).get_section_by_name('.symtab')
        start,=[s for s in sym.get_symbol_by_name('power_off') if s['st_info']['bind']=='STB_GLOBAL']
        base,length=start['st_value'],start['st_size']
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
    for addr,val in ((KEY,128),(PPR7,0 if case=='connected' else 256),
                     (SD,8),(RADIO,0x8200),(PMC7,0x1100),(PIPC7,0x4100),
                     (PIBC7,2),(PM7,4),(DSSSR,0x2000),(DSESR,0x2418),
                     (DSFR,0x2400),(DSCTR,0xc0),(GIC,1)):
        set16(addr,val)
    if name=='APP' and not resume:
        for level,want in ((0x100,0),(0,1),(0x100,0)):
            set16(PPR7,level)
            assert image.call("power_dc_present")==want
        set16(PPR7,0 if case=='connected' else 256)
    def mmio(c,kind,address,size,value,_):
        if address==LED:
            assert size==4 and value==0x00200000, "no synthetic charge lamp"
            history.append('lamp-off')
        if address in (STBY,DSCTR,DSSSR,DSESR,DSFR,GIC,PL310):
            events.append(('w',address,value))
    events=[]
    def read(c,kind,address,size,value,_):
        if address in (STBY,DSCTR,DSSSR,DSESR,DSFR,GIC,PL310):
            events.append(('r',address,rd(address,size)))
    for kind,cb in ((UC_HOOK_MEM_WRITE,mmio),(UC_HOOK_MEM_READ,read)):
        for lo,hi in ((0xfcfe0000,0xfcffffff),(GIC,GIC),(PL310,PL310)):
            cpu.hook_add(kind,cb,begin=lo,end=hi)
    for label in ('radio_tx_force_off','lcd_off','wdt_stop'):
        hook(label,stub(label))
    # A key held for four polls must be released before rails drop.
    polls=[]
    def key(c,kind,address,size,value,_):
        polls.append(1)
        if len(polls)<=4:
            assert rd(RADIO)&0x8000 and rd(SD)&8
            set16(KEY,0)
        else: set16(KEY,128)
    cpu.hook_add(UC_HOOK_MEM_READ,key,begin=KEY,end=KEY)
    def asleep(c,pc,n,_):
        assert c.reg_read(a.UC_ARM_REG_CPSR)&0xc0==0xc0
        assert rd(STBY,1)==0xc0 and rd(DSCTR,1)==0
        assert rd(DSSSR)==KEY_WAKE|DC_WAKE and rd(DSESR)==0x2010
        assert rd(DSFR)==0 and rd(GIC,4)==0 and rd(PL310,4)==1
        assert rd(PM7)==0x104 and rd(PIBC7)==0x102
        assert rd(PMC7)==0x1000 and rd(PIPC7)==0x4000
        assert rd(SD)&8==0 and rd(RADIO)==0x200 and len(polls)==5
        written=[a for what,a,_ in events if what=='w']
        assert written==[PL310,DSCTR,DSSSR,DSESR,STBY,DSFR,GIC],events
        for i,(what,addr,v) in enumerate(events):
            if what=='w':
                assert events[i+1]==('r',addr,v),events
                if addr==DSFR: assert events[i-1]==('r',DSFR,0x2400)
        history.append('deep')
        c.emu_stop()
    wfi,=[addr for addr in range(base,base+length,4) if image.integers(addr)[0]==0xe320f003]
    hook(wfi,asleep)
    final=['radio_tx_force_off','lcd_off','wdt_stop','deep']
    if not resume:
        cpu.reg_write(SP,target.STACK)
        cpu.emu_start(base,target.RETURN,count=250000)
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
        regs={0:0x060e,2:192}
        writes=[]
        def bus(c,pc,n,_):
            bus,dev,buf,size=(c.reg_read(i) for i in A)
            assert bus==image.addr['i2c_riic1'] and dev==0x6B
            key=image.get(buf,1)[0]
            if pc==image.addr['i2c_read']:
                assert size==1
                dst,length=image.integers(c.reg_read(SP),2)
                assert length==2 and key in regs
                set16(dst,regs[key])
            else:
                value=rd(buf+1)
                assert size==3 and (key,value) in ((0,0x860f),(2,0))
                writes.append((key,value))
                if case=='i2c-failure': return ret(0xffffffff)
                regs[key]=value
            ret()
        hook('i2c_read',bus)
        hook('i2c_write',bus)
        fb=0x20800000
        image.put(fb,b'\x11'*(480*272*2))
        cpu.emu_start(image.addr['app_switch_off'],target.RETURN,count=7000000)
        assert not any(image.get(fb,480*272*2))
        assert writes==[(0,0x860f),(2,0)]*(3 if case=='i2c-failure' else 1),writes
        assert history==expected+final,history
    print(name,case,'WFI | POWER+DC 0408 falling | stale flags cleared | no timeout',flush=True)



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
    exercise()
    exercise("connected")
    names=sorted(p.stem for p in (target.SD/'IC-705/APPS').glob('*.BIN'))
    assert len(names)==42
    for name in names:
        exercise(name=name)
    print("PASS 43 ARM payloads. Register and shutdown checks only.")
