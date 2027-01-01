#!/usr/bin/env python3
"""Independent, local-only SNTP interoperability for IC-705 Fusion P2.4.
Run from the root of the unpacked & built source tree with its own matching
SD package, chronyd (tested with Debian chrony 4.6.1), and ARM test deps.
python3 firmware/tools/test_fusion_p24_peer.py --sd /path/to/IC705-Fusion-P2.4-SD --chronyd /usr/sbin/chronyd --task

Requires an ordinary non-root user on Linux. A temporary chronyd in -x
mode serves this computer's clock on a random loopback-only UDP port.
It doesn't discipline the OS clock, contact an upstream, expose a LAN
service, or connect to a radio. Task mode simulates module startup, network events and unrelated services.
The TI socket, GPS and LVGL/panel I/O are simulated in both modes. The client packet and the server reply are unmodified.
Long waits are accelerated in xTickCount, not in the host or server clock.
"""
import pwd, argparse, datetime as dt, os, socket, struct, subprocess, sys, tempfile, time
from pathlib import Path
from contextlib import contextmanager, closing
from shutil import which
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--sd", type=Path, required=True)
ap.add_argument("--chronyd", type=Path, default=which("chronyd"))
ap.add_argument("--out",type=Path)
ap.add_argument("--task",action="store_true",help="also exercise wifi_init, wifi_task and the ARM IPv4 event callback")
opt=ap.parse_args()
if not __debug__ or os.getuid()==0 or not opt.chronyd:
    raise SystemExit("Use assertions, a non-root account and a trusted chronyd.")
sys.path.insert(0,str(Path("firmware/tools").resolve(strict=True)))
from test_fusion_p23_clock_arm import Clock, BUF, REGS, SP, words, target
target.SD=opt.sd.resolve(strict=True)
opt.with_card_font=True
opt.ui=None
if opt.out:
    opt.out.mkdir(exist_ok=True,parents=True)
LO="127.0.0.1"
@contextmanager
def local_peer():
    with tempfile.TemporaryDirectory() as d:
        path=Path(d)/"chrony.conf"
        with closing(socket.socket(socket.AF_INET,socket.SOCK_DGRAM)) as probe:
            probe.bind((LO,0))
            port=probe.getsockname()[1]
        assert port>1024
        path.write_text(f"""bindaddress {LO}
port {port}
cmdport 0
bindcmdaddress /
pidfile {d}/clock.pid
allow {LO}/32
local stratum 8
""")
        proc=subprocess.Popen([str(opt.chronyd.resolve(strict=True)),"-4","-x","-U","-u",pwd.getpwuid(os.getuid()).pw_name,"-n","-d","-f",str(path)],cwd=d,stdin=subprocess.DEVNULL)
        try:
            # The ARM image initialization normally takes longer than startup.
            yield (LO,port),proc
        finally:
            proc.terminate()
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
class WirelessTask:
    """Enter wifi_init and run the real task between its NWP polling points.
    A connected module and network events are provided by this test, not a radio.
    The processor state and a private stack are kept across scheduler turns."""
    def __init__(self,test):
        from elftools.elf.elffile import ELFFile
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import UC_ARM_REG_LR as LR, UC_ARM_REG_PC as PC
        self.test=test
        im=self.im=test.im
        running=None
        with (target.ROOT/'firmware/src/build/app/APP.elf').open('rb') as f:
            module=None
            for symbol in ELFFile(f).get_section_by_name('.symtab').iter_symbols():
                if symbol['st_info']['type']=='STT_FILE': module=symbol.name
                if module=='wifi.c' and symbol.name=='running':
                    assert symbol['st_size']==4 and running is None
                    running=symbol['st_value']
        assert running
        self.cpu=c=im.cpu
        self.slots=[]
        self.steps=0
        self.address=False
        self.resume=None
        self.context=None
        self.stack=target.STACK-0x60000
        self.msg=self.stack+4096
        im.put(self.stack-8192, b'\x5a'*8192)
        def create(cpu):
            assert cpu.reg_read(REGS[0])==im.addr['wifi_task']
            assert im.string(cpu.reg_read(REGS[1]))=='wifi'
            assert cpu.reg_read(REGS[2])==2048
            self.slots.append(cpu.reg_read(REGS[0]))
            return 1
        h=test.intercept('xTaskCreate',create)
        im.call("wifi_init")
        im.call("wifi_init")
        c.hook_del(h)
        assert len(self.slots)==1
        self.resume=self.slots[0]
        # No SD network credentials. Force initial virtual module state,
        # then exercise the delivered Wi-Fi event handlers and scheduler.
        im.put(im.addr['ic705_dir'],words(0))
        im.call('wifi_file_load')
        im.call('wifi_set_on',1)
        im.put(running,words(1))
        self.polls=[]
        for name in ('vPortTaskUsesFPU','wifi_roots_poll','nwp_wait',
                     'netcon_config','tci_server_config','heard_run_settings','heard_run_poll',
                     'netcon_poll','udp_peer_poll','udp_bcast_poll','udp_psk_poll','tcp_client_poll','tcp_stream_poll'):
            test.intercept(name,lambda c:0)
        # No pass-through to peripheral I/O or other network services.
        for name in ('sl_WlanPolicySet','sl_WlanRxStatStart','sl_WlanGet','sl_NetCfgGet'):
            if name in im.addr:test.intercept(name,lambda c:0xffffffff)
        def observed(cpu):
            self.polls.append((cpu.reg_read(REGS[0]),cpu.reg_read(REGS[1])))
            # Returning None continues into the unmodified client.
        test.intercept("p2_time_wifi",observed)
        def cut(cpu,address,size,unused):
            self.resume=cpu.reg_read(LR)
            self.steps+=1
            cpu.reg_write(PC,target.RETURN)
        x=im.addr['nwp_poll']
        c.hook_add(UC_HOOK_CODE,cut,begin=x,end=x)
    def turn(self,connected):
        from unicorn.arm_const import UC_ARM_REG_LR as LR, UC_ARM_REG_PC as PC
        im=self.im
        c=self.cpu
        if bool(connected)!=self.address:
            self.address=bool(connected)
            # SL_NETAPP_EVENT_IPV4_ACQUIRED (1) / IPV4_LOST (8)
            im.put(self.msg,words(1 if connected else 8,0xc0000255,0xc0000201,0xc0000201))
            im.call('wifi_netapp_event',self.msg)
        assert im.call('wifi_address',0)==(0xc0000255 if connected else 0)
        old=self.steps
        previous=c.context_save()
        if self.context is None:
            c.reg_write(SP,self.stack)
            c.reg_write(LR,target.RETURN)
            c.reg_write(REGS[0],0)
        else:
            c.context_restore(self.context)
        c.emu_start(self.resume,target.RETURN,count=1000000)
        assert self.steps==old+1 and c.reg_read(PC)==target.RETURN
        assert len(self.polls)==self.steps and self.polls[-1]==(int(connected),self.test.now),self.polls
        assert im.get(self.stack-8192,256)==b'\x5a'*256
        self.context=c.context_save()
        c.context_restore(previous)


class Interop(Clock):
    def verify(self,peer,process):
        im=self.im
        im.call("p2_clock_init",0)
        self.intercept("timeset_unix",lambda c:0)
        self.tap(346,11)
        assert im.call("p2_time_view")==1
        assert process.poll() is None, "local chronyd failed"
        requests,answers,closed=[],[],[]
        client=[None]
        def arg(c,k):
            return c.reg_read(REGS[k]) if k<4 else im.integers(c.reg_read(SP)+(k-4)*4)[0]
        def lookup(c):
            assert im.get(arg(c,0),arg(c,1))==b"ntp.nict.jp"
            im.put(arg(c,2),words(0xc0000254)) # testing-only IP mapped to loopback
            return 0
        def make_socket(c):
            assert client[0] is None
            client[0]=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
            client[0].settimeout(3)
            return 7
        def bind_socket(c):
            assert arg(c,0)==7
            client[0].bind((LO,0))
            return 0
        def close_socket(c):
            assert arg(c,0)==7 and client[0]
            client[0].close()
            client[0]=None
            closed.append(7)
            return 0
        fault=["normal"]
        def send(c):
            if fault[0]=="send-busy": return 0xffffffff-104
            data=im.get(arg(c,1),arg(c,2))
            addr=im.get(arg(c,4),arg(c,5))
            assert arg(c,0)==7 and len(data)==48 and data[0]&7==3
            assert addr[2:8]==bytes.fromhex("007bc0000254")
            requests.append((data,addr,time.time()))
            return client[0].sendto(data,peer)
        def receive(c):
            if fault[0]=="loss": return 0xffffffff-10
            reply,actual_peer=client[0].recvfrom(512)
            sent,addr,start=requests[-1]
            assert actual_peer==peer and len(reply)==48 and len(reply)<=arg(c,2)
            assert reply[0]&7==4 and reply[1]==8
            assert reply[24:32]==sent[40:48]
            server=int.from_bytes(reply[40:44],"big")-2208988800
            if server<0: server+=2**32
            assert int(start)-1<=server<=int(time.time())+1
            answers.append(server)
            im.put(arg(c,1),reply)
            im.put(arg(c,4),addr)
            return len(reply)
        for symbol,fn in [("sl_NetAppDnsGetHostByName",lookup),("sl_Socket",make_socket),
            ("sl_Bind",bind_socket),("sl_SetSockOpt",lambda c:0),("sl_Close",close_socket),
            ("sl_SendTo",send),("sl_RecvFrom",receive)]: self.intercept(symbol,fn)
        task=WirelessTask(self) if opt.task else None
        def visit(connected,ms):
            self.now=(self.now+ms)&0xffffffff
            im.put(im.addr["xTickCount"],words(self.now))
            if task: task.turn(connected)
            else: im.call("p2_time_wifi",connected,self.now)
            return self.info()
        def accept(n,kind):
            assert len(requests)==n and len(answers)==n-1
            info=visit(1,70)
            assert len(answers)==n and len(closed)==n
            assert info[4] in (answers[-1],answers[-1]+1) and info[5:]==(70,1,3),info
            assert im.call("utc_clock_get",BUF)==5 and im.call("utc_clock_unix")==info[4]
            print(self.prefix+kind,dt.datetime.fromtimestamp(info[4],dt.timezone.utc).isoformat(),"server stratum 8, client NTP, 70 simulated ms",flush=True)
        assert visit(0,100)[-1]==1 and not requests
        assert visit(1,2700)[-1]==2
        accept(1,"online")
        self.now+=320
        self.draw()
        self.capture("chrony")
        self.key(5)  # EXIT
        assert not im.call("p2_time_view")
        # No screen needs to be open. The next sync is due 3600 s after
        # the previous accepted reply, not upon visiting the time menu.
        im.call("p2_clock_info",BUF,self.now)
        seconds=im.integers(BUF+96)[0]
        assert 3595<=seconds<=3600,(seconds,self.now,self.info())
        visit(1,(seconds-1)*1000)
        assert len(requests)==1
        assert visit(1,1000)[-1]==2
        accept(2,"hourly-background")
        assert visit(0,6*3600000+10)[-1]==1
        assert im.call("utc_clock_get",BUF)==6 and len(requests)==2
        assert im.call("p2_ft_time",0,BUF)&0xffffffff==0xffffffff
        assert visit(1,10)[-1]==2
        accept(3,"online-after-6h")
        im.call("p2_clock_auto",0)
        assert visit(1,7200000)[-1]==0 and len(requests)==3
        assert im.call("p2_clock_request",self.now)==10
        assert visit(1,10)[-1]==2
        accept(4,"manual-query-with-auto-off")
        assert self.info()[1:3]==(0,1)
        # Both selectors read the same sub-second phase from the actual
        # ARM binary after the verified server reply. JT65 stays GPS only.
        im.call("p2_radio_read",0,BUF)
        phase,at,epoch,age,source=struct.unpack("<qIIII",bytes(im.get(BUF,24)))
        assert source==2 and at==self.now and age==0
        assert phase//1000==self.info()[4]
        for mode in (0,1):
            assert im.call("p2_ft_time",mode,BUF)==phase%86400000
        assert im.call("p2_ft_time",2,BUF)&0xffffffff==0xffffffff
        print(self.prefix+"PASS: precise phase read by ARM FT8/4 after chronyd, JT65 unchanged",flush=True)
        assert not self.val("radio_tx") and not im.call("tx_guard_enabled")
        assert len({data[40:48] for data,_,_ in requests})==len(closed)==4
        assert process.poll() is None and client[0] is None
        if task: print(self.prefix+"wifi_init + IPv4 events + wifi_task:",task.steps,"polls through delivered ARM code")
        print(self.prefix+"PASS: 4 standard requests and 4 original chronyd replies, no TX")
        if task:
            # Drop and restart IPv4 while an NTP reply is in flight.
            # Force tick wrap on the next transfer (49.7 days of uptime).
            im.call("p2_clock_auto",1)
            assert visit(1,15100)[-1]==2 and len(requests)==5
            old=self.info()[4]
            assert visit(0,40)[-1]==1 and client[0] is None
            assert len(answers)==4 and len(closed)==5
            assert visit(1,14990)[4]==old and len(requests)==5
            self.now=0xffffffe0
            assert visit(1,0)[-1]==2 and len(requests)==6
            assert visit(1,70)[5:]==(70,1,3)
            assert self.now==38 and len(answers)==5 and len(closed)==6
            # A user-confirmed date supersedes an in-flight reply.
            im.call("p2_clock_auto",0)
            im.call("p2_clock_auto",1)
            assert visit(1,15500)[-1]==2 and len(requests)==7
            manual=1830000000
            assert im.call('p2_clock_manual',self.now,manual)==1
            assert visit(1,120)[-1]==0 and len(answers)==5 and len(closed)==7
            assert im.call("utc_clock_get",BUF)==7
            assert im.call("p2_ft_time",1,BUF)&0xffffffff==0xffffffff
            assert im.call("utc_clock_unix")==manual
            # Simulate the nonblocking TI API under transient buffer
            # exhaustion, followed by datagram loss and timed recovery.
            im.call("p2_clock_auto",1)
            fault[0]='send-busy'
            assert visit(1,16000)[-1]==2 and len(requests)==7
            fault[0]='loss'
            assert visit(1,12)[-1]==2 and len(requests)==8
            for _ in range(29): assert visit(1,100)[-1]==2
            assert visit(1,100)[-1]==6 and client[0] is None
            assert len(closed)==8 and im.call("utc_clock_get",BUF)==7
            fault[0]='normal'
            assert visit(1,59999)[-1]==6 and len(requests)==8
            assert visit(1,1)[-1]==2 and len(requests)==9
            assert visit(1,70)[5:]==(70,1,3) and len(answers)==6 and len(closed)==9
            assert im.call("utc_clock_get",BUF)==5 and not im.call('p2_time_view')
            assert len(set(q[0][40:48] for q in requests))==9
            assert client[0] is None and not self.val("radio_tx") and not im.call("tx_guard_enabled")
            print(self.prefix+'EXTRA PASS: IP loss, in-flight manual override, 32-bit tick wrap, TX buffer busy, 3s timeout and 60s automatic recovery')
            print(self.prefix+'task totals:',task.steps,'polls,',len(requests),'requests,',len(answers),'accepted replies,',len(closed),'sockets closed')


with local_peer() as (peer,process):
    for english in (0,1):
        Interop(opt,english).verify(peer,process)
