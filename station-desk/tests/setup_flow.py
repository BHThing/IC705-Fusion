"""Station Desk setup-specific acceptance tests with the original SD zip next
to the executable. Operates exclusively on the simulated card and demo DAT.
The real-mode launch at the end checks that demo data disappeared.
"""
from pathlib import Path
from playwright.sync_api import sync_playwright,expect
import hashlib,json,os,re,subprocess,zipfile

out=Path(os.environ['UI_ARTIFACTS']).resolve()
out.mkdir(parents=True,exist_ok=True)
exe=Path(os.environ["DESK_EXE"]).resolve()
args=[str(exe),'-no-open','-demo']
if exe.suffix.lower()=='.exe' and os.name!='nt':
    args.insert(0,'wine64')
proc=subprocess.Popen(args,env={**os.environ,'DISPLAY':''},stdout=subprocess.PIPE,stderr=open(out/'setup-server.log','wb'))
url=proc.stdout.readline().decode().strip()
assert re.match(r'^http://127\.0\.0\.1:\d+/#\w{64}$',url),'no launch URL'
issues=[]
def ready():
    pg.wait_for_function('()=>typeof working!=="undefined"&&!working&&!reading&&env',timeout=80000)
    for k in ('#alert','#fatal'):
        if pg.locator(k).is_visible():raise AssertionError(pg.inner_text(k))
def click(sel):
    pg.locator(sel+':visible').first.click()
    ready()
def act(name):click('[data-act="'+name+'"]')
def tab(name):click('#setupTabs [data-id="'+name+'"]')
def nav(name):click('#rail [data-nav="'+name+'"]')
def download(act_id,name):
    with pg.expect_download(timeout=60000) as d:act(act_id)
    d.value.save_as(out/name)
    return out/name
def shot(title):
    ready()
    pg.wait_for_selector('#toast',state='hidden',timeout=8000)
    pg.evaluate('window.scrollTo(0,0)')
    pg.wait_for_timeout(120)
    pg.screenshot(path=out/(title+'.png'),animations="disabled")
def precheck(sel,wrong=False):
    click(sel)
    expect(pg.locator('#phrase')).to_be_visible()
    code=re.search(r'[a-fA-F0-9]{5}',pg.inner_text('label:has(#phrase)'))[0]
    if wrong:
        act('accept')
        expect(pg.locator('#modalError')).to_contain_text('确认')
    pg.check('#checkCard')
    pg.check('#checkReady')
    if wrong:
        pg.fill('#phrase','XXXXX')
        act('accept')
        expect(pg.locator('#modalError')).to_contain_text('核对码')
    pg.fill('#phrase',code)
    act('accept')
    expect(pg.locator('#dialogTitle')).to_contain_text('演练完成')
    act('cancel')
def choose(id):
    pg.select_option('#setupCard',id)
    ready()
def layout():
    errors=pg.evaluate('''() => Array.from(document.querySelectorAll('#setup *')).filter(n=>n.getBoundingClientRect().right>innerWidth+3 && n.getBoundingClientRect().width>0).map(n=>n.id||n.className||n.tagName).slice(0,5)''')
    assert pg.evaluate('document.documentElement.scrollWidth<=innerWidth+1') and not errors,(pg.viewport_size,errors)
def log(s):print("PASS",s,flush=True)
try:
 with sync_playwright() as pw:
    browser=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True,args=['--disable-dev-shm-usage'])
    pg=browser.new_page(locale='zh-CN',viewport={'width':1366,'height':930},accept_downloads=True)
    pg.set_default_timeout(12000)
    pg.on("pageerror",lambda e:issues.append(str(e)))
    pg.on("console",lambda m:issues.append(m.text[:220]) if m.type=='error' else None)
    pg.on("response",lambda r:issues.append(r.url.split('#')[0]+' '+str(r.status)) if r.status>=400 else None)
    try:
        pg.goto(url)
        pg.wait_for_selector('#modePill.demo')
        nav('setup')
        expect(pg.locator('#setupFlow')).to_contain_text('原厂 1.40')
        choose('SIM-1')
        shot('prepare')
        path=download('setup-settings','setup-settings.zip')
        with zipfile.ZipFile(path) as z:
            m=json.loads(z.read('IC705-SETTINGS.json'))
            assert m['Demo'] and len(m['Files'])==1 and not any(n.lower().endswith('.icf') for n in z.namelist())
            for n,h in m['Files'].items():assert hashlib.sha256(z.read(n)).hexdigest()==h
        act('setup-sample')
        expect(pg.locator('#setupAside')).to_contain_text('DEMO140.dat')
        act('versions')
        pg.fill('#vs0','1.40')
        act('accept')
        expect(pg.locator('#dialogBody')).to_contain_text('1 项相符')
        act('cancel')
        info=json.loads(download('setup-checklist','preflight.json').read_text())
        assert info['Demo'] and info['Card']['SettingsArchiveGenerated'] and info['InspectedVersions']['Matched']==1
        assert not info['OperatorConfirmedBoot'] and not info['InternalFlashVerified'] and info['OperatorRegion']=='未确认'
        log('preflight, settings ZIP + SHA-256, operator version, demo library, no automatic region')
        tab('fusion')
        expect(pg.locator('#setupBoot')).to_have_value('stock')
        expect(pg.locator('#setupSource')).to_have_value('pack')
        expect(pg.locator('[data-id="provision"]')).to_be_disabled()
        pg.select_option('#setupBoot','tested')
        expect(pg.locator('[data-id="provision"]')).to_be_enabled()
        choose('SIM-2')
        expect(pg.locator('#setupBoot')).to_have_value('stock')
        choose('SIM-1')
        pg.select_option('#setupBoot','tested')
        shot('provision')
        precheck('#setup [data-id="provision"]',True)
        provision=json.loads(download('save-receipt','provision.json').read_text())
        assert provision['Action']=='provision' and provision['Demo'] and provision['Verified']==48 and len(provision['Files'])==48
        expect(pg.locator('#setupAside')).to_contain_text('主程序匹配')
        act('setup-audit')
        expect(pg.locator('#dialogBody')).to_contain_text('48 / 48')
        audit=json.loads(download('accept','p2-audit.json').read_text())
        assert audit['Matched']==48 and audit['Edited']==0 and not audit['InternalFlashVerified']
        assert all(provision['Files'][x['Path']]==x['SHA256'] for x in audit['Files'])
        log('P2.3 read-only recheck of all 48 digests and limited evidence scope')
        log('explicit compatible environment, automatic source load, 48-file provisioning, wrong phrase and changed card')
        tab('restore')
        expect(pg.locator('#setupRegion')).to_have_value('')
        expect(pg.locator('#setup [data-id="factory"]')).to_be_disabled()
        pg.select_option('#setupRegion','J')
        expect(pg.locator('#setupFlow')).to_contain_text('地区不符')
        expect(pg.locator('#setup [data-id="factory"]')).to_be_disabled()
        pg.select_option('#setupRegion','E')
        shot('restore')
        precheck('#setup [data-id="factory"]',True)
        rec=json.loads(download('save-receipt','recovery.json').read_text())
        assert rec['Action']=='factory' and rec['Demo'] and rec['Verified']==3 and rec['Files']['IC-705/BOOT.BIN']=='' and bool(rec['Files']['IC-705/FUSBOOT.OFF'])
        assert rec['Files']['IC-705/DEMO140.dat']==info['FactoryFiles'][0]['SHA256']
        assert rec['Verification']['ReadbackOK'] and not rec['Verification']['InternalFlashVerified']
        act('setup-audit')
        stock=json.loads(download('accept','factory-audit.json').read_text())
        assert stock['State']=='off' and stock['Matched']==48 and stock['Stock'][0]['Valid'] and not stock['InternalFlashVerified']
        log('P2.3 stays disabled during factory DAT verification')
        expect(pg.locator('#setupAside')).to_contain_text('已停用')
        tab('fusion')
        expect(pg.locator('#setup [data-id="resume"]')).to_be_disabled()
        nav('sd')
        precheck('#restoreList [data-backup="'+rec['BackupID']+'"]')
        expect(pg.locator('#switchBoot')).to_contain_text('已停用')
        nav('setup');tab('fusion')
        pg.select_option('#setupBoot','tested')
        precheck('#setup [data-id="resume"]')
        nav('sd')
        precheck('#restoreList [data-backup="'+provision['BackupID']+'"]')
        expect(pg.locator('#volumes .selected')).to_contain_text('普通 IC-705 卡')
        log('wrong region refused, combined disable + stock staging, separate DAT undo, resume, provision rollback')
        nav('setup');tab('fusion')
        choose('SIM-2')
        pg.select_option('#setupBoot','tested')
        precheck('#setup [data-id="install"]')
        expect(pg.locator('#setupAside')).to_contain_text('主程序匹配')
        tab('restore')
        precheck('#setup [data-id="stock"]')
        expect(pg.locator('#setupAside')).to_contain_text('已停用')
        log('existing card update and temporary return')
        for w,h in [(1920,1080),(1366,768),(1280,720),(1024,768),(820,900),(412,890),(360,720)]:
            pg.set_viewport_size({'width':w,'height':h})
            for k in ('check','fusion','restore'):
                tab(k)
                layout()
        log('21 responsive setup display checks')
        pg.set_viewport_size({'width':1366,'height':930})
        act('switch');act('accept');nav('setup')
        expect(pg.locator('#setupAside')).not_to_contain_text('DEMO140.dat')
        expect(pg.locator('#setupFlow')).to_contain_text('核对当前版本')
        shot('first-start')
        tab('fusion');expect(pg.locator('#setupBoot')).to_have_value('stock')
        log('demo reset, stock default, real mode has no simulated recovery source')
        act('quit')
        pg.locator('#dialogFoot [data-act="accept"]').click()
        pg.wait_for_selector('#fatal')
        proc.wait(timeout=20)
        assert proc.returncode==0
        assert not issues,issues
        log('no browser errors, normal exit')
    except Exception:
        print(issues,flush=True)
        pg.screenshot(path=out/'setup-failure.png')
        raise
    finally:
        browser.close()
finally:
 if proc.poll() is None:proc.terminate()
 proc.wait()
