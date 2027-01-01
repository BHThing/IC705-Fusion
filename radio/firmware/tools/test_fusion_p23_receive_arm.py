#!/usr/bin/env python3
"""Exercise the actual AUTO TUNE/RX>CS path, with injected calls and mono
audio, no radio. Check signal agreement, reverse CW, timeouts and UR undo."""
from pathlib import Path
import math, struct, argparse
import test_target_language as target
from test_fusion_start_arm import words
from test_fusion_p22_dials_arm import MAIN,MULTI,PUSH,EXIT,RIT,FUNC
from test_fusion_p23_home_arm import Home,BUF,AUTOTUNE

class Receive(Home):
    def tone(self,hz):
        im=self.im
        for n in range(1026):
            im.call('dig_rx_sample',int(19000*math.sin(math.tau*hz*n/16000)))
        self.now+=75
        self.draw()
    def entry(self,name,hz=145300000,kind=0x20):
        data=bytearray(232)
        struct.pack_into('<I',data,8,hz)
        data[22]=kind
        data[55:55+len(name)]=name.encode('ascii')
        self.im.put(BUF,bytes(data))
        self.im.call('call_log_add',BUF)
    def ur(self,field=0):
        self.im.call('cs_saved',field,BUF)
        return self.im.string(BUF).rstrip()
    def exercise(self):
        im=self.im
        im.call('p2_clock_init',0)
        self.val('radio_passband',0x2042983C)
        im.put(im.addr['radio_key']+36,words(600))
        for mode,sign in [(2,1),(3,-1)]:
            self.setstation(7072000,mode)
            im.put(im.addr['radio']+28,words(0))
            self.now+=2350
            self.draw()
            self.key(AUTOTUNE)
            self.tone(760)
            assert not self.val('radio_want_hz')
            self.tone(760)
            assert self.val('radio_want_hz')==7072000+160*sign,(mode,self.val('radio_want_hz'))
            self.capture('rx-cwr' if mode==3 else 'rx-cw')
        self.setstation(7072000,2)
        self.draw()
        self.key(AUTOTUNE)
        self.tone(0)
        self.tone(0)
        self.now+=1650
        self.draw()
        self.tone(800)
        self.tone(800)
        assert not self.val('radio_want_hz')
        self.key(AUTOTUNE)
        self.tone(740)
        self.key(EXIT)
        self.tone(740)
        assert not self.val('radio_want_hz')
        print(self.prefix+'through dig_rx_sample: CW +160, CW-R -160, silence, timeout, EXIT passed',flush=True)
        self.setstation(7072000,1)
        self.now+=2250
        self.draw()
        def data():
            self.tap(42,38)
            self.tap(336,236)
            self.now+=2400
            self.draw()
            assert not im.call('ui_popup_is_open')
            assert not im.call('tx_guard_enabled') and not self.val('radio_tx')
        data()
        assert im.call('panel_data_on',1)
        assert [im.call('p2_filter_width',1,i) for i in [2,3,4]]==[3000,1200,500]
        self.capture('rx-data')
        self.hold(128,36)
        self.tap(281,167)
        self.wheel(MAIN,-4)
        assert im.call('p2_filter_width',1,3)==1100
        self.key(EXIT);self.key(EXIT)
        data()
        assert not im.call('panel_data_on',1)
        assert [im.call('p2_filter_width',1,i) for i in [2,3,4]]==[3000,2400,1800]
        data()
        assert im.call('p2_filter_width',1,3)==1100
        self.hold(128,36)
        self.tap(281,167)
        self.hold(282,235)
        assert im.call('p2_filter_width',1,3)==1200
        self.key(EXIT);self.key(EXIT)
        data()
        print(self.prefix+'DATA RX via MODE, separate FIL slots, width adjustment, recall and DEF passed',flush=True)
        self.setstation(145300000,8)
        self.now+=2700
        self.draw()
        # FUNCTION > D.SQL, only on the D-STAR page.
        def sql(): return im.get(im.addr["dv_rx_cfg"]+4,1)[0]
        def code(): return im.get(im.addr["dstar_csql_code"],1)[0]
        self.key(FUNC)
        assert sql()==0 and code()==0
        self.tap(326,96)
        assert sql()==1
        self.tap(326,96)
        assert sql()==2
        self.hold(326,96)
        assert not im.call('ui_func_is_open')
        self.wheel(MAIN,-4)
        assert code()==99
        self.wheel(MULTI,4)
        assert code()==0
        self.wheel(MAIN,4*7)
        self.wheel(MULTI,-4)
        assert code()==6
        self.tap(378,107)
        assert code()==7
        self.tap(109,210)
        assert code()==7
        self.now+=2100
        self.draw()
        self.capture('rx-code')
        self.hold(109,210)
        assert code()==0
        self.wheel(MAIN,4*6)
        self.wheel(MULTI,4*7)
        assert code()==13
        self.key(PUSH)
        assert im.call('ui_func_is_open') and sql()==2
        self.capture('rx-dsql')
        self.key(EXIT)
        self.capture('rx-codehome')
        self.key(FUNC)
        self.tap(326,96)
        assert sql()==0 and code()==13
        self.key(EXIT)
        assert im.call('radio_ui_shown')==1
        print(self.prefix+'D.SQL OFF/DSQL/CSQL, 00..99 wrap, both dials, hold DEF and return passed',flush=True)
        self.entry('W1AW')
        self.entry('JA1ABC')
        self.entry('N0CALL',433300000)
        self.entry('CQCQCQ')
        self.entry('U')
        self.entry('K1ABC',kind=0x21)
        before=[self.ur(i) for i in range(4)]
        self.key(AUTOTUNE)
        assert im.call('ui_popup_is_open')
        self.wheel(MULTI,4)
        self.capture('rx-cs')
        self.key(PUSH)
        assert self.ur()=='JA1ABC',(self.ur(),before)
        assert not im.call('ui_popup_is_open')
        self.key(AUTOTUNE)
        assert self.ur()==before[0],(before[0],self.ur())
        self.long(AUTOTUNE,True)
        assert self.ur()=='JA1ABC'
        self.key(AUTOTUNE)
        assert [self.ur(i) for i in range(4)]==before
        self.key(AUTOTUNE)
        self.key(EXIT)
        assert self.ur()==before[0]
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        print(self.prefix+'DV RX>CS, mixed history, filtered commands, MULTI, latest on frequency, restore UR passed',flush=True)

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
    for en in (1,0):Receive(opt,en).exercise()
if __name__=="__main__":main()
