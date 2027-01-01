#!/usr/bin/env python3
"""Exercise the actual SD ARM image against synthetic charger responses.

Checks the last part of the manual shutdown path, including the SD and
receiver supply switches, a bounded DC wait, the lamp GPIO, stop commands
and deep sleep. Only the I2C transaction boundary, PMU clock and unavailable
RF, display and watchdog peripherals are simulated. No hardware access.
"""
from pathlib import Path
import argparse
import struct
from elftools.elf.elffile import ELFFile
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE, arm_const as a
import test_target_language as target

A = target.REGS
PC, LR, SP = a.UC_ARM_REG_PC, a.UC_ARM_REG_LR, a.UC_ARM_REG_SP
KEY, LED, RADIO, SD, SLEEP = 0xFCFE3220, 0xFCFE3128, 0xFCFE301C, 0xFCFE302C, 0xFCFE0020
OPTION, CURRENT, VOLTAGE, INPUT = 0, 2, 4, 14


def exercise(case, resume=None):
    """Optionally continue an ARM power_task paused on app_switch_off.

    The integrated run keeps all RAM, CPU state and the actual one-shot
    request from the panel test. It does not insert a test authorization.
    """
    img = resume if resume is not None else target.Image("APP")
    cpu = img.cpu
    # The panel fixture has already mapped the GIC for LVGL.
    irq_size = 0x2000 if resume is not None else 0x3000
    for base, size in [(0xfcfe0000,0x20000),(0xe8200000,irq_size),(0x3ffff000,4096)]:
        cpu.mem_map(base,size)
    # The driver's external power_off and the private Bluetooth power_off
    # are distinct symbols. Select by binding.
    with (target.ROOT / 'firmware/src/build/app/APP.elf').open('rb') as f:
        syms = ELFFile(f).get_section_by_name('.symtab')
        start, = [s for s in syms.get_symbol_by_name("power_off")
                  if s['st_info']['bind']=='STB_GLOBAL']
        base, length = start['st_value'], start['st_size']
    reg={0x2e:0x8840, OPTION:0x060f, CURRENT:192, VOLTAGE:8384, INPUT:0x0a00,
         0x20:0,0x26:0,0x28:0,0x2c:73,0x3a:0x20ff}
    adc={0x26:0,0x28:1,0x2c:73}
    raw_ticks = 0xFFFFF000
    ms = 0
    data = {"began":None,"lamp":False,"slept":False,"latest":0}
    history=[]
    trace=[]

    def record(label):
        history.append((ms,label))

    def put16(address,value):
        img.put(address,struct.pack("<H",value))
    def u16(address):
        return struct.unpack("<H",img.get(address,2))[0]

    put16(KEY,128)
    put16(0xfcfe320c,512)        # P3_9 reads high before USB insertion
    put16(0xfcfe700c,512)        # input buffer enabled by usb_init
    put16(RADIO,32768)
    put16(SD,8)
    def hook(what,cb):
        addr=img.addr[what] if isinstance(what,str) else what
        cpu.hook_add(UC_HOOK_CODE,cb,begin=addr,end=addr)

    def fake_return(val=0):
        cpu.reg_write(A[0],val)
        cpu.reg_write(PC,cpu.reg_read(LR))
    def shim(what):
        def f(c,pc,n,_):
            record(what)
            fake_return()
        return f
    for name in ('radio_tx_force_off','lcd_off','wdt_stop'):
        hook(name,shim(name))

    def lamp(c,kind,address,size,value,_):
        assert size==4 and value in (0x00200000,0x00200020)
        on=bool(value&32)
        if on:
            assert reg[0x20]&0x8400==0x8400 and reg[CURRENT]==64
            assert not (reg[OPTION]&1)
        if on!=data["lamp"]:
            data["lamp"]=on
            record("lit" if on else "dark")
    cpu.hook_add(UC_HOOK_MEM_WRITE,lamp,begin=LED,end=LED)

    def charger(c,address,n,_):
        assert u16(SD)&8==0 and u16(RADIO)&32768==0
        assert int(c.reg_read(a.UC_ARM_REG_CPSR)) & 0xC0 == 0xC0
        bus,dev,buf,size=(c.reg_read(i) for i in A)
        assert bus==img.addr['i2c_riic1'] and dev==0x6B
        key=img.get(buf,1)[0]
        if ms>=12000 and case=="bus-failure":
            return fake_return(0xffffffff)
        if address==img.addr['i2c_read']:
            assert size==1
            dst,length=img.integers(c.reg_read(SP),2)
            assert length==2
            put16(dst,reg[key])
        else:
            assert size==3 and key in (0,2,4,14,0x3a)
            val=u16(buf+1)
            if key==OPTION:
                assert val in (0x260e,0x260f)
                if not val&1:
                    assert 9800<=ms<11900 and reg[CURRENT]==64 and reg[VOLTAGE]==8128, (ms,reg,history)
                    assert reg[INPUT]==0x0a00 and data["began"] is None
                    data["began"]=ms
                    record("enable")
                elif data["began"] and reg[OPTION]&1==0:
                    record("inhibit")
            if key==CURRENT:
                assert val in (0,64)
                if val:
                    assert reg[OPTION]&0x6000==0x2000 and reg[VOLTAGE]==8128
                    assert reg[0x20]&0x8000
                    data["latest"]=ms
            if key==VOLTAGE: assert val==8128 and reg[OPTION]&1
            if key==INPUT: assert val==0x0a00 and reg[OPTION]&1
            if key==0x3a:
                assert val==0x60ff
                # ADC readings belong to this conversion, not the next
                # live status read. The DC cable arrives between polls.
                reg.update(adc)
                val=0x20ff
            reg[key]=val
            trace.append((ms,key,val))
        fake_return()
    hook('i2c_read',charger)
    hook('i2c_write',charger)

    def timer(c,pc,n,_):
        nonlocal ms,raw_ticks
        rd=(img.integers(pc)[0]>>12)&15
        ms+=5
        raw_ticks=(raw_ticks+30000)&0xffffffff
        # The battery is present before DC. Do not invent a charging
        # status until the chip has accepted the current/voltage limits.
        source = ms>=8130 and case!="timeout"
        if case=="bounce" and 9280<=ms<9675: source=False
        if case=="unplug" and ms>=12500: source=False
        input_mv=5000 if case=="usb" else 13800
        adc[0x26]=((input_mv-3200)//64)<<8 if source else 0
        reg[0x20]=0x8000 if source else 0
        adc[0x28]=0 if source else 1
        if data["began"] is not None and ms>=data["began"]+700 and source:
            if case!="no-current" and not reg[OPTION]&1 and reg[CURRENT]:
                reg[0x20]|=0x400
                adc[0x28]=0 if case=="flag-only" else 0x100
        if case=="high-pack" and ms>=12500: adc[0x2c]=81
        if case=="bounce" and ms>=14500: reg[0x20]|=0x40
        if case=="fault" and ms>=12500: reg[0x20]|=0x40
        if case=="bad-limit" and ms>=12500: reg[OPTION]=0x060e
        if case=="key" and ms>=12500: put16(KEY,0)
        if case=="two-inputs" and ms>=12500: put16(0xfcfe320c,0)
        c.reg_write(a.UC_ARM_REG_R0+rd,raw_ticks)
        c.reg_write(PC,pc+4)
    for addr in range(img.addr['dc_watch_run'],img.addr['dc_watch_run']+512,4):
        if (img.integers(addr)[0] & 0xffff0fff)==0xee190f1d:
            hook(addr,timer)

    def key(c,pc,n,_):
        if case=="key" and ms>=12500:
            record('power')
            fake_return(1)
            put16(KEY,128)
    hook('power_key',key)

    def end(c,pc,n,_):
        assert img.get(SLEEP,1)==b'\xc0' and u16(0xfcff1804)==(1<<10)
        data["slept"]=True
        record("sleep")
        c.emu_stop()
    wfi,=[addr for addr in range(base,base+length,4) if img.integers(addr)[0]==0xe320f003]
    hook(wfi,end)
    if resume is not None:
        # Keep the application shutdown logic but replace its physical
        # devices, background tasks, RTOS waits and filesystem sinks.
        assert cpu.reg_read(PC)==img.addr['app_switch_off']
        expected=[
            'tx_leave_for_good','gps_off_wait','bt_off_wait','hotspot_off_wait',
            'wifi_off_wait','upd_run_off_wait','vTaskSuspendAll','radio_tx_force_off',
            'charger_switch_off','watchdog_stop','remote_busy','upd_working',
            'settings_save','wifi_file_poll','p2_bank_flush','memory_flush',
            'mpad_flush','dtmf_flush','rec_flush','pic_flush','track_card_flush',
            'upd_run_leaving','log_write','log_card_save_all','usb_stop',
            'radio_tx_force_off','lcd_off',
        ]
        for name in expected[:-2]:
            if name=='charger_switch_off':
                # Run its real GPIO code, including the initial LED clear.
                hook(name,lambda *args: record('charger_switch_off'))
            elif name!='radio_tx_force_off':
                hook(name,shim(name))
        fb=0x20800000
        img.put(fb,b'\x11'*(480*272*2))
        cpu.emu_start(img.addr['app_switch_off'],target.RETURN,count=7000000)
        assert not any(img.get(fb,480*272*2))
    else:
        expected=['radio_tx_force_off','lcd_off']
        if case!='normal':
            img.call("dc_request_once")
        cpu.reg_write(SP,target.STACK)
        cpu.emu_start(base,target.RETURN,count=7000000)
    labels=[i for _,i in history]
    assert data["slept"] and not data["lamp"] and labels[:len(expected)]==expected,history
    assert u16(SD)&8==0 and u16(RADIO)&32768==0
    if case=='normal':
        assert not trace and data["began"] is None
    elif case in ('usb','timeout'):
        assert data["began"] is None and not reg[CURRENT] and reg[OPTION]&1 and 'lit' not in labels
        if case=='timeout': assert 120000<=ms<120080
    else:
        assert data["began"] is not None
        if case in ("no-current","flag-only"):
            assert 'lit' not in labels
        else:
            assert labels.index('enable')<labels.index('lit')<labels.index('dark')<labels.index('sleep')
        if case=='bounce': assert data['began']>=11500
        if case=='bus-failure':
            # Verify that a charger-side 5 s watchdog remains configured.
            # Physical watchdog expiry is outside this emulation.
            assert reg[OPTION]&0x6000==0x2000 and ms-data["latest"]<1100
        else:
            assert reg[OPTION]&1 and not reg[CURRENT] and 'inhibit' in labels
    print(case,history,flush=True)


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
    for name in ("normal","unplug","fault","high-pack","key","usb","timeout","no-current","bus-failure","bad-limit","flag-only","bounce","two-inputs"):
        exercise(name)
    print('PASS 13 ARM shutdown paths using simulated hardware')
