#!/usr/bin/env python3
"""Replay GPIO and MTU2 events through the delivered ARM input queue, LVGL
screen, DUP keypad, IF and settings code. Model peripheral input registers,
not Icom hardware, scheduling, physical detent feel, RF or battery charging."""
import argparse
import struct
from pathlib import Path
import test_target_language as target
from test_fusion_p22_panel_arm import Panel, words

PPR8=0xFCFE3220
TCNT1=0xFCFF0386
SAVED=target.MEM+0x1E00000
EVENT=SAVED+2048
MAIN,PBT,AF,MULTI=range(4)
FUNC,EXIT,RIT,TWIN,PUSH=2,5,11,14,15
USB,FM=1,6

class Dials(Panel):
    def start(self):
        im=self.im
        self.prefix="en-" if self.en else "zh-"
        self.keyq=[]
        self.edges=0
        self.moves=0
        self.phase={PBT:0,AF:0,MULTI:2}
        im.cpu.mem_map(0xfcfe0000,0x20000)
        self.half(PPR8,0xC80)   # Released POWER, both lines high on MULTI
        for label in ('sublink_poll','keys_mic_sample','keys_from_start','touch_read','usb_state'):
            self.intercept(label,lambda cpu:0)
        self.key_stub=self.intercept('keys_event',lambda cpu:(self.keyq.pop(0)&0xffffffff) if self.keyq else 0)
        self.intercept('settings_ready',lambda cpu:1)
        self.val('dsp_from_sd',1)
        self.setstation(439540000,FM)
        im.call('heap_start')
        im.call('dials_start')
        im.call('tx_guard_set_radio_jp')
        assert im.call('tx_guard_radio_jp')==1
        im.call('settings_get',SAVED)
        for name in ('duplex_load','txfreq_load','p2_filter_load','cp_tune_load'):
            im.call(name,SAVED,0)
        result=im.call('radio_ui_layout',0,EVENT,128,budget=90000000)
        assert not result,im.string(EVENT)
        im.call('radio_ui_show')
        assert im.call('radio_ui_shown')==1
        self.draw()
    def half(self,a,x):
        self.im.put(a,struct.pack('<H',x&65535))
    def readhalf(self,a):
        return struct.unpack('<H',self.im.get(a,2))[0]
    def val(self,name,n=None):
        addr=self.im.addr[name]
        if n is not None: self.im.put(addr,words(n&0xffffffff))
        return self.im.integers(addr)[0]
    def setstation(self,hz,mode):
        self.im.put(self.im.addr['radio'],words(hz,1,mode,28 if mode==FM else 8,35,0,180,3 if mode in (0,1) else 0,1))
        self.val('radio_want_hz',0)
        self.val('radio_want_mode',-1)
        self.val('radio_want_filter',-1)
    def draw(self):
        self.tick()
        self.im.call('radio_ui_update',budget=30000000)
        self.im.call('lv_refr_now',self.lcd,budget=180000000)
    def event(self,kind,key,count):
        im=self.im
        self.tick()
        assert im.call('input_get',EVENT)==1,(kind,key,count)
        got=struct.unpack('<BBh',im.get(EVENT,4))
        assert got==(kind,key,count),(got,(kind,key,count))
        im.call('radio_ui_input',EVENT)
        im.call('radio_ui_flush')
        self.moves+=1
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
    def key(self,k):
        self.keyq.extend((k,-k))
        self.event(0,k,1)
        self.event(0,k,0)
        self.draw()
    def wheel(self,knob,delta):
        im=self.im
        if knob==MAIN:
            # The counter is 16-bit. Underflow/wrap are intentional.
            self.half(TCNT1,self.readhalf(TCNT1)+delta)
        else:
            assert knob in (PBT,MULTI,AF)
            bit=10 if knob==MULTI else 8 if knob==AF else 0
            for _ in range(abs(delta)):
                self.phase[knob]=(self.phase[knob]+(1 if delta>0 else -1))%4
                v=(0,1,3,2)[self.phase[knob]]
                self.half(PPR8,(self.readhalf(PPR8)&~(3<<bit))|(v<<bit))
                im.call('dials_sample')
                self.edges+=1
        self.event(1,knob,delta)
    def hold(self,x,y):
        for state in (1,1,1,1,1,1,1,1,0):
            if state: self.now+=133
            self.tick()
            self.im.call('lv_port_touch',state,x,y)
            self.im.call('lv_indev_read',self.indev)
        self.draw()
    def edges_if(self,a,b,width,shift):
        im=self.im
        out=EVENT+32
        assert im.call("p2_filter_edges",USB,3,out)
        actual=struct.unpack('<6i',im.get(out,24))
        assert actual[:2]==(a,b) and actual[4:]==(width,shift),actual
    def exercise(self):
        im=self.im
        self.capture('arm-home')
        self.key(FUNC)
        self.tap(271,231)
        self.capture('arm-func')
        assert im.call('ui_func_page')==2
        self.tap(48,96)
        assert im.call("duplex_get")==1
        # A partial click and back, followed by one complete click.
        for n in (1,-1,1,1,1):
            self.wheel(MULTI,n)
            assert not im.call("p2_offset_active")
        self.wheel(MULTI,1)
        self.capture('arm-offset')
        assert im.call('p2_offset_preview')==434539900
        assert im.call('duplex_offset',3)==5000000 and im.call('p2_offset_draft')==5000100
        self.key(PUSH)
        assert im.call('p2_offset_step')==1000
        self.wheel(MAIN,-12)
        assert self.readhalf(TCNT1)==65524
        assert im.call('p2_offset_draft')==4997100
        assert im.call('p2_offset_preview')==434542900
        self.capture('arm-offset1k')
        self.tap(416,195)
        assert im.call('duplex_offset',3)==4997100 and not im.call('p2_offset_active')
        assert not self.val('radio_want_hz') and self.val('radio')==439540000
        # Save to the real in-memory settings record, disturb and reload it.
        im.call('settings_get',SAVED)
        im.call('duplex_set_offset',3,5000000)
        im.call('duplex_load',SAVED)
        assert im.call('duplex_offset',3)==4997100 and im.call("duplex_get")==1
        self.hold(48,96)
        assert im.call('p2_offset_active')
        self.wheel(MULTI,-40)
        assert im.call('p2_offset_draft')==4996100
        self.key(EXIT)
        self.key(EXIT)
        assert im.call('duplex_offset',3)==4997100
        self.capture('arm-tag')
        self.tap(424,38)
        assert im.call('p2_offset_active')
        self.tap(110,55)
        assert im.call('p2_offset_step')==1000000
        self.wheel(MULTI,64)
        assert im.call('p2_offset_draft')==10000000
        self.wheel(MULTI,-96)
        assert im.call('p2_offset_draft')==100
        self.key(EXIT)
        assert im.call('duplex_offset',3)==4997100
        print(self.prefix+'GPIO DIALCA/B, MTU2 wrap, DUP minus, save, reopen, cancel and clamps OK',flush=True)
        self.setstation(7072400,USB)
        self.draw()
        self.wheel(MULTI,2)
        assert not self.val('radio_want_hz')
        self.wheel(MULTI,2)
        assert self.val('radio_want_hz')==7073400
        self.setstation(7073400,USB)
        self.wheel(MULTI,-12)
        assert self.val('radio_want_hz')==7070400
        self.setstation(7070400,USB)
        self.draw()
        self.key(RIT)
        assert self.val('radio_want_rit_on')==1
        self.wheel(MULTI,-8)
        assert self.val('radio_want_rit')==0xffffffec
        assert not self.val('radio_want_hz')
        self.key(RIT)
        assert self.val('radio_want_rit_on')==0
        self.tap(128,36)
        assert self.val('radio_want_filter')==4
        self.tap(128,36)
        assert self.val('radio_want_filter')==2
        self.tap(128,36)
        assert self.val('radio_want_filter')==3
        self.setstation(7070400,USB)
        self.hold(128,36)
        assert im.call("p2_filter_active")
        self.tap(281,167)
        assert im.call("p2_filter_bandwidth")
        self.wheel(MAIN,12)
        assert self.readhalf(TCNT1)==0
        assert im.call("p2_filter_width",USB,3)==2700
        self.wheel(PBT,1)
        self.edges_if(0,0,2700,0)
        self.wheel(PBT,5)
        self.key(TWIN)
        self.wheel(PBT,-4)
        self.edges_if(150,-100,2450,25)
        self.capture('arm-twin')
        self.keyq.extend((TWIN,-TWIN))
        self.event(0,TWIN,1)
        self.now+=1105
        self.draw()
        self.event(0,TWIN,0)
        self.edges_if(0,0,2700,0)
        self.hold(282,235)
        self.edges_if(0,0,2400,0)
        self.key(EXIT)
        assert not im.call('p2_filter_bandwidth') and im.call('p2_filter_active')
        self.key(EXIT)
        assert not im.call('p2_filter_active')
        assert self.val('radio')==7070400 and not self.val("radio_want_hz")
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        # Main-screen test: drive the sub-CPU's key bitmap rather than
        # supplying logical presses to the queue. No test stub for PBT.
        assert not self.keyq
        im.cpu.hook_del(self.key_stub)
        ports=EVENT+640
        im.put(ports,bytes(0x100))
        self.intercept("sublink_regs",lambda cpu:ports)
        def twin(down):
            self.half(ports+0x33,down)
            self.event(0,TWIN,down)
        assert im.call('p2_pbt_selected')==1
        twin(1)
        self.now+=91
        twin(0)
        self.draw()
        assert im.call('p2_pbt_selected')==0 and im.call('p2_pbt_visible')
        self.wheel(PBT,1)
        self.edges_if(0,0,2400,0)
        self.wheel(PBT,1)
        self.edges_if(50,0,2350,25)
        twin(1)
        twin(0)
        self.wheel(PBT,-2)
        self.edges_if(50,-50,2300,0)
        self.draw()
        self.capture('arm-pbt-home')
        assert im.call('p2_pbt_selected')==1 and im.call('p2_pbt_visible')
        self.wheel(PBT,4)
        self.edges_if(50,50,2400,50)
        self.draw()
        self.capture('arm-pbt-shift')
        # No screen refresh while held. Release must perform CLR once.
        twin(1)
        self.now+=1060
        twin(0)
        self.edges_if(0,0,2400,0)
        assert im.call('p2_pbt_selected')==1
        self.now+=1850
        self.draw()
        assert not im.call('p2_pbt_visible')
        self.wheel(PBT,1)
        self.setstation(439540000,FM)
        self.draw()
        self.wheel(PBT,12)
        twin(1)
        twin(0)
        assert not im.call('p2_pbt_visible') and im.call('p2_pbt_selected')==1
        self.setstation(7070400,USB)
        self.draw()
        self.wheel(PBT,1)
        self.edges_if(0,0,2400,0)
        assert self.val('radio')==7070400 and not self.val('radio_want_hz')
        print(self.prefix+'P8_0/1 + sub-CPU 0x33 bit0: main PBT1/2, live preview, IF shift, delayed CLR and FM guard passed')
        print(self.prefix+'PASS. JP, MULTI, RIT, FIL, BW, TWIN PBT and DEF,', self.moves,
              'queue events,',self.edges,'GPIO transitions. TX disabled.',flush=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sd',type=Path,required=True)
    parser.add_argument('--out',type=Path)
    opt=parser.parse_args()
    if not __debug__: raise SystemExit("assertions required")
    if opt.out: opt.out.mkdir(exist_ok=True,parents=True)
    target.SD=opt.sd.resolve()
    opt.with_card_font=True
    opt.ui=None
    for en in (1,0): Dials(opt,en).exercise()
if __name__=="__main__": main()
