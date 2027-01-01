#!/usr/bin/env python3
"""Replay panel gestures on the shipped ARM program. No hardware connected.
The DSP's I/O boundary is captured, never a request to start a transmitter."""
from pathlib import Path
import argparse, struct, wave
import test_target_language as target
from test_fusion_start_arm import REGS, words
from test_fusion_p22_dials_arm import Dials, EVENT, MAIN, MULTI, AF, EXIT, FUNC, PUSH, FM, USB

MSCOPE, QUICK, AUTOTUNE, XFC, SPEECH, VOX, CALL, MPAD, AF_PUSH=3,4,6,7,8,9,10,12,16
BUF=EVENT+768

class Home(Dials):
    def draw(self):
        super().draw()
        im=self.im
        im.call("menu_ui_update",int(8<=im.integers(im.addr["radio"]+8)[0]<=14),budget=28000000)
        im.call("lv_refr_now",self.lcd,budget=180000000)
    def long(self,key,delayed=False):
        self.keyq.extend((key,-key))
        self.event(0,key,1)
        self.now+=1030
        if not delayed:self.draw()
        self.event(0,key,0)
        self.draw()
    def settle(self,hz,mode):
        assert self.val('radio_want_hz')==hz,(self.val('radio_want_hz'),hz)
        m=self.val('radio_want_mode')
        assert m==mode or (m==0xffffffff and self.im.integers(self.im.addr['radio']+8)[0]==mode),m
        self.setstation(hz,mode)
        self.now+=2350
        self.draw()
    def exercise(self):
        im=self.im
        im.call("p2_clock_init",0)
        self.capture("home-jp")
        for expected in [1,2,3,4,5,0]:
            self.tap(115,119)
            self.draw()
            assert im.call('ui_meter_scale')==expected
        self.hold(165,119)
        assert im.call("p2_meters_active")
        self.capture("home-dashboard")
        self.tap(90,171)
        assert not im.call("p2_meters_active")
        self.key(QUICK)
        self.capture("home-quick")
        # FM QUICK now has seven APRS shortcuts in front of the
        # original items. The meter chooser is on page three, row two.
        self.tap(445,172);self.draw()
        self.tap(445,172);self.draw()
        self.capture("home-quick-meter")
        self.tap(164,130)
        self.now+=280; self.draw()
        assert im.call('ui_popup_is_open')
        self.tap(208,120)
        assert im.call('ui_meter_mask')==61,im.call('ui_meter_mask')
        self.capture("home-meter-options")
        self.key(EXIT)
        self.tap(144,121); self.draw()
        assert im.call("ui_meter_scale")==2
        print(self.prefix+'six lower scales, hold for multi-meter and QUICK mask passed',flush=True)
        self.key(CALL)
        assert im.call('p2_call_number')==3
        self.settle(433000000,FM)
        self.capture('home-call1')
        self.wheel(MULTI,4)
        assert im.call('p2_call_number')==4
        self.settle(433300000,8)
        self.capture('home-call2')
        self.key(CALL)
        self.settle(439540000,FM)
        assert not im.call('p2_call_number')
        self.tap(436,80)
        self.capture('home-vm')
        self.tap(427,178)
        self.settle(439540000,FM)
        self.wheel(MULTI,4); self.settle(439541000,FM)
        self.tap(435,77);self.tap(431,176)
        self.settle(439540000,FM)
        self.tap(435,77);self.hold(430,178)
        assert im.call("ui_popup_is_open")
        self.key(EXIT)
        self.tap(435,77);self.tap(431,176)
        self.settle(439540000,FM)
        im.call("p2_panel_save",BUF)
        assert im.integers(BUF)[0]==0x33564b50 and im.integers(BUF+4)[0]==439540000
        assert list(im.get(BUF+12,3))==[1,2,61]
        self.long(MPAD,True)
        assert im.call('mpad_count')==1
        self.wheel(MULTI,8);self.settle(439542000,FM)
        self.key(MPAD);self.settle(439540000,FM)
        self.key(MPAD);self.settle(439542000,FM)
        self.capture('home-mpad')
        print(self.prefix+'JP CALL C1/C2, restore, VFO A/B exchange and copy, settings, MPAD write/recall/return passed',flush=True)
        self.tap(430,80);self.tap(45,236)
        assert not im.call('memory_get',0,BUF)
        self.hold(45,236)
        assert not im.call('memory_get',0,BUF)
        self.wheel(MULTI,4)
        self.capture('home-mw')
        self.tap(138,240)
        assert im.call('memory_get',1,BUF) and im.integers(BUF)[0]==439542000
        self.tap(430,80);self.tap(139,174)
        assert im.call('p2_is_mem')
        self.settle(439542000,FM)
        self.tap(436,78);self.tap(237,235)
        assert im.call('p2_memory_mark',1)==1
        self.draw();self.capture("home-select")
        self.tap(435,80);self.hold(141,236);self.key(EXIT)
        assert im.call('memory_get',1,BUF)
        self.tap(435,80);self.hold(141,236);self.tap(142,239)
        assert not im.call('memory_get',1,BUF)
        assert not im.call('p2_is_mem') and not im.call('p2_memory_mark',1)
        self.settle(439542000,FM)
        self.long(SPEECH,True)
        self.wheel(MAIN,-16);assert not self.val('radio_want_hz')
        self.wheel(MULTI,4);self.settle(439543000,FM)
        self.capture("home-locked")
        self.long(SPEECH)
        self.wheel(MAIN,4); assert self.val("radio_want_hz")!=0
        self.setstation(7072400,USB);self.draw()
        self.key(AF_PUSH);self.capture('home-audio')
        self.key(AF_PUSH)
        self.wheel(AF,4)
        assert self.val('radio_want_volume')==51,self.val('radio_want_volume')
        print(self.prefix+'memory write/mark/clear, cancel, delayed SPEECH LOCK, independent MAIN/MULTI, AF A/B passed',flush=True)
        # SPEECH. Intercept the hardware sound line but keep real IMA, FIR
        # and application state. The transmitter must remain idle throughout.
        out=bytearray()
        playback=[]
        def samples(cpu):
            n=cpu.reg_read(REGS[1])
            assert n==480
            out.extend(im.get(cpu.reg_read(REGS[0]),2*n))
            return n
        self.intercept("play_audio_start",lambda c:0)
        self.intercept("play_audio_put",samples)
        self.intercept("play_ahead_ms",lambda c:0)
        self.intercept("radio_replay_audio",lambda c:playback.append(c.reg_read(REGS[0])) or 0)
        self.intercept("radio_ptt_held",lambda c:0)
        self.key(SPEECH)
        assert im.call("p2_voice_busy")
        for i in range(160):
            im.call("p2_voice_poll")
            assert not self.val('radio_tx') and self.val('radio_want_tx')==0xffffffff  # -1 is idle, 0 would request a stop
            if not im.call('p2_voice_busy'):break
        assert playback==[1,0] and not im.call('p2_voice_busy')
        assert 48000*2<len(out)<48000*2*10 and max(out)>0,len(out)
        if self.opts.out:
            with wave.open(str(self.opts.out/(self.prefix+'speech.wav')),'wb') as f:
                f.setnchannels(1); f.setsampwidth(2); f.setframerate(48000); f.writeframes(bytes(out))
        self.key(SPEECH)
        im.call("p2_voice_poll")
        self.key(EXIT)
        im.call("p2_voice_poll")
        assert playback==[1,0,1,0] and not im.call('p2_voice_busy')
        self.setstation(433300000,8)
        self.key(SPEECH)
        assert not im.call('p2_voice_busy')
        print(self.prefix+'SPEECH local output %d samples @ 48 kHz, STOP and DV guard, no TX'% (len(out)//2))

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
    for en in (1,0):Home(opt,en).exercise()
if __name__=="__main__":main()
