"""Verify the shipped native desk's Digital Apps flow, using only the isolated demo drives."""
import json,os,subprocess,re
from pathlib import Path
from playwright.sync_api import sync_playwright,expect
out=Path(os.environ['UI_ARTIFACTS']).resolve()
out.mkdir(parents=True,exist_ok=True)
exe=Path(os.environ['DESK_EXE']).resolve()
args=[str(exe),'-no-open','-demo']
if exe.suffix.lower()=='.exe' and os.name!='nt':args.insert(0,'wine64')
proc=subprocess.Popen(args,env={**os.environ,'DISPLAY':''},stdout=subprocess.PIPE,stderr=open(out/'apps-server.log','wb'))
url=proc.stdout.readline().decode().strip()
assert re.match(r'^http://127\.0\.0\.1:\d+/#\w{64}$',url),'no launch URL'
issues=[];calls=[]
def settled():
    pg.wait_for_function('()=>typeof working!=="undefined"&&!working&&!reading&&env&&appData&&!appData.Scanning',timeout=65000)
    for k in ('#alert','#fatal'):
        if pg.locator(k).is_visible():raise AssertionError(pg.inner_text(k))
def click(sel):
    pg.locator(sel+':visible').first.click()
    settled()
def act(name):click('[data-act="'+name+'"]')
def nav(name):click('#rail [data-nav="'+name+'"]')
def capture(name):
    pg.screenshot(path=out/(name+'.png'),animations='disabled')
def layout():
    issues=pg.evaluate('''() => Array.from(document.querySelectorAll('#apps *')).filter(n=>n.getBoundingClientRect().right>innerWidth+3 && n.getBoundingClientRect().width>0).map(n=>n.id||String(n.className)||n.tagName).slice(0,6)''')
    assert pg.evaluate('document.documentElement.scrollWidth<=innerWidth+1') and not issues,(pg.viewport_size,issues)
def insert(kind):
    pg.select_option('#appSample',kind)
    act('apps-insert')
    pg.locator('.app-card-head').first.wait_for()
def expect_repair(count):
    expect(pg.locator('#appsPanel [data-act="apps-fill"]')).to_have_count(1)
    expect(pg.locator('#appsPanel')).to_contain_text('一键补齐 '+str(count)+' 个应用')
    expect(pg.locator('#appsPanel')).to_contain_text(str(42-count)+'/42')
    expect(pg.locator('#appsPanel')).to_contain_text('6/6')
try:
 with sync_playwright() as pw:
    browser=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True)
    pg=browser.new_page(locale='zh-CN',viewport={'width':1366,'height':920},accept_downloads=True)
    pg.set_default_timeout(12000)
    pg.on("pageerror",lambda e:issues.append(str(e)))
    pg.on("console",lambda m:issues.append(m.text[:220]) if m.type=='error' else None)
    pg.on("response",lambda r:issues.append(r.url.split('#')[0]+' '+str(r.status)) if r.status>=400 else None)
    pg.on("request",lambda r:calls.append(r.url.split('/api/')[-1]) if '/api/' in r.url else None)
    try:
        pg.goto(url)
        pg.wait_for_selector('#modePill.demo')
        settled()
        assert pg.inner_text('#build')=='v1.2.7'
        nav('apps');layout()
        expect(pg.locator('.app-empty')).to_be_visible()
        capture('apps-empty')
        insert('two')
        expect_repair(2)
        assert not calls.count('apps/repair')
        expect(pg.locator('.app-files')).to_contain_text('RTTY.BIN')
        expect(pg.locator('.app-files')).to_contain_text('ACARS.BIN')
        assert pg.locator('.app-item').count()==2
        layout();capture('apps-two')
        for w in (1024,812,390,320,1366):
            pg.set_viewport_size({'width':w,'height':920})
            layout()
            if w==390:capture('apps-mobile')
        click('[data-act="apps-filter"][data-filter="all"]')
        assert pg.locator('.app-item').count()==42
        nav('monitor')
        expect(pg.locator('#appsBanner')).to_contain_text('SIM-3')
        capture('apps-home')
        assert not calls.count('apps/repair')
        act('apps-fill')
        expect(pg.locator('#appsPanel')).to_contain_text('48/48')
        expect(pg.locator('#appsRecord')).to_contain_text('已补齐 2 个应用')
        assert calls.count('apps/repair')==1 and not pg.locator('#modal').is_visible()
        assert not pg.locator('#appsBanner').is_visible()
        assert not pg.locator('#appsBanner [data-act="apps-fill"]').count()
        layout();pg.locator('#toast').wait_for(state='hidden');capture('apps-ok')
        with pg.expect_download() as ev:act('apps-export')
        receipt=json.loads(ev.value.path().read_bytes())
        assert receipt['Demo'] and receipt['Verified'] and receipt['Matched']==48
        assert receipt['Added']==['ACARS.BIN','RTTY.BIN']
        act('apps-rescan');expect(pg.locator('.app-focus')).to_contain_text('应用已齐全')
        act('apps-eject')
        assert not pg.locator('#appsRecord').inner_text()
        print('PASS native app: insert, badge, 2/42, narrow layouts, main banner, one click, result, export, recheck, eject',flush=True)
        insert('changed');layout()
        expect(pg.locator('#appsPanel')).to_contain_text('PSK.BIN')
        assert not pg.locator('#appsPanel [data-act="apps-fill"]').count()
        capture('apps-mismatch')
        act('apps-eject');insert('empty');expect_repair(42)
        assert pg.locator('.app-item').count()==42
        act('apps-fill')
        assert calls.count('apps/repair')==2
        expect(pg.locator('#appsRecord')).to_contain_text('已补齐 42 个应用')
        expect(pg.locator('#appsPanel')).to_contain_text('48/48')
        act('apps-eject')
        assert not pg.locator('#appsBanner').is_visible()
        assert not issues,issues
        assert not set(calls).intersection({'card/plan','card/run','package/edit','package/open','setup/import','setup/save','radio/control'})
        print('PASS native app: disagreement locked, APPS absent, 42/42, 48/48, no extra writes and no radio controls',flush=True)
        act('quit')
        pg.locator('#dialogFoot [data-act="accept"]').click()
        pg.wait_for_selector('#fatal:visible')
    except Exception:
        print(issues,flush=True)
        capture('apps-failure')
        raise
    finally:browser.close()
finally:
 if proc.poll() is None:proc.terminate()
 proc.wait()

