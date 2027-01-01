#!/usr/bin/env python3
"""Replay scope gestures on APP.BIN. Stop at the radio mailbox, without
invoking RF or using a physical card. The simulator tests the FAT snapshots."""
import argparse
from pathlib import Path
import test_target_language as target
from test_fusion_start_arm import words
from test_fusion_p22_dials_arm import MAIN,MULTI,EXIT,PUSH,USB,FM
from test_fusion_p23_home_arm import Home

class Scope(Home):
    def demand(self,fix,span,lo=0,hi=0):
        im=self.im
        values=[self.val('radio_want_scope_'+x) for x in ('fix','khz','lo','hi','clear')]
        assert values==[fix,0xffffffff if hi else span,lo,hi,int(not hi)],(fix,span,lo,hi,values)
        assert not self.val('radio_want_hz') and not self.val('radio_tx')
        hz=self.val("radio")
        if hi: assert hi-lo==span*1000
        self.val('radio_want_scope_fix',-1)
        self.val('radio_want_scope_khz',-1)
        self.val('radio_want_scope_clear',0)
        self.val('radio_want_scope_hi',0)
        im.put(im.addr['radio']+76,words(span,fix,(lo+hi)//2 if hi else hz,lo,hi))
        self.draw()
        assert self.val("radio")==hz and not self.val('radio_want_hz')
    def exercise(self):
        im=self.im
        self.intercept("sdp_new_dir",lambda c:1) # factory defaults in RAM
        im.call("p2_bank_init",budget=18000000)
        self.setstation(7072400,USB)
        im.put(im.addr['radio']+76,words(50,0,7072400,0,0))
        self.now+=2250
        self.draw()
        cx=(330,251)
        span=(146,251)
        self.hold(*cx)
        self.demand(1,50,7047400,7097400)
        self.tap(*span)
        self.demand(1,100,7022400,7122400)
        self.capture('scope-scroll-c')
        self.hold(*span)
        self.demand(1,5,7069900,7074900)
        self.tap(*cx)
        self.demand(0,5)
        for width in (10,20,50,100,200,500,1000,5):
            self.tap(*span)
            self.demand(0,width)
        self.tap(*cx)
        self.demand(1,300,7000000,7300000)
        self.tap(*span)
        self.demand(1,30,7000000,7030000)
        self.capture("scope-out")
        self.hold(*cx)
        self.demand(1,30,7057400,7087400)
        self.capture("scope-scroll-f")
        self.tap(*span)
        self.demand(1,170,7030000,7200000)
        self.tap(*cx)
        self.demand(1,170,7030000,7200000)
        self.hold(*span)
        self.wheel(MULTI,4)
        self.key(PUSH)
        self.wheel(MAIN,4)
        self.capture("scope-editor")
        self.tap(435,235)
        self.demand(1,159,7041000,7200000)
        self.capture("scope-edited")
        self.hold(*span)
        self.tap(300,235)
        self.tap(435,235)     # invalid range stays open
        assert im.call('ui_popup_is_open')
        self.capture("scope-invalid")
        self.key(EXIT)
        assert self.val('radio_want_scope_hi')==0 and self.val('radio_want_hz')==0
        self.hold(*span)
        self.hold(128,244)
        self.tap(435,235)
        self.demand(1,170,7030000,7200000)
        self.hold(*span)
        for digit in (7,0,3,5):
            i=(digit-1 if digit else 10)
            self.tap(298+68*(i%3),64+56*(i//3))
        self.tap(85,145)
        for digit in (7,1,7,5):
            self.tap(298+68*((digit-1)%3),64+56*((digit-1)//3))
        self.tap(435,235)
        self.demand(1,140,7035000,7175000)
        self.tap(*span)
        self.demand(1,50,7000000,7050000)
        self.tap(*span)
        self.demand(1,300,7000000,7300000)
        self.setstation(163000000,FM)
        self.draw()
        self.demand(1,500,144000000,144500000)
        self.capture("scope-far")
        self.tap(242,179)
        assert not im.call("ui_popup_is_open")
        self.setstation(439540000,FM)
        self.draw()
        self.demand(1,500,430000000,430500000)
        self.tap(*cx)
        self.demand(0,5)
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        print(self.prefix+'8 CENTER spans, SCROLL-C/F, 4 FIX slots, limits, keypad, dials, DEF, far window and band changes passed',flush=True)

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
    for en in (1,0): Scope(opt,en).exercise()
if __name__=="__main__":main()
