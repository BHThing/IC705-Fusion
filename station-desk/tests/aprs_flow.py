"""Verify the bundled offline tools from Station Desk's actual Help page."""
from pathlib import Path
from playwright.sync_api import sync_playwright
import os,re,subprocess
folder=Path(os.environ['UI_ARTIFACTS']).resolve()
folder.mkdir(parents=True,exist_ok=True)
exe=Path(os.environ['DESK_EXE']).resolve()
args=[str(exe),'-no-open','-demo']
if exe.suffix.lower()=='.exe' and os.name!='nt':args.insert(0,'wine64')
proc=subprocess.Popen(args,env={**os.environ,'DISPLAY':''},stdout=subprocess.PIPE,stderr=open(folder/'guide-tool.log','wb'))
try:
    url=proc.stdout.readline().decode().strip()
    assert re.match(r'^http://127\.0\.0\.1:\d+/#\w{64}$',url),'no launch URL'
    issues=[]
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=os.getenv('CHROMIUM') or None,headless=True)
        ctx=browser.new_context(locale='zh-CN',viewport={'width':1366,'height':920},accept_downloads=True)
        ctx.on("weberror",lambda e:issues.append(str(e.error)))
        ctx.on("console",lambda msg:issues.append(msg.text[:240]) if msg.type=='error' else None)
        home=ctx.new_page()
        home.goto(url);home.wait_for_selector('#modePill.demo')
        home.locator('[data-nav="help"]').first.click()
        home.locator('#help .packet-links').wait_for()
        home.screenshot(path=folder/'aprs-links.png')
        base=url.split('/#')[0]
        for path in ('/map','/aprs'):
            with ctx.expect_page(timeout=8000) as tab:
                home.locator('a[href="'+path+'"]').click()
            page=tab.value;page.set_default_timeout(10000);page.wait_for_load_state('load')
            assert page.url==base+path and page.evaluate("!window.opener && !location.hash")
            if path=='/map':
                page.get_by_text("演示数据 · 校验通过",exact=True).wait_for()
                page.locator('#plus').click()
                page.locator('#scale').filter(has_text='15 m/px').wait_for()
                page.screenshot(path=folder/'map-tool.png',full_page=True)
                page.locator('#clear').click()
                assert page.locator('#save').is_disabled()
            else:
                def tap(op):
                    page.locator('[data-op="'+op+'"]').last.click()
                tap('preset:alert')
                page.locator('.popup26').filter(has_text='W8TEST-9').wait_for()
                page.screenshot(path=folder/'aprs-popup.png',full_page=True)
                tap('exit');tap('stim:again')
                page.locator('[data-op="arrow"]').filter(has_text='未读 1').wait_for()
                tap('arrow');tap('alert:reply')
                page.locator('#lcd[data-page=compose]').filter(has_text='W8TEST-9').wait_for()
                tap('preset:delivery');tap('jump:30');tap('stim:ack')
                page.locator('#lcd').filter(has_text='已送达').wait_for()
                tap('preset:duplex');tap('accept');tap('stim:is');tap('stim:far')
                page.locator('#rx26').filter(has_text='下行 1').filter(has_text='过滤 1').wait_for()
                page.locator('#reset').click();page.locator('#quick').click()
                page.locator('[data-op="quickitem:gate"]').click()
                page.locator('#lcd[data-page=gate]').wait_for()
                page.screenshot(path=folder/'aprs-tool.png',full_page=True)
            page.close()
        assert not issues,issues
        print('Station Desk Help opens both independent offline tools from the shipped executable. No session token in either URL.')
        browser.close()
finally:
    if proc.poll() is None:proc.terminate()
    proc.wait()
