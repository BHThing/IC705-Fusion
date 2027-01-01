#!/usr/bin/env python3
"""Exercise the actual card image's LVGL time controls, clock and SNTP
wire path. Fake only the TI socket API, time samples and panel inputs."""
import argparse, struct, socket
from pathlib import Path
from unicorn.arm_const import UC_ARM_REG_SP as SP
import test_target_language as target
from test_fusion_start_arm import REGS, words
from test_fusion_p22_dials_arm import SAVED, EVENT, MULTI, MAIN, EXIT, PUSH
from test_fusion_p23_home_arm import Home

BUF=EVENT+700
SERVER=1798596000  # reproducible test fixture, never a live clock

class Clock(Home):
    def info(self):
        im=self.im
        im.call("p2_clock_info",BUF,self.now)
        assert im.integers(BUF)[0]==0x334b4c43
        host=im.string(BUF+12)
        auto,gps,source=im.get(BUF+77,3)
        rev,sync,rtt,age,delay,online,state=im.integers(BUF+80,7)
        return host,auto,gps,source,sync,rtt,online,state

    def exercise(self):
        im=self.im
        im.call("p2_clock_init",0)
        im.call("settings_get",SAVED)
        # A P2.2 quarter-hour setting, with no tag for five-minute steps.
        im.put(SAVED+121,bytes([32]))
        im.put(SAVED+309,bytes(3))
        im.put(SAVED+314,bytes(1))
        im.call("settings_set",SAVED)
        assert im.call("tz_clock_offset_min")==480
        self.tap(346,11)
        assert im.call("p2_time_view")==1
        self.tap(282,237)
        self.draw()
        assert im.call("menu_ui_is_open")
        self.tap(202,124)
        self.wheel(MAIN,4)
        self.draw()
        self.capture("time-zone")
        assert im.call("tz_clock_offset_min")==485
        self.wheel(MAIN,-98*4)
        assert im.call("tz_clock_offset_min")==0xfffffffb
        self.wheel(MAIN,-168*4)
        assert im.call("tz_clock_offset_min")==(-840&0xffffffff)
        self.wheel(MAIN,340*4)
        assert im.call("tz_clock_offset_min")==840
        self.wheel(MAIN,-72*4)
        assert im.call("tz_clock_offset_min")==480
        self.tap(202,124)
        self.tap(185,65)
        assert im.call("tz_clock_auto")==1
        self.tap(185,65)
        assert im.call("tz_clock_auto")==0
        for _ in range(7):
            if not im.call("menu_ui_is_open"): break
            self.key(EXIT)
        assert not im.call("menu_ui_is_open")
        self.now+=2000
        self.draw()
        print(self.prefix+"legacy timezone -> actual SET, MAIN +5, -00:05, clamps, auto/manual, return passed",flush=True)
        self.tap(346,11)
        assert im.call('p2_time_view')==1
        self.tap(382,100)
        self.capture("time-offline")
        assert self.info()[:3]==('ntp.nict.jp',1,1),self.info()
        assert self.info()[-2:]==(0,1)
        gps=[0]
        self.intercept("timeset_unix",lambda c:gps[0])
        assert im.call("tz_clock_offset_min")==480
        # Exercise the real NTP datagrams on a private pair of localhost
        # sockets. Map the synthetic IP:123 to this process's ephemeral port.
        client,peer=[socket.socket(socket.AF_INET,socket.SOCK_DGRAM) for _ in range(2)]
        for endpoint in (client,peer):
            endpoint.bind(("127.0.0.1",0))
            endpoint.settimeout(2)
        dns=[]; sent=[]; closed=[]
        kind="normal"
        def read(c,n):
            return c.reg_read(REGS[n]) if n<4 else im.integers(c.reg_read(SP)+(n-4)*4)[0]
        def resolve(c):
            dns.append(im.get(read(c,0),read(c,1)).decode())
            if kind=="dns": return -1
            im.put(read(c,2),words(0xc0000254))
            return 0
        def tx(c):
            assert read(c,2)==48
            buf=im.get(read(c,1),48)
            assert buf[0]&7==3 and any(buf[40:])
            addr=im.get(read(c,4),read(c,5))
            assert addr[2:8]==bytes.fromhex("007bc0000254"),addr
            sent.append((buf,addr))
            return client.sendto(buf,peer.getsockname())
        def rx(c):
            expected,addr=sent[-1]
            qry,origin=peer.recvfrom(1024)
            assert origin==client.getsockname() and qry==expected
            assert read(c,2)>=48
            reply=bytearray(48)
            reply[:4]=bytes([0x24,2,6,0xf0])
            reply[24:32]=qry[40:48]
            reply[32:48]=struct.pack(">II",SERVER+2208988800,0x20000000)*2
            if kind=="echo": reply[31]^=4
            if kind=="peer": addr=addr[:7]+bytes([0x55])+addr[8:]
            if kind=="port": addr=addr[:3]+bytes([0x7a])+addr[4:]
            if kind=="alarm": reply[0]|=0xc0
            if kind=="slow": reply[44]=0xa0
            if kind=="rate":
                reply[1]=0
                reply[12:16]=b"RATE"
            if kind=="deny":
                reply[1]=0
                reply[12:16]=b"DENY"
            assert peer.sendto(reply,origin)==48
            inbound,sender=client.recvfrom(256)
            assert sender==peer.getsockname() and inbound==reply
            im.put(read(c,1),inbound)
            im.put(read(c,4),addr)
            return 48
        self.intercept("sl_NetAppDnsGetHostByName",resolve)
        self.intercept("sl_Socket",lambda c:7)
        self.intercept("sl_Bind",lambda c:0)
        self.intercept("sl_SetSockOpt",lambda c:0)
        self.intercept("sl_SendTo",tx)
        self.intercept("sl_RecvFrom",rx)
        self.intercept("sl_Close",lambda c:closed.append(read(c,0)) or 0)
        def run(online=1,advance=0):
            self.now+=advance
            self.tick()
            im.call("p2_time_wifi",online,self.now)
        def refresh():
            self.now+=320
            self.draw()
        run(1,2700)
        assert self.info()[-1]==2 and dns==['ntp.nict.jp'],(self.info(),dns)
        run(1,58)
        assert self.info()[4:]==(SERVER,100,1,3),self.info()
        assert im.call("utc_clock_unix")==SERVER
        assert im.call("utc_clock_get",BUF)==5 and closed==[7]
        refresh()
        self.capture("time-ntp")
        run(1,90000)
        assert len(sent)==1
        self.tap(232,100)
        assert self.info()[1:3]==(0,1)
        self.tap(386,99)
        run()
        assert len(sent)==2
        run(1,60)
        assert closed==[7,7] and self.info()[4:]==(SERVER,102,1,3)
        # A burst of manual attempts is coalesced. Then exercise the
        # scheduled retry and rejection paths at the socket boundary.
        self.tap(386,99)
        run()
        assert len(sent)==2
        self.tap(232,100)
        for what,state in [('dns',4),('peer',6),('port',6),('echo',7),('alarm',7),('slow',7)]:
            kind=what
            run(1,3700000)
            if kind!="dns":
                run(1,40)
                assert self.info()[-1]==2,(kind,self.info())
                run(1,3100)
            assert self.info()[-1]==state and self.info()[4]==SERVER,(kind,self.info())
            assert im.call("utc_clock_unix")!=SERVER
            count=len(sent)
            run(1,2000)
            assert len(sent)==count
            if kind=="echo":
                refresh()
                self.capture("time-retry")
        kind="rate"
        run(1,3700000)
        run(1,40)
        assert self.info()[-1]==8
        count=len(sent)
        run(1,120000)
        assert len(sent)==count
        kind="deny"
        run(1,3600000)
        run(1,40)
        assert self.info()[-1]==9
        count=len(sent)
        run(1,7200000)
        assert len(sent)==count
        refresh()
        self.capture("time-deny")
        kind="normal"
        # Change the rejected host from the touch keyboard. A literal
        # IPv4 server must not call the resolver.
        self.tap(215,145)
        self.tap(70,235)
        for char in '192.0.2.84':
            i='1234567890qwertyuiopasdfghjkl-zxcvbnm.'.index(char)
            self.tap(33+46*(i%10),87+36*(i//10))
        self.tap(245,236)
        assert self.info()[0]=='192.0.2.84'
        old=len(dns)
        run(1,1000)
        run(1,55)
        assert self.info()[-1]==3 and len(dns)==old
        self.tap(232,100)
        assert self.info()[1:3]==(0,1)
        assert len(closed)==len(sent)
        print(self.prefix+"DNS, wrong IP/port, echo, LI alarm, invalid timing, RATE, DENY, literal IPv4 recovery passed",flush=True)
        peer.close()
        client.close()
        gps[0]=SERVER+1
        assert im.call('utc_clock_get',BUF)==4
        gps[0]=0
        assert im.call('utc_clock_get',BUF)==5
        gps[0]=SERVER+25
        assert im.call("utc_clock_get",BUF)==4
        assert im.call("utc_clock_unix")==gps[0]
        refresh()
        self.capture('time-gps')
        self.tap(215,145)
        assert im.call("p2_time_view")==3
        self.capture('time-server')
        self.tap(70,235)
        self.tap(241,237)                    # empty is invalid
        assert im.call('p2_time_view')==3
        for char in '192.0.2.84':
            i='1234567890qwertyuiopasdfghjkl-zxcvbnm.'.index(char)
            self.tap(33+46*(i%10),87+36*(i//10))
        self.tap(245,236)
        assert im.call("p2_time_view")==1 and self.info()[0]=='192.0.2.84',self.info()
        self.tap(222,144); self.tap(410,21); self.tap(243,239)
        assert self.info()[0]=='ntp.nict.jp'
        self.tap(81,237)
        assert im.call("p2_time_view")==2
        self.capture('time-manual')
        self.wheel(MAIN,4)
        self.key(PUSH)
        self.wheel(MULTI,4)
        self.wheel(MULTI,-4)
        assert not self.val('radio_want_hz')
        self.tap(156,235)
        assert im.call('p2_time_view')==1
        assert self.info()[1:3]==(0,0)
        assert im.call("utc_clock_get",BUF)==7
        assert abs(im.call('utc_clock_unix')-gps[0]-365*86400)<4
        # Move from Dec 30 2027 to Feb 2028. Clamp the day to 29.
        # Move to 2029, clamp to 28. The rotary steps must leave RF alone.
        for year,day in [(2028,29),(2029,28)]:
            self.tap(81,237)
            assert im.call("p2_time_view")==2
            self.wheel(MAIN,4)
            self.key(PUSH)
            if year==2028: self.wheel(MULTI,-40)
            self.tap(156,235)
            assert im.call('p2_time_view')==1
            assert im.call('utc_clock_get',BUF)==7
            t=im.call('timeset_unix_of',year,2,day,2,0,25)
            assert t and abs(im.call('utc_clock_unix')-t)<7,(year,day,t,im.call('utc_clock_unix'))
            assert not self.val('radio_want_hz')
        self.tap(77,102)
        assert im.call("utc_clock_get",BUF)==4
        self.tap(217,101)
        assert self.info()[1:3]==(1,1)
        self.key(EXIT)
        assert im.call('p2_time_view')==0
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        self.tap(346,11)
        assert im.call('p2_time_view')==1
        self.tap(424,19)
        im.call('menu_ui_update',0,budget=28000000)
        self.draw()
        self.capture('time-wlan')
        assert not im.call('p2_time_view') and im.call('menu_ui_is_open')
        assert not self.val('radio_tx') and not im.call('tx_guard_enabled')
        print(self.prefix+'clock: leap and common year, Wi-Fi shortcut, offline, stub DNS + loopback datagrams for UDP 123, automatic, sync now, GPS priority, server edit, manual local, dial isolation, EXIT passed')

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
    for en in (1,0): Clock(opt,en).exercise()
if __name__=="__main__": main()
