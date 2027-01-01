#!/usr/bin/env python3
"""Render P2's first interactive screen from the shipped ARM APP.BIN body.
The LCD flush and user touches are simulated. No loader, FPGA, radio or actual
power sequencing is run. Compare all RGB565 pixels against the LVGL host build.
"""
import argparse
from pathlib import Path
import struct
from PIL import Image,ImageChops
from unicorn import UC_HOOK_CODE
import test_target_language as target
from test_fusion_picker_arm import words, REGS, fonts

class Screen:
    def __init__(self,options,english):
        self.opts=options
        self.prefix="en-" if english else ""
        self.im=im=target.Image("APP")
        im.cpu.mem_map(0xE8202000,4096)
        self.pixels=bytearray(480*272*2)
        def flush(cpu,address,size,data):
            src=cpu.reg_read(REGS[2])
            x,y,right,bottom=struct.unpack("<iiii",im.get(cpu.reg_read(REGS[1]),16))
            assert 0<=x<=right<480 and 0<=y<=bottom<272
            w=(right-x+1)*2
            for line in range(y,bottom+1):
                dest=(line*480+x)*2
                self.pixels[dest:dest+w]=im.get(src+(line-y)*w,w)
        self.now=2000
        self.tick()
        self.lcd=im.call("lv_port_init")
        self.indev=im.call("lv_indev_get_next",0)
        assert self.indev
        cb=im.addr["lv_display_flush_ready"]
        im.cpu.hook_add(UC_HOOK_CODE,flush,begin=cb,end=cb)
        im.call("lv_display_set_flush_cb",self.lcd,cb)
        self.en=int(english)
        if not english and options.with_card_font:
            target.languages(im)
            fonts(im)
        self.start()
    def start(self):
        self.im.call("p2_start_open",self.en)
        self.assert_state(True,False)
    def tick(self):
        self.now+=42
        self.im.put(self.im.addr["xTickCount"],words(self.now))
    def assert_state(self,active,off):
        assert self.im.call("p2_start_active")==int(active)
        assert self.im.call("p2_start_off")==int(off)
    def tap(self,x,y):
        for on in (1,0):
            self.tick()
            self.im.call("lv_port_touch",on,x,y)
            self.im.call("lv_indev_read",self.indev)
        # As in the running LVGL task, render pending layout before giving
        # the next press to newly-created controls.
        self.im.call("lv_refr_now",self.lcd,budget=150000000)
    def capture(self,label):
        self.tick()
        self.im.call("lv_refr_now",self.lcd,budget=150000000)
        rgb=target.rgb(self.pixels)
        fn=self.prefix+label+".png"
        if self.opts.out:rgb.save(self.opts.out/fn)
        if self.opts.ui:
            with Image.open(self.opts.ui/fn) as ref:
                ref=ref.convert('RGB')
                levels=[n>>shift for shift in (3,2,3) for n in range(256)]
                diff=ImageChops.difference(rgb.point(levels),ref.point(levels))
                assert diff.getbbox() is None,(fn,diff.getbbox(),diff.getextrema())
        return rgb
    def exercise(self):
        self.capture("boot")
        self.tap(437,18)
        self.capture("other-language")
        self.tap(437,18)
        self.tap(349,102)
        self.capture("stock")
        self.tap(47,234)
        self.assert_state(True,False)
        self.capture("cancel")
        self.tap(118,102)
        self.assert_state(False,False)
        self.start()
        self.capture("boot")
        self.tap(354,115)
        self.capture("stock")
        self.tap(363,239)
        self.assert_state(True,True)
        self.capture("shutdown")
        self.tap(100,111)
        self.tap(440,20)
        self.assert_state(True,True)
        print(('English' if self.en else 'Chinese')+' ARM: Fusion, language, stock instructions, cancel, power-off request and blocked touches OK')
def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sd',type=Path,required=True)
    parser.add_argument('--out',type=Path)
    parser.add_argument('--ui',type=Path)
    parser.add_argument('--with-card-font',action='store_true')
    a=parser.parse_args()
    if not __debug__:raise SystemExit('tests require assertions')
    if a.out:a.out.mkdir(exist_ok=True,parents=True)
    target.SD=a.sd.resolve()
    for en in (0,1): Screen(a,en).exercise()
    if a.ui: print("All 14 full ARM frames matched the simulator in RGB565.")
if __name__=='__main__':main()
