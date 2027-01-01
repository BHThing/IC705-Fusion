#!/usr/bin/env python3
"""Compare DC and GPS screens drawn by the ARM APP image to LVGL host
captures. Inject a POWER input and verify the actual power task's opt-in gate.
The last pair of tests continues into the actual shutdown logic with
simulated hardware and filesystem. No physical pack, radio or SD card."""
from pathlib import Path
import argparse
import struct
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR as LR, UC_ARM_REG_PC as PC, UC_ARM_REG_SP as SP
import test_target_language as target
from test_fusion_p21_arm import exercise as shutdown
from test_fusion_start_arm import Screen, words, REGS


class Panel(Screen):
    def intercept(self,symbol,callback):
        i=self.im
        def handler(cpu,address,size,unused):
            value=callback(cpu)
            if value is not None:
                cpu.reg_write(REGS[0],value)
                cpu.reg_write(PC,cpu.reg_read(LR))
        x=i.addr[symbol]
        return i.cpu.hook_add(UC_HOOK_CODE,handler,begin=x,end=x)

    def start(self):
        im=self.im
        self.prefix="en-" if self.en else "zh-"
        self.usb=0
        self.fix=1
        self.intercept("settings_ready",lambda c:1)
        self.intercept("usb_state",lambda c:self.usb)
        self.intercept("gps_wanted",lambda c:self.fix)
        self.root=im.call("p2_box",im.call("lv_layer_top"),0,0,480,272,0x080f19,0)
        self.battery(7552)
        im.call('p2_charge_open',self.root,0)

    def battery(self,mv,volts=0):
        self.im.put(self.im.addr['charger'],words(
            1,1,int(volts>0),0,0,500,0,0,0,0,mv,mv,volts,0,0,3,0,1))

    def arm(self):
        self.tap(315,244)
        assert self.im.call('p2_charge_armed')==1

    def power(self,case,through=None):
        im=self.im
        cpu=im.cpu
        # Default IDLE and flags left by this test's earlier cases.
        assert not im.call("dc_requested")
        hits=[]
        start=self.now
        im.put(im.addr["apo_off"],words(int(case=='timer')))
        im.put(im.addr["batt_off"],words(int(case=='low-battery')))
        im.put(im.addr["radio_tx"],words(int(case=='on-air')))
        def delay(c):
            self.now+=c.reg_read(REGS[0])
            assert self.now-start<1400
            im.put(im.addr["xTickCount"],words(self.now))
            return 0
        def stop(c):
            hits.append(self.now-start)
            c.emu_stop()  # power_task and app_switch_off do not return
        hooks=[self.intercept("vPortTaskUsesFPU",lambda c:0),
               self.intercept("dials_sample",lambda c:0),
               self.intercept("vTaskDelay",delay),
               self.intercept("power_key",lambda c:int(self.now-start>=5)),
               self.intercept("app_switch_off",stop)]
        cpu.reg_write(SP,target.STACK)
        cpu.emu_start(im.addr["power_task"],target.RETURN,count=2500000)
        assert cpu.reg_read(PC)==im.addr["app_switch_off"]
        for hook in hooks:
            cpu.hook_del(hook)
        assert hits==([1] if case in ("timer","low-battery") else [1005]),(case,hits)
        if through is not None:
            # Nothing may touch registers, the request, or the stack in
            # between the POWER decision and the actual shutdown code.
            shutdown(through,resume=im)
            return
        assert im.call("dc_requested")==int(case=="authorized"),case
        for flag in ('apo_off','batt_off','radio_tx'):
            im.put(im.addr[flag],words(0))
        print(self.prefix+'power',case,hits,flush=True)

    def pos_tap(self,x,y):
        self.tap(x,y)
        self.im.call('p2_place_tick')
        self.im.call('lv_refr_now',self.lcd,budget=150000000)

    def digits(self,chars):
        for ch in chars:
            i='123456789.0<'.index(ch)
            self.pos_tap(278+78*(i%3),72+56*(i//3))

    def exercise(self):
        im=self.im
        self.capture("charge")
        self.power("ordinary")
        self.arm()
        self.capture("armed")
        self.power("timer")
        self.power("low-battery")
        self.power("on-air")
        assert im.call('p2_charge_armed')
        self.now+=31000
        self.tick()
        im.call("p2_charge_update")
        self.capture("expired")
        self.power("expired")
        self.arm()
        self.usb=4
        self.battery(7510,13800)
        im.call("p2_charge_update")
        self.capture("both")
        assert not im.call("p2_charge_armed")
        self.power("usb")
        self.usb=0
        self.battery(8064)
        im.call("p2_charge_update")
        self.capture("high")
        self.battery(6848)
        im.call("p2_charge_update")
        self.capture("low")
        self.battery(7552)
        im.call("p2_charge_update")
        self.arm()
        im.call("p2_charge_close")
        im.call('lv_obj_clean',self.root)  # close and discard the old menu page
        self.power('left-page')
        im.call("p2_charge_open",self.root,0)
        self.capture("charge")
        self.arm()
        self.power("authorized")
        im.call('p2_charge_close')
        im.call('lv_obj_delete',self.root)

        gps=im.addr['gps']
        im.put(gps,words(1,1))
        im.put(gps+48,words(1,1,7,40000000,116000000,250))
        im.put(im.addr["gps_pos_valid"],words(1))
        im.put(im.addr["gps_pos_ms"],words(self.now))
        im.call("p2_place_open")
        im.call("p2_place_tick")
        self.capture("position")
        self.pos_tap(100,203)
        self.capture("freeze")
        self.pos_tap(115,242)
        self.now+=3500
        self.tick()
        assert im.call("p2_place_live",target.MEM+0x1000000)==0
        self.fix=0
        im.put(gps,words(0,0))
        im.call('p2_place_tick')
        self.pos_tap(352,206)
        self.capture("manual")
        self.pos_tap(197,95)
        self.digits('91')
        self.pos_tap(116,245)
        self.capture("bad-lat")
        self.pos_tap(412,21)
        self.digits("12.345678")
        self.pos_tap(199,176)
        self.digits("179.987654")
        self.capture("entered")
        self.pos_tap(116,245)
        self.capture("review")
        self.pos_tap(341,242)
        # Card owner receives RAM settings, but stub the physical save.
        saved=[]
        def saved_ok(c):
            saved.append(1)
            return 0
        self.intercept("settings_save",saved_ok)
        im.call("p2_place_card")
        im.call("p2_place_tick")
        assert saved==[1]
        p=target.MEM+0x1000000
        assert im.call('p2_place_saved',p)==1
        assert im.get(p,16)==struct.pack('<iiiBBH',-12345678,-179987654,0,2,90,0x7051)
        self.capture("manual-saved")
        print(self.prefix+'ARM GPS and DC controls passed',flush=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sd',type=Path,required=True)
    parser.add_argument('--ui',type=Path,required=True,help='test_fusion_p21.py captures')
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    if not __debug__:
        raise SystemExit('Run tests with assertions enabled')
    args.out.mkdir(exist_ok=False,parents=True)
    args.with_card_font=True
    target.SD=args.sd.resolve()
    for en in (0,1):
        Panel(args,en).exercise()
    ordinary=Panel(args,1)
    ordinary.power("ordinary",through="normal")
    confirmed=Panel(args,0)
    confirmed.capture("charge")
    confirmed.arm()
    confirmed.power("authorized",through="unplug")
    print('PASS. Both ARM languages, power request and controls, ordinary shutdown and authorized DC-to-sleep path.')

if __name__=='__main__':
    main()
