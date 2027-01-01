#!/usr/bin/env python3
"""Exercise the native LVGL front end with a temporary copy of a release
card. Each run launches another process. No real device, sockets or PTT."""
import argparse, os, re, shutil, subprocess, tempfile
from pathlib import Path
from PIL import Image
from test_fusion_p22 import STAMP, FW, SIM, hold, dial

USB="7072400 USB"
DV="145300000 DV"
CLOCK=(346,11)
HOST=(214,144)
ONCE=(386,96)
AUTO=(223,98)
GPS=(67,98)
EXIT="!EXIT"
FUNC="!FUNCTION"
W="wait 6000"
SAVE="p2bank save"
SNAP="?"
normal="ntp.nict.jp"

def enter(server):
    keys="1234567890qwertyuiopasdfghjkl-zxcvbnm."
    return [(33+46*(k%10),87+36*(k//10)) for k in map(keys.index,server)]

def exercise(package, out, root, loops):
    totals=[0,0,0,0]
    def run(label, *actions, radio=USB, checks=(), zone=False):
        name=lang+"-"+label
        lines=["sub J",STAMP if zone else STAMP.replace("zone 480",""),"radio "+radio,
               *([] if label.startswith("edge-") else ["scope 1000 FIX"]),"wait 3000"]
        images=[]
        for a in actions:
            if isinstance(a,tuple):
                lines+=["ui touch "+" ".join(map(str,a)), "wait "+str((a[2] if len(a)>2 else 0)+300)]
            elif a==SNAP: lines+=["p23diag","p21live","p22panel","p2state"]
            elif a.startswith("_"):
                images.append(lang+"-"+a[1:]+".png")
                lines+=["shot "+images[-1],"fit text"]
            elif a.startswith("!"): lines+=["ui key "+a[1:],"wait 320"]
            elif a.startswith("@"): lines+=hold(a[1:])
            else: lines.append(a)
        seq=out/(name+".sim")
        seq.write_text("\n".join(lines)+"\n")
        p=subprocess.run([SIM/"shackbox-card","-o",out,"-c",sd,
                          *(["-l"] if lang=="zh" else []),seq],env=env,cwd=FW,text=True,
                         stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=420,pass_fds=(disk.fileno(),))
        # Buffered UI output and the simulated serial port have independent
        # descriptors. A merged pipe can splice one record into another.
        log=p.stdout+"\n"+p.stderr
        (out/(name+".log")).write_text(log)
        assert not p.returncode and not any(s in log for s in ("on_air=1","handover ","TX=1","faults = 1")),(name,log[-600:])
        assert log.count("fit: 0 faults")==len(images),(name,log[-850:])
        for image in images:
            with Image.open(out/image) as im: assert im.size==(480,272) and len(im.getcolors(65536))>7,image
        parts=["P23 ","Fusion time: ","Fusion home: ","Fusion RX: ","Fusion IF: ","PANEL "]
        groups=[]
        for tag in parts:
            group=[s for s in log.splitlines() if s.startswith(tag)]
            assert len(group)==len(checks),(name,tag,len(group),len(checks),log[-900:])
            if tag.startswith("Fusion "): assert max([len(s) for s in group]+[0])<159
            groups.append([dict(re.findall(r"(\w+)=(.*?)(?= \w+=|$)",s)) for s in group])
        assert all(len(s)<159 for s in log.splitlines() if s.startswith(("Fusion live: ","Fusion panel: ")))
        for i,expected in enumerate(checks):
            actual={}
            for group in groups:
                actual.update({k:v for k,v in group[i].items() if k!="page"})
            assert actual["on_air"]=="0",(name,i,actual)
            actual["clock"]=groups[1][i]["page"]
            actual["agc"]=groups[3][i]["agc"]
            actual["width"]=groups[3][i]["width"]
            actual["nr"]=groups[3][i]["nr"]
            actual["level"]=groups[3][i]["level"]
            actual["code"]=groups[0][i]["code"]
            for k in ("fix","lo","hi","span","preview","passes","tracking","tuning"): actual[k]=groups[0][i][k]
            actual["ifpage"]=groups[4][i]["page"]
            if label=="preview":
                assert int(actual["passes"])>0,(name,i,actual)
                if i==1:
                    tuned=int(actual["hz"])
                    assert 436785000<=tuned<=436805000,(name,i,tuned)
                elif i>1: assert int(actual["hz"])==tuned,(name,i,tuned,actual)
            for k,v in expected.items(): assert actual[k]==str(v),(name,i,k,v,actual)
            totals[3]+=len(expected)
        totals[0]+=1
        totals[1]+=len(images)
        totals[2]+=len(checks)
        print(name,len(images),"frames",len(checks),"states",flush=True)

    env={k:v for k,v in os.environ.items() if not k.startswith("FUSION_")}
    env["FUSION_TRACE"]="1"
    disk=None
    for lang in ("zh","en"):
        sd=root/lang
        shutil.copytree(package/"IC-705",sd/"IC-705")
        shutil.copytree(FW/"sim/card/IC-705/SAT",sd/"IC-705/SAT")
        cfg=sd/"SHACKBOX/CONFIG"
        cfg.mkdir(parents=True)
        (cfg/"MEMORY.CSV").write_text("CH,FREQUENCY,MODE,NAME\n2,145.500000,FM,V\n7,432.500000,FM,U\n")
        # -c CARD normally copies files to RAM and discards all writes.
        # Mirror the simulator's FAT32 geometry, use the actual card driver,
        # and share only this unlinked temporary disk across the processes.
        if disk: disk.close()
        disk=tempfile.TemporaryFile(dir=root)
        fd=disk.fileno()
        env["FUSION_SIM_DISK_FD"]=str(fd)
        disk.truncate(66000*1024)
        media="/proc/self/fd/"+str(fd)
        def tool(*cmd):
            subprocess.run(cmd,check=True,pass_fds=(fd,),stdout=subprocess.DEVNULL,
                           env=dict(os.environ,MTOOLS_SKIP_CHECK="1"))
        tool("mkfs.fat","-F","32","-s","1",media)
        tool("mcopy","-s","-i",media,str(sd/"IC-705"),str(sd/"SHACKBOX"),"::")
        pick="192.0.2.84"
        run("time",SNAP,CLOCK,"_clock",ONCE,"_offline",SNAP,HOST,(70,235),(241,237),
            "_invalid-host",SNAP,*enter(pick),(246,236),AUTO,GPS,SNAP,"_all-off",
            (282,237),(203,125),*dial("MAIN",4),"_offset5",SNAP,EXIT,EXIT,EXIT,EXIT,
            W,SAVE,SNAP,zone=True,checks=[
              dict(utc=1798427523,auto=1,gps=1,net=0,state=1,clock=0,source=4,ntp=normal,zone=480),
              dict(last=0,clock=1,state=1,net=0),dict(clock=3,ntp=normal,hz=7072400),
              dict(clock=1,ntp=pick,gps=0,auto=0,net=0,state=0),
              dict(zone=485,hz=7072400,clock=0),dict(zone=485,auto=0,gps=0,ntp=pick)])
        run("resume-clock",SNAP,CLOCK,(81,237),"_manual",*dial("MAIN",4),"!MULTI_push",
            *dial("MULTI",-4),EXIT,SNAP,(81,237),*dial("MAIN",4),(158,235),SNAP,
            HOST,(410,21),(247,237),AUTO,GPS,"wait 1500",SNAP,EXIT,W,SAVE,
            checks=[dict(zone=485,ntp=pick,auto=0,gps=0),dict(clock=1,hz=7072400),
                    dict(clock=1,source=7,gps=0,auto=0),dict(clock=1,source=4,auto=1,gps=1,ntp=normal)])
        # Corrupt only the newest of two saved Fusion snapshots in a copy.
        # The previous host and choice must then be restored together.
        backups=[]
        for name in ("P2BANDA.BIN","P2BANDB.BIN"):
            path=root/(lang+name)
            tool("mcopy","-i",media,"::/SHACKBOX/CONFIG/"+name,str(path))
            b=path.read_bytes()
            assert len(b)==512
            backups.append((int.from_bytes(b[4:8],"little"),path,b))
        _,path,data=max(backups)
        def replace_bank(data):
            path.write_bytes(data)
            tool("mcopy","-o","-i",media,str(path),"::/SHACKBOX/CONFIG/"+path.name[len(lang):])
        replace_bank(data[:171])
        run("torn",SNAP,checks=[dict(ntp=pick,gps=0,auto=0,zone=485)])
        replace_bank(data)

        run("meters",SNAP,(115,121),(115,121),"_alc",SNAP,
            (151,121,1100),"_dashboard",(90,171),SNAP,
            (51,252),(141,250),*dial("MAIN",-12),"_ref",SNAP,EXIT,
            (234,250),(330,250),"_scope2",SNAP,(45,253),"!M.SCOPE","_scope-mini",SNAP,
            "!M.SCOPE","_scope-off",SNAP,"@M.SCOPE","_scope-full",SNAP,
            W,SAVE,checks=[dict(ntp=normal,gps=1,auto=1,scale=0,scope=2),
              dict(scale=2),dict(scale=2),dict(ref2=-3,hz=7072400),
              dict(speed=1,mark=1,ref2=-3),dict(scope=1),dict(scope=0),dict(scope=2)])
        run("rx",SNAP,FUNC,(332,90),(421,90),(332,90,1100),*dial("MULTI",4),
            (420,84),*dial("MULTI",4),"_nb",SNAP,EXIT,FUNC,(421,91,1100),
            *dial("MULTI",4),"_nr",SNAP,EXIT,FUNC,(239,93,1100),(429,84),
            *dial("MULTI",12),"_mn",SNAP,EXIT,FUNC,(148,90,1100),*dial("MAIN",12),"_agc",SNAP,
            EXIT,EXIT,W,SAVE,checks=[
              dict(scale=2,ref2=-3,speed=1,mark=1,zone=485),dict(nbLevel=51,depth=9,nr=1),
              dict(level=5),dict(notch=2,pos=1030,width=2),dict(agc=10)])
        run("rx-restart",SNAP,"_rx-restart",*dial("PBT",4),"_pbt-a",SNAP,"!TWIN_PBT_push",
            *dial("PBT",-4),"_pbt-b",SNAP,"@TWIN_PBT_push","_pbt-zero",SNAP,
            "wait 2000",SNAP,"@SPEECH",*dial("MAIN",8),SNAP,"@SPEECH",SNAP,checks=[
              dict(scale=2,ref2=-3,speed=1,mark=1,pos=1030,width=2,agc=10,nbLevel=51,depth=9,level=5),
              dict(sel=1,peek=1,a=100,b=0,sft=50),dict(sel=2,peek=1,a=100,b=-100,sft=0),
              dict(sel=2,a=0,b=0),dict(peek=0,hz=7072400),dict(lock=1,hz=7072400),dict(lock=0)])
        run("dv",SNAP,FUNC,(326,96),SNAP,(326,96),(326,96,1100),*dial("MAIN",28),
            "_csql",SNAP,EXIT,"_digital-sql",EXIT,"_csql-home",SNAP,W,SAVE,radio=DV,checks=[
              dict(dsql=0,code=0),dict(dsql=1),dict(dsql=2,code=7),dict(dsql=2,code=7,fil=1)])
        run("dv-restart",SNAP,FUNC,(326,96),EXIT,SNAP,W,SAVE,radio=DV,checks=[
              dict(dsql=2,code=7),dict(dsql=0,code=7)])
        run("data",(42,38),(336,236),"wait 2000","_data",SNAP,(125,36,1100),(281,167),
            *dial("MAIN",-4),"_databw",SNAP,EXIT,EXIT,W,SAVE,checks=[
              dict(data=1,nominal=1200),dict(data=1,nominal=1100)])
        run("data-restart",SNAP,(42,38),(336,236),SNAP,W,SAVE,checks=[
              dict(data=1,nominal=1100),dict(data=0,nominal=2400)])
        run("quarter",FUNC,(336,165),EXIT,SNAP,(237,81),"_quarter",SNAP,W,SAVE,radio="7072000 CW",checks=[dict(qtr=0),dict(qtr=1)])
        run("quarter-restart",SNAP,*dial("MAIN",12),SNAP,*dial("MAIN",4),SNAP,radio="7072000 CW",
            checks=[dict(qtr=1),dict(hz=7072000),dict(hz=7072010)])
        cent=(332,251)
        scroll=(332,251,1100)
        edge=(135,249)
        edit=(135,249,1100)
        ok=(435,235)
        run("edges",cent,edit,scroll,"_scr-c",edge,SNAP,edit,SNAP,cent,SNAP,cent,SNAP,
            edge,"_edge-2",SNAP,scroll,"_scr-f",SNAP,edge,SNAP,cent,SNAP,
            edit,"_edge-editor",*dial("MULTI",4),"!MULTI_push",*dial("MAIN",4),
            "_edge-turn",ok,SNAP,W,SAVE,checks=[
                dict(fix=1,span=10,lo=7067400,hi=7077400),dict(fix=1,span=5,lo=7069900),
                dict(fix=0,span=5,lo=0,hi=0),dict(fix=1,span=300,lo=7000000,hi=7300000),
                dict(fix=1,lo=7000000,hi=7030000),dict(fix=1,lo=7057400,hi=7087400),
                dict(fix=1,span=170,lo=7030000),dict(fix=1,lo=7030000,hi=7200000),
                dict(hz=7072400,fix=1,lo=7041000,hi=7200000,span=159)])
        run("edge-restart",SNAP,edit,(295,234),ok,"_edge-invalid",SNAP,EXIT,
            edit,(124,244,1100),"_edge-reset",ok,SNAP,W,SAVE,checks=[
                dict(hz=7072400,fix=1,lo=7041000,hi=7200000,span=159),
                dict(hz=7072400,fix=1,lo=7041000),dict(hz=7072400,lo=7030000,span=170)])
        backups=[]
        for name in ("P3EDGEA.BIN","P3EDGEB.BIN"):
            path=root/(lang+name)
            tool("mcopy","-i",media,"::/SHACKBOX/CONFIG/"+name,str(path))
            b=path.read_bytes()
            assert len(b)==512
            backups.append((int.from_bytes(b[4:8],"little"),path,b))
        _,path,data=max(backups)
        replace_bank(data[:400]+bytes([data[400]^1])+data[401:])
        run("edge-torn",SNAP,checks=[dict(fix=1,lo=7041000,hi=7200000,zone=485,auto=1,ntp=normal)])
        replace_bank(data)
        run("edge-other",SNAP,edge,SNAP,cent,SNAP,radio="145520000 FM",
            checks=[dict(fix=1,lo=144000000,hi=144500000),dict(fix=1,lo=144500000,hi=145500000),
                    dict(fix=0,span=5,hz=145520000)])
        run("edge-far",SNAP,"_edge-far",radio="163000000 FM",
            checks=[dict(fix=1,hz=163000000,lo=144000000,hi=144500000)])
        # Pass estimation on a fixed site using the station clock. The
        # fixture is injected explicitly, not represented as a live server.
        # Fresh NTP and a saved GPS point permit an explicit track.
        # The subsequent artificial GPS jump must drop that authorization.
        run("preview","utc 2026-12-16 14:46:50","pos 51.4779 -0.0015","wait 1200",
            "!MENU",(263,245),(153,175),(358,248),(100,203),(341,242),"wait 400",EXIT,EXIT,
            "gps off","wait 6000","p23sample ntp 1797432420",
            (51,245),(333,78),W,"_sat-ntp",SNAP,(438,21),"wait 1600",SNAP,
            "gps on","utc 2026-12-16 14:47:12","wait 1800","_sat-gps",SNAP,
            "gps off","wait 6000","p23sample manual 1797432440",W,"_sat-manual",SNAP,
            (438,21),"wait 1500",SNAP,EXIT,EXIT,radio="145520000 FM",
            checks=[dict(preview=0,source=5,tracking=0,hz=145520000),
                    dict(preview=0,source=5,tracking=1,tuning=1),
                    dict(preview=0,source=4,tracking=0,tuning=0),
                    dict(preview=2,source=7,tracking=0,tuning=0),
                    dict(preview=2,source=7,tracking=0,tuning=0)])
        repeated=[]
        for _ in range(loops):
            repeated.extend((CLOCK,HOST,EXIT,(81,237),EXIT,EXIT,"!M.SCOPE","!M.SCOPE","@M.SCOPE",SNAP))
        run("loop",*repeated,"_after-loops",checks=[dict(clock=0,ntp=normal,auto=1,gps=1,scope=2,hz=7072400)]*loops)
    if disk: disk.close()
    return totals

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--package",type=Path,required=True)
    ap.add_argument("--out",type=Path,required=True)
    ap.add_argument("--loops",type=int,default=10)
    opt=ap.parse_args()
    if not __debug__ or opt.loops<1: raise SystemExit("Assertions and positive loop count required")
    opt.out.mkdir(exist_ok=True,parents=True)
    with tempfile.TemporaryDirectory() as temp:
        counts=exercise(opt.package.resolve(),opt.out.resolve(),Path(temp),opt.loops)
    print("Fusion P2.4: %d scenarios, %d frames, %d samples, %d value checks; no RF"%tuple(counts))
