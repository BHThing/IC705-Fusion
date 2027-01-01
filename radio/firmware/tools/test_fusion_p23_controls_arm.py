#!/usr/bin/env python3
"""Touch and rotary regression on the ARM release image, using virtual
GPIO and the LVGL framebuffer. The test never keys a transmitter."""
from pathlib import Path
from PIL import ImageChops
import argparse,struct
from unicorn.arm_const import UC_ARM_REG_PC as PC, UC_ARM_REG_SP as SP
import test_target_language as target
from test_fusion_start_arm import REGS, words
from test_fusion_p22_dials_arm import EVENT, MAIN, MULTI, AF, EXIT, FUNC, PUSH, FM, USB
from test_fusion_p23_home_arm import Home,MSCOPE,XFC,VOX

BUF=EVENT+640
class Controls(Home):
    def indicators(self):
        im=self.im
        self.setstation(7072400,USB)
        im.put(im.addr['radio']+24,words(180,3,1,1,1,1,1))
        im.call("p2_clock_init",0)
        self.draw()
        def frame():
            self.now+=430
            self.draw()
            return target.rgb(self.pixels)
        base=frame()
        assert im.call('p2_clock_manual',self.now,1798596000)==1
        manual=frame()
        def changed(a,b,rect):
            return ImageChops.difference(a.crop(rect),b.crop(rect)).getbbox() is not None
        clockbox=(130,0,166,22)
        recbox=(169,0,199,22)
        iconbox=(202,0,306,22)
        bandbox=(6,60,65,101)
        assert changed(base,manual,clockbox)
        assert not changed(base,manual,recbox)
        # Only the recording/saving fields are consumed by the status bar.
        def recording(c):
            im.put(c.reg_read(REGS[0]),words(0,1,1,1,0))
            return 0
        hook=self.intercept("rec_status",recording)
        im.put(im.addr['radio']+68,words(1))
        active=frame()
        assert changed(manual,active,recbox)
        assert changed(manual,active,bandbox)
        assert not changed(manual,active,clockbox)
        assert not changed(manual,active,iconbox)
        self.capture("control-ovf")
        vh=self.intercept("vox_on",lambda c:1)
        voice=frame()
        assert changed(active,voice,clockbox)
        assert not changed(active,voice,recbox)
        self.capture("control-vox-rec")
        im.cpu.hook_del(vh)
        im.cpu.hook_del(hook)
        im.put(im.addr['radio']+68,words(0))
        clear=frame()
        assert not changed(manual,clear,recbox)
        assert not changed(manual,clear,bandbox)
        print(self.prefix+'ADC overload clears, REC, VOX and manual source coexist; no GPS/WLAN icon overlap',flush=True)
    def report(self):
        im=self.im
        im.call("radio_ui_report",BUF)
        keys="vfo lock scale mem call fine qtr scope speed marker ref2 agc notch pos width nb depth blank nr level".split()
        return dict(zip(keys,struct.unpack('<21i',im.get(BUF,84))))
    def check(self,**params):
        r=self.report()
        assert all(r[k]==v for k,v in params.items()),(params,r)
        assert not self.val('radio_tx') and not self.im.call('tx_guard_enabled')
    def keyshort(self,duration):
        # Exercise the actual power task. Debounce and boundary on release.
        im=self.im
        now=self.now
        p=im.cpu
        count=self.val("power_taps")
        def delay(c):
            self.now+=c.reg_read(REGS[0])
            im.put(im.addr["xTickCount"],words(self.now))
            if self.now-now>10+duration:c.emu_stop()
            return 0
        def forbid(c):
            raise AssertionError('short POWER entered shutdown')
        hooks=[self.intercept("vPortTaskUsesFPU",lambda c:0),
               self.intercept("dials_sample",lambda c:0),
               self.intercept("vTaskDelay",delay),
               self.intercept("power_key",lambda c:int(5<=self.now-now<5+duration)),
               self.intercept("app_switch_off",forbid)]
        p.reg_write(SP,target.STACK)
        p.emu_start(im.addr["power_task"],target.RETURN,count=2500000)
        for hook in hooks:p.hook_del(hook)
        return self.val('power_taps')-count
    def blank(self):
        im=self.im
        assert self.keyshort(20)==0
        assert self.keyshort(160)==1
        pwm=[]
        self.intercept('lcd_backlight',lambda c:pwm.append(c.reg_read(REGS[0])) or 0)
        self.intercept('sleep_run_input',lambda c:0)
        im.call("display_ui_power")
        assert im.call('display_ui_dark') and pwm==[0]
        def feed(k,key,val):
            im.put(BUF,struct.pack('<BBhHHB3x',k,key,val,90,120,0))
            return im.call('display_ui_input',BUF)
        assert feed(1,MAIN,4)==1 and not self.val('radio_want_hz')
        assert feed(1,MULTI,4)==1 and not self.val('radio_want_hz')
        self.val('radio_want_volume',-1)
        assert feed(1,AF,2)==1 and self.val('radio_want_volume')==43
        assert feed(0,FUNC,1)==1 and feed(2,0,0)==1
        im.call('display_ui_power')
        assert not im.call('display_ui_dark')
        assert feed(0,FUNC,0)==1 and feed(2,1,0)==1 and feed(2,2,0)==1
        assert feed(1,MAIN,4)==0
        self.val('radio_tx',1)
        im.call('display_ui_power')
        assert not im.call("display_ui_dark")
        self.val('radio_tx',0)
        print(self.prefix+'physical short POWER, debounce, AF only, touch/key isolation, no manual blank during TX passed',flush=True)
    def auto_ts(self):
        im=self.im
        for freq,mode,step,multiple in [(145000000,FM,20000,2),(7100000,USB,1000,5)]:
            self.now+=500
            self.setstation(freq,mode)
            self.draw()
            want=freq
            for dt,n,factor in [(1,4,1),(24,4,multiple),(39,4,multiple),(40,4,1),(8,-4,1),(7,-4,multiple)]:
                self.now+=dt-42   # Dials.event adds one ordinary UI tick
                self.wheel(MAIN,n)
                want+=factor*step*(1 if n>0 else -1)
                assert self.val('radio_want_hz')==want,(mode,dt,n,want,self.val('radio_want_hz'))
                self.setstation(want,mode)
        for setting,want in [(0,5),(1,1),(2,2)]:
            assert im.call('panel_step_factor',setting,100,1)==want
        print(self.prefix+'MAIN fast/slow, reverse direction, 1 kHz x5 and 20 kHz x2, High/OFF/Low ratios passed',flush=True)
    def exercise(self):
        self.auto_ts()
        self.setstation(439540000,FM)
        self.now+=2350
        self.draw()
        im=self.im
        self.setstation(7072400,USB)
        self.draw()
        self.blank()
        self.key(FUNC)
        self.capture("control-function")
        self.hold(52,92)
        assert self.val("radio_want_preamp")==3
        self.tap(52,92)
        assert self.val('radio_want_preamp')==2
        # The radio task is not running. Apply its three receiver bits.
        self.tap(238,90)
        assert self.val('radio_want_notch')==1 and self.val('panel_notch_preferred')==1
        self.tap(238,90)
        assert self.val('radio_want_notch')==1 and self.val('panel_notch_preferred')==2
        self.tap(238,90)
        assert self.val('radio_want_notch')==0
        self.tap(332,90); self.tap(422,90)
        assert self.val('radio_want_nb')==1 and self.val('radio_want_nr')==1
        im.put(im.addr['radio']+40,words(1,1,0))
        self.hold(332,90)
        self.check(nb=50,depth=8,blank=50,level=4)
        self.wheel(MULTI,4)
        self.tap(420,84)
        self.wheel(MULTI,4)
        self.tap(420,144)
        self.wheel(MULTI,-8)
        self.check(nb=51,depth=9,blank=48)
        self.draw();self.capture("control-nb")
        self.hold(420,84)
        assert im.string(im.call('radio_ui_multi_role'))=='NB DEP'
        self.wheel(MULTI,-4)
        self.check(depth=8)
        self.tap(443,12)
        assert im.string(im.call('radio_ui_multi_role'))=='kHz'
        self.key(FUNC);self.hold(421,91)
        self.wheel(MULTI,4);self.check(level=5)
        self.draw();self.capture("control-nr")
        self.hold(423,25)
        assert im.string(im.call("radio_ui_multi_role"))=='NR LEV'
        self.setstation(439540000,FM);self.draw()
        assert im.string(im.call("radio_ui_multi_role"))=='kHz'
        self.setstation(7072400,USB);self.draw()
        self.key(FUNC);self.hold(239,93)
        assert self.val('radio_want_notch')==1
        im.put(im.addr['radio']+48,words(1))
        self.tap(429,84)
        self.wheel(MULTI,12)
        self.check(notch=2,pos=1030,width=2)
        self.draw();self.capture("control-notch")
        im.call('p2_panel_save',BUF)
        self.val('panel_notch_hz',500)
        im.call('p2_panel_load',BUF)
        self.check(pos=1030,width=2)
        self.key(PUSH)
        self.key(FUNC);self.hold(148,90)
        self.check(agc=7)
        self.wheel(MAIN,12);self.check(agc=10)
        self.draw();self.capture("control-agc")
        self.hold(410,191);self.check(agc=7)
        self.tap(60,194);self.wheel(MAIN,-16);self.check(agc=255)
        self.hold(410,191);self.check(agc=2)
        self.key(EXIT)
        assert not self.val('radio_want_hz')
        print(self.prefix+'P.AMP/ATT, NB (3), NR, AN/MN, WIDTH, AGC + OFF/DEF, assigned control released on mode change passed',flush=True)
        self.key(FUNC);self.hold(146,159)
        g=im.call("vox_gain")
        self.wheel(MULTI,4)
        assert im.call('vox_gain')==min(g+1,100) and not im.call('vox_on')
        self.draw();self.capture("control-vox")
        self.key(EXIT)
        self.key(FUNC);self.hold(426,163)
        self.wheel(MULTI,4)
        self.draw();self.capture("control-moni")
        self.key(EXIT)
        self.key(FUNC);self.hold(49,168)
        assert im.call('txfreq_split') and im.call('txfreq_split_hz')==7072400
        self.key(EXIT)
        self.keyq.append(XFC);self.event(0,XFC,1)
        self.wheel(MAIN,20)
        assert im.call('txfreq_split_hz')==7077000,im.call('txfreq_split_hz')
        self.keyq.append(-XFC);self.event(0,XFC,0)
        self.draw(); self.capture('control-split')
        self.tap(440,77);self.tap(431,176)
        self.settle(7077000,USB)
        assert im.call('txfreq_split_hz')==7072400
        self.key(FUNC);self.tap(49,168);self.key(EXIT)
        assert not im.call('txfreq_split')
        print(self.prefix+'VOX gain and MONI level without keying, Quick SPLIT and XFC + MAIN, VFO A/B swap passed',flush=True)
        self.tap(51,253);self.tap(141,250)
        self.wheel(MAIN,-4);self.check(ref2=-1)
        self.capture('control-ref')
        self.hold(250,148);self.check(ref2=0)
        self.key(EXIT)
        self.tap(234,250);self.tap(330,250)
        self.check(speed=1,marker=1)
        self.tap(45,253)
        self.key(MSCOPE);self.check(scope=1)
        self.key(MSCOPE);self.check(scope=0)
        self.long(MSCOPE);self.check(scope=2)
        self.hold(421,253)
        self.capture('control-scope')
        self.key(EXIT)
        self.setstation(7072000,2);self.draw()
        self.key(FUNC);self.tap(336,165);self.key(EXIT)
        self.tap(237,81)
        self.check(qtr=1)
        self.wheel(MAIN,12);assert not self.val('radio_want_hz')
        self.wheel(MAIN,4)
        assert self.val('radio_want_hz')==7072010,self.val('radio_want_hz')
        self.indicators()
        print(self.prefix+'scope page 2 speed, marker, REF step + DEF, M.SCOPE short/hold, CW 1/4 tuning passed',flush=True)
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')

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
    for en in (1,0):Controls(opt,en).exercise()
if __name__=="__main__":main()
