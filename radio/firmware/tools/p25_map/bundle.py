#!/usr/bin/env python3
"""Build a self-contained O7M writer/validator using the very same Rust crates."""
import argparse, subprocess as sp, json, os, html, tempfile
from pathlib import Path
from base64 import b64encode
here=Path(__file__).resolve().parent
repo=here.parents[2]
def run(*a):return sp.check_output(a,cwd=repo,text=True)
def b64(b):return b64encode(b).decode('ascii')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fixture',type=Path,help='p25_fixture mock.osm')
    parser.add_argument('out',type=Path)
    opt=parser.parse_args()
    target='wasm32-unknown-unknown'
    info=run('cargo','build','--target',target,'--release','--locked','--offline','--lib',
             '-p','mapbake','--message-format=json')
    libs={};license_text=[(repo/'LICENSE').read_text()]
    lic={'adler2':'LICENSE-MIT','miniz_oxide':'LICENSE-MIT.md','libm':'LICENSE.txt'}
    for l in info.splitlines():
        p=json.loads(l)
        if p['reason']!='compiler-artifact':continue
        name=p['target']['name']
        if name in lic:
            parent=Path(p['manifest_path']).parent
            license_text.append(name+'\n'+(parent/lic.pop(name)).read_text())
        if name in ('mapbake','mapfile','aprs'):
            libs[name]=Path(next(f for f in p['filenames'] if f.endswith('.rlib')))
    assert not lic and len(libs)==3,(lic,libs)
    with tempfile.TemporaryDirectory() as t:
        wasm=Path(t)/'app.wasm'
        cmd=['rustc','--edition','2021','--target',target,'--crate-type','cdylib','-C','opt-level=s',
             '-C','panic=abort','-C','strip=symbols','-C','lto=yes','-C','link-arg=--max-memory=805306368',
             str(here/'web.rs'),'-L','dependency='+str(libs['aprs'].parent),'-o',str(wasm)]
        for name,path in libs.items():cmd+=['--extern',f'{name}={path}']
        run(*cmd)
        data=b64(wasm.read_bytes())
    s=(here/'map.html').read_text().replace('__CODE__',(here/'map.js').read_text())
    s=s.replace('__WORKER__',b64((here/'worker.js').read_bytes())).replace('__WASM__',data)
    s=s.replace('__LICENSES__',html.escape('\n\n'.join(license_text)))
    s=s.replace('__FIXTURE__',b64(opt.fixture.read_bytes()))
    opt.out.write_text(s)
    print(opt.out,opt.out.stat().st_size)
if __name__=='__main__':main()
