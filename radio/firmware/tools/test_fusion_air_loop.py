#!/usr/bin/env python3
"""Bit-for-bit YSF Data FR loopback with two channel loss tests on the host."""
from pathlib import Path
import tempfile
import subprocess as sp
from test_fusion_air import SRC,picture,fixture

def main():
    with tempfile.TemporaryDirectory() as td:
        test=Path(td)/'loop'
        sp.run(['gcc','-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-no-pie','-ffunction-sections','-fdata-sections',
                '-Wl,--gc-sections','-Iapp','-Imodes','-Ivocoder','-Iinclude',
                'tests/fusion_air_loop.c','app/p2_air_core.c','modes/crc.c','modes/p25_fec.c',
                'vocoder/ambe_frame.c','vocoder/imbe_frame.c','-o',str(test)],check=True,cwd=SRC)
        for width in [160,320,640]:
            image=fixture(width)
            records=b''.join(bytes([fn,ft,sc])+body for fn,ft,sc,ok,body in picture(image))
            for mode in range(4):
                result=sp.run([test,str(mode)],input=records,stdout=sp.PIPE,check=True)
                assert result.stdout==(image if mode<2 else b''),(width,mode,len(result.stdout))
        print('YSF Data FR: 12 host loops, perfect and corrected frames matched byte for byte, '
              'both DCH loss cases discarded, no RF.')

if __name__=='__main__':
    main()
