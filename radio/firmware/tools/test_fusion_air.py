#!/usr/bin/env python3
"""Offline C4FM picture receiver checks. Uses only synthetic baseline JPEGs and a
RAM FAT card in the simulator. No unit connects to a modem or writes a users' SD.
Wire fields follow forshaws/YSF-XTRA's public FT5D transport notes e1cc084.
"""
from pathlib import Path
import argparse
import os
import subprocess as sp
import tempfile
from test_fusion_transfer import fixture
SRC=Path(__file__).resolve().parents[1]/'src'

def u16(k):
    return int(k&65535).to_bytes(2,'big')

def checked(data):
    data+=b'\x03'
    return data+bytes([sum(data)&255])

def picture(image,number=36,base=29,broken='',sender=b'TEST1N0CALL    '):
    assert len(sender)==15
    prefix=b'*****'+sender+b' '*35+sender[:5]
    assert len(prefix)==60
    def packets(body):
        rest=body
        first=True
        while rest:
            hdr=prefix if first else prefix+b'\0'
            size=320-len(hdr)
            b=hdr+rest[:size]
            rest=rest[size:]
            b=b.ljust((len(b)+39)//40*40,b'\0')
            for n in range(len(b)//40):
                yield (n,len(b)//40-1,0,1,b[40*n:40*n+40])
            first=False
    n=len(image)
    desc=bytearray(96)
    desc[0:4]=bytes([base])+b'Nd_'
    desc[4:23]=b'3'+b' '*18
    desc[23:28]=b'P\0\x000\0'
    desc[28:32]=(n+(broken=='size')).to_bytes(4,'big')
    desc[32:46]=b'20261228031200'
    desc[46:62]=b'HTEST1000001.jpg'
    desc[80:96]=b'2026/12/28 03:12'
    yield from packets(checked(bytes(desc)))
    blocks=0
    for off in range(0,n,1024):
        data=image[off:off+1024]
        num=number+blocks+int(off>0 and broken=='skip')
        rec=bytes([(base+1)&255])+b'Nb_3P'+u16(num)+u16(len(data)%1024)+data
        seq=bytearray(checked(rec))
        if off==0 and broken=='chunk':
            seq[-1]^=1
        yield from packets(bytes(seq))
        blocks+=1
    if broken!='no-end':
        last=bytes([(base+2)&255])+b'Ne_3P'+u16(number+blocks)+u16(2*(blocks-1))+u16(sum(image)+(broken=='sum'))
        yield from packets(checked(last))

def lines(frames):
    return ''.join(f'p2air {fn} {ft} {sc} {ok} {d.hex()}\n' for fn,ft,sc,ok,d in frames)

def console(card,txt,shots):
    tmp=shots/'air.sim'
    tmp.write_text(txt,encoding='utf-8')
    args=[str(SRC/'build/sim/shackbox-sim'),'-l','-c',str(card),'-o',str(shots),str(tmp)]
    p=sp.run(args,cwd=SRC,stdout=sp.PIPE,stderr=sp.STDOUT,text=True,timeout=45)
    if p.returncode or 'fit: ' in p.stdout.replace('fit: 0 faults',''):
        raise RuntimeError(p.stdout[-1400:])
    return p.stdout

def test(shots):
    shots.mkdir(exist_ok=True,parents=True)
    pattern=fixture(320)
    assert 2048<len(pattern)<65536
    ok=list(picture(pattern))
    tests={k:list(picture(pattern,broken=k)) for k in ('chunk','skip','sum','size','no-end')}
    tests['lost']=ok[:8]+ok[9:]
    tests['duplicate']=ok[:9]+ok[8:]
    tests['bad dch']=ok[:7]+[ok[7][:3]+(0,ok[7][-1])]+ok[8:]
    tests['other dg-id']=ok[:7]+[ok[7][:2]+(8,1,ok[7][-1])]+ok[8:]
    tests['progressive']=list(picture(fixture(160,progressive=True)))
    tests['mixed senders']=ok[:4]+list(picture(pattern,sender=b'TEST2N0CALL    '))[4:]
    tests['missing meta']=ok[4:]
    tests['malformed SOI']=list(picture(b'of'+pattern[2:]))
    tests['incomplete entropy']=list(picture(pattern[:len(pattern)//2]+b'\xff\xd9'))
    tests['second scan']=list(picture(pattern[:-2]+b'\xff\xda\x00\x02\xff\xd9'))
    tests['bad dqt']=list(picture(pattern.replace(b'\xff\xdb\x00\x43\x00',b'\xff\xdb\x00\x43\x04',1)))
    assert tests['bad dqt'] != ok
    with tempfile.TemporaryDirectory() as d:
        card=Path(d)/'card'
        existing=card/'IC-705'/'PICTURE'
        existing.mkdir(parents=True)
        (existing/'YS000009.JPG').write_bytes(fixture(160))
        script=('utc 2026-12-28 03:12:00\npos 40 116\nzone 480\nradio 435800000 YSF\nwait 3000\n'
                'ui touch 120 36\nwait 290\nshot c4fm-mode.png\nfit text\n'
                'ui touch 258 237\nwait 340\nshot c4fm-rx.png\nfit text\np2air report\n')
        for test,frames in tests.items():
            script+=lines(frames)+'wait 110\np2air report\n'
            if test=='no-end':script+='wait 20900\np2air report\n'
        script+='shot c4fm-rejected.png\nfit text\n'
        script+='ui touch 384 202\nwait 290\n'+lines(ok)+'p2air report\nui touch 384 202\nwait 290\n'
        script+=lines(ok[:36])+'wait 390\nshot c4fm-loading.png\nfit text\np2air report\n'
        script+=lines(ok[36:])+'wait 600\nshot c4fm-complete.png\nfit text\np2air report\n'
        script+='ui touch 106 133\nwait 300\nshot c4fm-full.png\nfit text\nui key EXIT\nwait 300\n'
        script+='ui touch 430 25\nwait 320\nshot c4fm-history.png\nfit text\nui key EXIT\nwait 290\n'
        script+='ui touch 413 244\nwait 250\nshot c4fm-prepare.png\nfit text\np2air report\n'
        # The second image starts at a high chunk number, crosses 65535.
        script+='ui touch 184 18\nwait 200\n'+lines(picture(fixture(160),65535,255))
        script+='wait 350\np2air report\n'
        output=console(card,script,shots)
        reports=[s for s in output.splitlines() if s.startswith('C4FM RX')]
        (shots/'air-log.txt').write_text(output)
        assert len(reports)==len(tests)+7,(len(reports),reports[-3:])
        assert all('saved 0 ' in x for x in reports[:-3]),reports
        assert 'RX 0' in reports[-5] and 'saved 1 YS000010.JPG' in reports[-3],reports
        assert 'RX 0' in reports[-2] and 'saved 2 YS000011.JPG' in reports[-1],reports
        assert 'PICTURE view 2 YS000010.JPG 320x240' in output,output[-790:]
        assert 'PICTURE view 2 YS000011.JPG 160x120' in output,output[-790:]
        from PIL import Image
        from io import BytesIO
        with Image.open(BytesIO(pattern)) as jpg, Image.open(shots/'c4fm-full.png') as lcd:
            for i in range(8):
                exp=jpg.convert('RGB').getpixel((20+40*i,70))
                got=lcd.convert('RGB').getpixel((91+((20+40*i)*298)//320,24+65))
                assert max(abs(x-y) for x,y in zip(exp,got))<16,(i,exp,got)
        print(f'C4FM: {len(tests)} invalid/incomplete streams rejected, pause respected, '
              '2 complete images saved and re-decoded. All screen checks passed.')

if __name__=='__main__':
    a=argparse.ArgumentParser()
    a.add_argument('--shots',type=Path)
    opt=a.parse_args()
    with tempfile.TemporaryDirectory() as d:
        test(opt.shots or Path(d))
