"""Optional CI regression test. Run only on Linux, using a fresh disposable
Wine prefix controlled by the developer. COM73 and COM74 must both be unused. Set SDZIP to the original P2.5 SD package. No RF hardware.
Usage: WINEPREFIX=... python3 tests/wine_pty.py /absolute/path/desk.test.exe
"""
import os
import pty
import select
import subprocess
import sys
import time
import tty
import zlib
import zipfile
from pathlib import Path

prefix = Path(os.environ["WINEPREFIX"]).resolve()
assert sys.platform.startswith("linux") and prefix.is_dir()
port = prefix / "dosdevices/com73"
assert not os.path.lexists(port), "COM73 must be unused"
master, slave = pty.openpty()
tty.setraw(slave)
target = os.ttyname(slave)
assert target.startswith("/dev/pts/")
control = prefix / 'dosdevices/com74'
assert not os.path.lexists(control), 'COM74 must be unused'
aux, auxslave=pty.openpty()
tty.setraw(auxslave)
auxtarget=os.ttyname(auxslave)
assert auxtarget.startswith('/dev/pts/')
control.symlink_to(auxtarget)
port.symlink_to(target)
proc = None
try:
    proc = subprocess.Popen(
        ["wine64", str(Path(sys.argv[1]).resolve()), "-test.run", "^TestWinePTY$", "-test.v"],
        env={**os.environ, "DISPLAY": "", "STATION_DESK_WINE_PTY": "isolated-pty73"},
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
    )
    deadline = time.monotonic() + 55
    data = b""
    frequency = b"\x00\x40\x07\x14\x00"
    mode = b"\x01\x02"
    frames, id_count = [], 0
    settings={
        "0125":"00","0126":"00","0127":"00","0131":"01","0132":"01","0109":"00",
        "0110":"0128","0111":"00","0112":"00","0113":"0128","0116":"0128","0118":"02",
        "0119":"01","0133":"00","0134":"00","0087":"01","0088":"00","0036":"03",
        "0037":"04","0092":"00","0093":"00","0094":"01",
    }
    console_data = b""
    log_cmds=[]
    greet_at = None
    banner = b"\r\nFusion P2.5 / ShackBox (FreeRTOS V11.1.0, LVGL 9.2.2)\r\n"
    while proc.poll() is None:
        assert time.monotonic() < deadline, "test deadline exceeded"
        if greet_at and time.monotonic() > greet_at:
            os.write(aux,banner+b"\r\n  0.002 W     OS old warning\r\nic705> ")
            greet_at=None
        ready=select.select([master,aux], [], [], 0.03)[0]
        if aux in ready:
            console_data+=os.read(aux,1024)
            while b'\r' in console_data:
                q,console_data=console_data.split(b'\r',1)
                log_cmds.append(q)
                assert q in (b'info',b'rxcheck',b'shot',b'get LANG.TXT')
                if q==b'info':
                    incoming=b" 15.001 W   SD delayed write\r\n 15.350 E   AUDIO buffer overrun\r\n" if len(log_cmds)>2 else b''
                    txt=incoming+banner+b'USB address 1, 25 requests, 1 bus resets, 15 bytes in, 1 out\r\n'
                    txt+=b'Heap: 1600000 bytes (10 of them after BOOT.BIN), 822500 free, at least 788800 free since the start\r\n'
                    txt+=b'LVGL: the whole screen in 450 us; %d rounds, the slowest 20 ms, 9 ms copying to the LCD\r\n' % (2234 if incoming else 1234)
                    txt+=b'Fusion live: ready=1 src=DC input=13760 pack=7552 ichg=64 on=1 charging=1 lang=ZH page=WEATHER site=FIXED dcin=1 usb=1 wake=0408 keep=1\r\nFusion time: src=5 gps=1 auto=1 net=1 state=3 last=1798596000 rtt=100 page=0\r\nFusion panel: hz=439540000 mode=FM knob=kHz rit=0 dup=1 off=5000000 dir=1 val=5000100 step=100 tx=434539900\r\nFusion IF: fil=1 nominal=15000 bw=15000 sft=0 a=0 b=0 soft=0 page=0 sel=1 peek=0\r\nFusion home: vfo=0 lock=0 scale=0 mem=0 call=0 fine=0 qtr=0 scope=2 speed=0 mark=0 ref2=0\r\nFusion RX: agc=0 notch=0 pos=1000 width=1 nbLevel=50 depth=8 blank=50 nr=0 level=4\r\n'
                    txt+=b'CI-V USB: ON, address A4; 17 frames, 0 NG\r\n'
                    txt+=b'USB Audio: OFF; 0 packets, 0 samples to the PC, 0 stream starts; dropped 0 (full) 0 (stall), 0 underruns\r\n'
                elif q==b'shot':
                    txt=b'shot 480 272 RGB565 261120\r\n'+b'\x00\xf8'+b'ic705> '+b'\x00'*(261120-9)
                elif q==b'get LANG.TXT':
                    with zipfile.ZipFile(os.environ['SDZIP']) as zf:
                        lang=zf.read(next(n for n in zf.namelist() if n.endswith('/IC-705/LANG.TXT')))
                    txt=b'get LANG.TXT %d 0 %d\r\n'%(len(lang),len(lang))+lang+b'crc %08x\r\n'%zlib.crc32(lang)
                elif len(log_cmds)>2:
                    txt=b"rxcheck: 51 polls in ~800 ms, 0 answered, 51 with no reply; 0 status words\r\nthe DSP is NOT answering: no status words in ~800 ms\r\n"
                else:
                    txt=b"rxcheck: 51 polls in ~800 ms, 51 answered, 0 with no reply; 51 status words\r\nthe DSP is answering\r\n"
                os.write(aux,q+b'\r\n'+txt[:28])
                time.sleep(.015)
                remaining=memoryview(txt[28:]+b'ic705> ')
                while remaining:
                    assert time.monotonic() < deadline and proc.poll() is None
                    if select.select([], [aux], [], .2)[1]:
                        remaining=remaining[os.write(aux,remaining[:4096]):]
        if master not in ready:
            continue
        data += os.read(master, 2048)
        while b"\xfd" in data:
            req, data = data.split(b"\xfd", 1)
            assert req.startswith(b"\xfe\xfe\xa4\xe0"), req.hex()
            cmd = req[4:]
            frames.append(cmd.hex())
            if cmd.hex().startswith('1a05'):
                assert len(cmd)==4
                reply=cmd+bytes.fromhex(settings.pop(cmd[2:].hex()))
            elif cmd == b"\x19\x00":
                id_count += 1
                if id_count == 4:
                    greet_at=time.monotonic()+1.0
                    continue
                reply = cmd + b"\xa4"
            elif cmd == b"\x03":
                reply = cmd + frequency
            elif cmd == b"\x04":
                reply = cmd + mode
            elif cmd == b"\x1c\x00":
                reply = cmd + b"\x00"
            elif cmd == b"\x15\x02":
                reply = cmd + b"\x01\x20"
            elif cmd == b"\x05\x00\x00\x50\x45\x01":
                frequency = cmd[1:]
                reply = b"\xfb"
            elif cmd == b"\x06\x05\x01":
                mode = cmd[1:]
                reply = b"\xfb"
            else:
                raise ValueError(f"Unexpected command {cmd.hex()}")
            # Include local echo and a transceive broadcast. Fragment the answer.
            os.write(master, req + b"\xfd\xfe\xfe\x00\xa4\x03\x00\xfd\xfe")
            time.sleep(.002)
            os.write(master, b"\xfe\xe0\xa4" + reply + b"\xfd")
    print(proc.stdout.read().decode("utf-8", "replace"), end="")
    print("CI-V", len(frames), "frames", ", ".join(frames))
    assert proc.returncode == 0 and id_count == 4 and len(frames) == 48 and not settings
    assert log_cmds==[b'info',b'rxcheck']*2+[b'get LANG.TXT',b'shot'],log_cmds
    print('P2.5',', '.join(c.decode() for c in log_cmds))
finally:
    if proc is not None and proc.poll() is None:
        proc.kill()
        proc.wait()
    if port.is_symlink() and os.readlink(port) == target:
        port.unlink()
    if control.is_symlink() and os.readlink(control) == auxtarget:
        control.unlink()
    os.close(aux)
    os.close(auxslave)
    os.close(master)
    os.close(slave)

