"""Hot plug two cards outside the application. Linux simulator, no physical volumes."""
from pathlib import Path
from tempfile import TemporaryDirectory
import hashlib, json, os, re, subprocess, zipfile
from playwright.sync_api import sync_playwright,expect

exe=Path(os.environ['DESK_EXE']).resolve()
src=Path(os.environ['SDZIP']).resolve()
assert os.name=='posix' and exe.suffix.lower()!='.exe'
assert hashlib.sha256(src.read_bytes()).hexdigest()=='05d135b05a1948ba13f3d9480f1bf62b7af0b8bb075e61171777255f7893fc0d'

def snapshot(path):
    return {f.relative_to(path).as_posix():(f.stat().st_mtime_ns,hashlib.sha256(f.read_bytes()).hexdigest())
            for f in path.rglob('*') if f.is_file()}

def prepare(card,exclude):
    with zipfile.ZipFile(src) as z:
        prefix=src.stem+'/'
        for n in z.namelist():
            if not n.startswith(prefix+'IC-705/') or n.endswith('/') or Path(n).name in exclude:
                continue
            dst=card/n[len(prefix):]
            dst.parent.mkdir(exist_ok=True,parents=True)
            dst.write_bytes(z.read(n))
    (card/'IC-705'/'Picture').mkdir(exist_ok=True)
    (card/'IC-705'/'Picture'/'SAVE.JPG').write_bytes(b'keep this mock picture')
    (card/'IC-705'/'APPS'/'EXTRA.BIN').write_bytes(b'keep this extra file')

with TemporaryDirectory(prefix='deskhot-') as td:
    root=Path(td)
    prepare(root/'a',{'ACARS.BIN','RTTY.BIN'})
    prepare(root/'b',{'SSTV.BIN'})
    a,b=snapshot(root/'a'),snapshot(root/'b')
    assert len(a)==48 and len(b)==49
    proc=subprocess.Popen([exe,'-no-open','-demo'],env={**os.environ,'TMPDIR':td},stdout=subprocess.PIPE)
    try:
        url=proc.stdout.readline().decode().strip()
        assert re.match(r'^http://127\.0\.0\.1:\d+/#\w{64}$',url),'no launch URL'
        sim,=root.glob('IC705-Desk-Sim-*')
        def swap(slot,old,new):
            (sim/slot).rename(root/old)
            (root/new).rename(sim/slot)
        calls=[]; errors=[]
        with sync_playwright() as pw:
            browser=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True)
            pg=browser.new_page(locale='zh-CN',viewport={'width':1366,'height':920},accept_downloads=True)
            pg.set_default_timeout(20000)
            expect.set_options(timeout=16000)
            pg.on('pageerror',lambda e: errors.append(str(e)))
            pg.on('request',lambda r:calls.append(r.url.split('/api/')[-1]) if '/api/' in r.url else None)
            pg.goto(url)
            pg.wait_for_selector('#modePill.demo')
            pg.wait_for_function('()=>appData&&!appData.Scanning&&appCards().length===0')
            banner=pg.locator('#appsBanner')
            expect(banner).to_be_hidden()
            swap('SIM-1','original-a','a')
            expect(banner).to_contain_text('缺少 2 个应用')
            expect(banner).to_contain_text('SIM-1')
            expect(banner.locator('[data-act="apps-fill"]')).to_have_count(1)
            assert snapshot(sim/'SIM-1')==a
            swap('SIM-2','original-b','b')
            expect(banner).to_contain_text('2 张卡需补齐 · 共缺 3 个应用')
            expect(banner.locator('[data-act="apps-fill"]')).to_have_count(0)
            assert snapshot(sim/'SIM-1')==a and snapshot(sim/'SIM-2')==b
            assert not set(calls).intersection({'apps/rescan','apps/demo','apps/repair'})
            print('PASS automatic 0 -> 1 -> 2, no manual scan, no app creation, no accidental auto-selection action')
            pg.locator('#rail [data-nav="apps"]').click()
            selected=pg.locator('[data-act="apps-select"][data-volume="SIM-2"]')
            selected.click()
            expect(selected).to_have_attribute('aria-pressed','true')
            expect(pg.locator('#appsPanel')).to_contain_text('SSTV.BIN')
            pg.locator('#appsPanel [data-act="apps-fill"]').click()
            expect(pg.locator('#appsRecord')).to_contain_text('已补齐 1 个应用')
            with pg.expect_download() as downloaded:pg.locator('[data-act="apps-export"]').click()
            receipt=json.loads(downloaded.value.path().read_bytes())
            assert receipt['CardKey']=='SIM-2' and receipt['Matched']==48 and receipt['Verified']
            assert receipt['Added']==['SSTV.BIN'] and calls.count('apps/repair')==1
            added='IC-705/APPS/SSTV.BIN'
            fixed=snapshot(sim/'SIM-2')
            assert receipt['FileSHA256']=={added:fixed[added][1]}
            del fixed[added]
            assert fixed==b and snapshot(sim/'SIM-1')==a
            pg.locator('[data-act="apps-rescan"]:visible').first.click()
            pg.wait_for_function('()=>!working&&!appData.Scanning&&appData.Last&&appData.Last.Verified')
            n=calls.count('apps/status')
            for _ in range(3):
                with pg.expect_response(lambda resp:resp.url.endswith('/api/apps/status')):pass
            assert calls.count('apps/status')>=n+2 and calls.count('apps/repair')==1
            expect(selected).to_have_attribute('aria-pressed','true')
            expect(pg.locator('.app-focus')).to_contain_text('应用已齐全')
            print('PASS one click changes only selected card, report hash verified, manual selection retained across scans')
            swap('SIM-2','b','original-b')
            expect(selected).to_have_count(0)
            expect(pg.locator('.app-focus')).to_contain_text('发现 2 个缺失应用')
            swap('SIM-1','a','original-a')
            expect(pg.locator('.app-empty')).to_be_visible()
            assert snapshot(root/'a')==a and not errors,errors
            print('PASS 2 -> 1 -> 0 removal, original files preserved including foreign application and picture')
            browser.close()
    finally:
        if proc.poll() is None:proc.terminate()
        proc.wait()

