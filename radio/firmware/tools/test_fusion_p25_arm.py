#!/usr/bin/env python3
"""Replay P2.6 on the actual SD ARM image. The transceiver, WLAN and SD
peripherals are stubbed. All test packets stay in the Python process."""
from pathlib import Path
import argparse,struct
import test_target_language as target
from test_fusion_start_arm import REGS
from test_fusion_p23_home_arm import Home,QUICK,EXIT,MAIN,MULTI,FUNC,PUSH,FM,EVENT
BUF=EVENT+768

class Radio(Home):
    def start(self):
        self.demand=0
        self.sent=bytearray()
        self.pending=bytearray()
        self.open=False
        self.ends=0
        im=self.im
        def rx(cpu):
            if cpu.reg_read(REGS[0])==4:
                self.demand=cpu.reg_read(REGS[1])
            return 0
        def connect(cpu):
            assert not self.open and im.string(cpu.reg_read(REGS[0]))=='rotate.aprs2.net'
            self.open=True
            return 0
        def send(cpu):
            assert self.open
            n=min(11,cpu.reg_read(REGS[1]))
            self.sent.extend(im.get(cpu.reg_read(REGS[0]),n))
            return n
        def read(cpu):
            assert self.open
            n=min(13,cpu.reg_read(REGS[1]),len(self.pending))
            if n:im.put(cpu.reg_read(REGS[0]),bytes(self.pending[:n]))
            del self.pending[:n]
            return n
        def end(cpu):
            self.open=False
            self.ends+=1
            return 0
        for sym,cb in [('aprs_rx_use',rx),('sdp_file_dir',lambda _:1),('sdp_each',lambda _:0),
                       ('ig_socket_start',connect),('ig_socket_link',lambda _:1),('ig_socket_read',read),
                       ('ig_socket_send',send),('ig_socket_end',end)]:
            self.intercept(sym,cb)
        super().start()
        self.setstation(144640000,FM)
        self.draw()
    def snap(self):
        self.im.call('p2_gate_read',BUF)
        return struct.unpack('<9I9B',self.im.get(BUF+48,45))
    def settle_view(self):
        self.now+=840
        self.draw()
        self.im.call('p2_gate_card')
        self.im.call('p2_map_card',budget=40000000)
        self.draw()
    def stage(self,title,expected):
        self.settle_view()
        im=self.im
        self.capture('aprs-'+title)
        page=im.string(im.call('menu_ui_page'))
        print(self.prefix+title,page,self.snap(),flush=True)
        assert page==expected,(page,expected)
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        assert not self.val('radio_want_hz') and self.val('radio')==144640000
    def network(self,n):
        for _ in range(n):
            self.tick()
            self.im.call('p2_gate_wifi',1,self.now)
            self.im.call('p2_gate_card')
            assert not self.val('radio_tx')
    def rx(self,frame):
        self.im.put(BUF,frame+b'\0')
        self.im.call('p2_gate_rf',BUF,len(frame))
        self.im.call('p2_gate_card')
    def exercise(self):
        im=self.im
        self.key(QUICK);self.stage('quick','QUICK MENU')
        self.key(EXIT)
        self.key(FUNC);self.tap(274,232);self.draw()
        assert im.call('ui_func_page')==2
        self.capture('aprs-function')
        self.tap(330,167);self.stage('setup','APRS / iGate')
        assert not self.demand and not self.open
        self.tap(123,64);self.stage('bound','APRS / iGate')
        assert self.demand and im.call('p2_gate_hz')==144640000
        self.rx(b'W1TST-7>APRS,WIDE1-1:!4000.00N/11600.00E>ARM TEST')
        self.tap(213,18);self.stage('rx','APRS / iGate')
        assert self.snap()[0:3]==(1,1,0)
        self.key(PUSH);self.stage('detail','APRS / iGate')
        self.tap(169,242);self.stage('map','MAP')
        self.wheel(MAIN,4);self.stage('zoom','MAP')
        self.wheel(MULTI,4);self.stage('focus','MAP')
        self.key(PUSH);self.stage('help','MAP')
        self.key(EXIT)
        # The map consumes raw input events before LVGL processes them.
        for kind in (0,2):
            im.put(EVENT,struct.pack('<BBhHHBB',2,kind,0,430,18,0,0))
            im.call('radio_ui_input',EVENT)
            im.call('radio_ui_flush')
            self.tick()
        self.stage('igate','APRS / iGate')
        assert not self.open and im.call('p2_gate_control',6,1)==3
        for mode,text in enumerate((b'W1TEST-9',b'12345')):
            im.put(BUF,text+b'\0')
            assert not im.call('p2_gate_identity',mode,BUF)
        self.settle_view()
        self.tap(350,117);self.stage('ask','APRS / iGate')
        self.tap(350,224);self.settle_view()
        self.network(15)
        assert self.open and bytes(self.sent)==b'user W1TEST-9 pass 12345 vers IC705Fusion 2.6\r\n',self.sent
        self.pending.extend(b'# logresp W1TEST-9 verified, server LOCAL\r\n')
        self.network(6);self.stage('verified','APRS / iGate')
        assert self.snap()[9]==6 and not self.snap()[12]
        self.tap(100,181);self.settle_view();self.tap(357,223)
        self.stage('relay','APRS / iGate')
        assert self.snap()[12]==1 and not self.snap()[-1]
        self.sent.clear()
        self.pending.extend(b'W1QSO-3>APRS,TCPIP*,qAC,TEST:!4000.00N/11600.00E>IS\r\n')
        self.network(9)
        assert not self.sent and self.snap()[2]==1
        self.rx(b'W1TST-7>APRS,WIDE1-1:>OK')
        self.network(15)
        assert self.sent==b'W1TST-7>APRS,WIDE1-1,qAO,W1TEST-9:>OK\r\n',self.sent
        self.sent.clear()
        for path in (b'WIDE1-1*',b'RFONLY',b'NO' + b'GATE',b'TCPIP*'):
            self.rx(b'W1TST-7>APRS,'+path+b':>OK')
            self.network(12)
        assert not self.sent and self.snap()[3:5]==(1,4)
        im.put(BUF,b'W1TEST-9\0')
        assert not im.call('p2_gate_identity',2,BUF)
        assert not im.call('p2_gate_control',11,1)
        self.tap(95,180);self.settle_view();self.tap(390,163)
        self.stage('bidirectional','APRS / iGate')
        self.tap(344,224);self.stage('tx-guard','APRS / iGate')
        assert self.snap()[12]==1 and not im.call('tx_guard_enabled')
        assert not im.call('p2_gate_control',11,0)
        self.tap(431,18);self.stage('counts','APRS / iGate')
        self.tap(343,185);self.network(3);self.stage('forget','APRS / iGate')
        assert not self.open and self.ends==1 and not any(self.snap()[9:15])
        self.setstation(144800000,FM);self.settle_view()
        assert not self.demand
        self.setstation(144640000,FM);self.settle_view()
        assert self.demand
        for _ in range(5):
            if im.string(im.call('menu_ui_page'))=='none':break
            self.key(EXIT);self.settle_view()
        self.stage('home','none')
        frame=b'W1TST-7>APRS::W1TEST-9 :HELLO{Z1'
        def unread():
            self.snap()
            return tuple(im.get(BUF+93,2))
        self.rx(frame)
        self.stage('popup','none')
        assert im.call('ui_popup_id') and unread()==(1,1),unread()
        self.now+=10300;self.stage('arrow','none')
        assert not im.call('ui_popup_id') and unread()==(1,1)
        self.rx(frame);self.now+=1700;self.settle_view()
        assert not im.call('ui_popup_id') and unread()==(1,1)
        self.tap(431,37);self.stage('reopened','none')
        assert im.call('ui_popup_id')
        self.key(EXIT);self.settle_view()
        assert not im.call('ui_popup_id') and unread()==(1,1)
        self.tap(431,37);self.settle_view()
        self.tap(185,221);self.stage('reply','APRS / iGate')
        assert unread()==(0,1)
        for _ in range(3):
            self.key(EXIT);self.settle_view()
            if im.string(im.call('menu_ui_page'))=='none':break
        self.stage('after-reply','none')
        print(self.prefix+'ARM QUICK, FUNCTION, FM, map, qAO, TX lock, disconnect, popup, unread, duplicate, arrow and reply passed without RF')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sd',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    opt=parser.parse_args()
    if not __debug__:raise SystemExit("assertions required")
    opt.out.mkdir(exist_ok=True,parents=True)
    target.SD=opt.sd.resolve()
    opt.with_card_font=True
    opt.ui=None
    for en in (0,1):Radio(opt,en).exercise()
