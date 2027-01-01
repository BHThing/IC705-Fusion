#!/usr/bin/env python3
"""Exercise the browser and compare its output with the native command line."""
from playwright.sync_api import sync_playwright
from pathlib import Path
import tempfile, argparse, os, subprocess as sp
REPO=Path(__file__).resolve().parents[2]
def panel(browser,html,out,mobile):
    w,h=(390,844) if mobile else (1366,920)
    ctx=browser.new_context(viewport={'width':w,'height':h},offline=True,is_mobile=mobile,has_touch=mobile,accept_downloads=True)
    p=ctx.new_page()
    p.set_default_timeout(3700)
    errors=[]
    p.on('pageerror',lambda err:errors.append(str(err)))
    p.on('console',lambda msg:errors.append(msg.text[:240]) if msg.type=='error' else None)
    p.on('request',lambda r:errors.append(r.url[:120]) if not r.url.startswith(('blob:','data:')) else None)
    p.set_content(html,wait_until='load')
    ev=p.evaluate
    def click(id):
        el=p.locator('#'+id)
        el.tap() if mobile else el.click()
    def wait(expr):
        for i in range(90):
            if ev(expr):return
            p.wait_for_timeout(55)
        raise AssertionError((expr,ev("[$('status').textContent,$('notice').textContent]"),errors))
    wait("ready && Number($('count').textContent)>0")
    assert ev("demo && $('save').disabled && document.body.scrollWidth <= innerWidth")
    filename=out/('phone.png' if mobile else 'desktop.png')
    p.screenshot(path=filename,full_page=True)
    click('plus');wait("view.mpp===15")
    click('minus');wait("view.mpp===30")
    el=p.locator('canvas')
    el.scroll_into_view_if_needed()
    a=el.bounding_box()
    p.mouse.move(a['x']+a['width']/2,a['y']+95)
    p.mouse.down();p.mouse.move(a['x']+a['width']/2-50,a['y']+55,steps=6);p.mouse.up()
    wait('view.lon>start.lon && view.lat<start.lat')
    click('home');wait('view.lon===start.lon && view.lat===start.lat')
    click('clear')
    assert ev("!ready && !cache && !worker && $('save').disabled")
    tests=REPO/'tools/mapbake/tests'
    probes=[('fixture.osm','42.005','-70.995','3',False),('fixture.osm.pbf','42.005','-70.995','3',True),
            ('ocean.osm.pbf','30','-40','10',True),('ocean-raw-plain.osm.pbf','30','-40','10',False)]
    for i,(name,lat,lon,r,tiles) in enumerate(probes):
        click('clear')
        p.locator('#src').set_input_files(tests/name)
        for k,v in [('lat',lat),('lon',lon),('radius',r),('name','CNTEST')]:p.fill('#'+k,v)
        p.select_option('#type','2' if tiles else '1')
        click('run')
        wait("ready && Number($('count').textContent)>0")
        p.fill('#name','CON');assert ev("$('save').disabled")
        p.fill('#name','CNTEST')
        with p.expect_download() as job:click('save')
        assert job.value.suggested_filename=='CNTEST.O7M'
        target=out/f'web-{i}.O7M'
        job.value.save_as(target)
        cli=out/f'cli-{i}.O7M'
        sp.run([REPO/'target/release/mapbake',*(['--tiles'] if tiles else []),tests/name,cli,lat,lon,r],
               stdout=sp.DEVNULL,stderr=sp.DEVNULL,check=True)
        assert cli.read_bytes()==target.read_bytes(),(name,cli.stat().st_size,target.stat().st_size)
        print(name,'V2' if tiles else 'V1',target.stat().st_size,'identical')
        p.locator('#src').set_input_files(target)
        wait("ready && $('save').disabled && $('status').textContent.includes('原图')")
        broken=bytearray(target.read_bytes())
        broken[-1]^=1
        p.locator('#src').set_input_files({'name':'bad.O7M','mimeType':'application/octet-stream','buffer':bytes(broken)})
        wait("!ready && !cache && $('status').textContent.includes('校验失败') && $('save').disabled")
    click('clear')
    p.locator('#src').set_input_files(tests/'fixture.osm')
    click('run')
    wait("!ready && $('status').textContent.includes('经度')")
    for x,v in (('lat','20'),('lon','20')):p.fill('#'+x,v)
    click('run');wait("!ready && $('status').textContent.includes('无可绘制')")
    click('sample');wait('ready && demo')
    assert not errors,errors
    print('phone' if mobile else 'desktop','map checks passed offline')
    ctx.close()
if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('html',type=Path);args.add_argument('output',type=Path)
    opt=args.parse_args()
    opt.output.mkdir(parents=True,exist_ok=True)
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=os.getenv('CHROMIUM') or None,args=['--no-sandbox'])
        for mobile in [False,True]:panel(browser,opt.html.read_text(),opt.output,mobile)
        browser.close()
