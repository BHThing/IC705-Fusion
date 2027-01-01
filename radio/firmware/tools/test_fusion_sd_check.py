#!/usr/bin/env python3
"""Read only local disposable copies via the release's offline checking page."""
from pathlib import Path
import tempfile, os, sys, shutil, argparse
from playwright.sync_api import sync_playwright

def run(root,shot):
    with tempfile.TemporaryDirectory() as td, sync_playwright() as pw:
        td=Path(td)
        br=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True,args=['--disable-dev-shm-usage'])
        page=br.new_page(offline=True,viewport={'width':1060,'height':865})
        errors=[]
        page.on("pageerror",lambda e:errors.append(str(e)))
        # Browser policy can forbid file: navigations in a cloud environment.
        # Fulfill exactly one secure-context document in memory without a server.
        uri='http://localhost:48121/check'
        page.route(uri,lambda route:route.fulfill(content_type='text/html; charset=utf-8',body=(root/'IC705-P2-Check.html').read_bytes()))
        page.on("request",lambda req:errors.append(req.url) if req.url!=uri else None)
        page.goto(uri)
        sd=td/'卡'/'IC-705'
        shutil.copytree(root/'IC-705',sd)
        def select(want,n,where=sd):
            page.locator('#dir').set_input_files(where)
            page.wait_for_function("() => !document.querySelector('#pick').disabled")
            text=page.locator('#status').inner_text()
            count=page.locator('#count').inner_text()
            assert want in text and count==str(n)+' / 48',(text,count,errors)
            print(text,count)
        select('全部一致',48)
        assert page.locator('#results tr').count()==48
        if shot:
            page.screenshot(path=shot)
        lang=sd/'LANG.TXT'
        tmp=lang.read_bytes()
        lang.write_bytes(tmp[:-1]+bytes([tmp[-1]^16]))
        select('未通过',47)
        assert '内容不符' in page.locator('tr').first.inner_text()
        lang.write_bytes(tmp[:-1])
        select('未通过',47)
        assert '长度不符' in page.locator('tr').first.inner_text()
        lang.unlink()
        select('未通过',47)
        assert '缺少文件' in page.locator('tr').first.inner_text()
        lang.write_bytes(tmp)
        for marker in ('FUSION.HLD','FUSBOOT.OFF','FPGATEST.BIN','FPGA.BIN'):
            (sd/marker).write_bytes(b'test')
            select('另有项目',48)
            assert marker in page.locator('#warnings').inner_text()
            (sd/marker).unlink()
        nested=sd/'IC-705'
        nested.mkdir()
        (sd/'BOOT.BIN').rename(nested/'BOOT.BIN')
        select('未通过',47)
        assert '双层' in page.locator('#warnings').inner_text()
        select('没有完成',0,sd/'APPS')
        (nested/'BOOT.BIN').rename(sd/'BOOT.BIN')
        (sd/'private.txt').write_bytes(b'Not read by checker')
        (sd/'APPS'/'unknown.bin').write_bytes(b'ignored')
        select('全部一致',48)
        assert 'private' not in page.locator('#text').inner_text()
        assert 'unknown' not in page.locator('#text').inner_text()
        # Browser handle-shaped object, implementing read and enumeration only.
        page.evaluate("""async()=>{
          let opens=0; const irrelevant={name:'private.dat',kind:'file',getFile(){opens++;}};
          let dir={name:'ic-705',kind:'directory',async *values(){
              yield irrelevant;
              yield {name:'apps',kind:'directory',async *values(){
                 yield {kind:'file',name:'sstv.bin',getFile(){throw Error('read error')}};
              }};
          }};
          clear();await check(await fromPicker(dir)); if(opens)throw Error('non-firmware opened');
        }""")
        assert '读取失败' in page.locator('#results').inner_text()
        assert not errors,errors
        br.close()
    print('Offline check page: pass. No HTTP requests, no unexpected file reads.')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('package',type=Path)
    ap.add_argument('--shot',type=Path)
    args=ap.parse_args()
    run(args.package.resolve(),args.shot)
