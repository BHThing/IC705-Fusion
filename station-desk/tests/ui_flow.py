"""Full browser integration regression against an isolated local desk binary.
Only uses demo mode (no real COM or SD). Linux build or Windows binary in Wine.
Set DESK_EXE, SDZIP, UI_ARTIFACTS. Point CHROMIUM at a local Chromium executable.
"""
import json
import os
import re
import subprocess
import sys
import time
import zipfile
from pathlib import Path
from playwright.sync_api import sync_playwright,expect

out=Path(os.environ['UI_ARTIFACTS']).resolve()
out.mkdir(parents=True,exist_ok=True)
exe=Path(os.environ["DESK_EXE"]).resolve()
sd=Path(os.environ["SDZIP"]).resolve()
args=[str(exe),'-no-open','-demo']
if exe.suffix.lower()=='.exe' and os.name!='nt':
    args.insert(0,'wine64')
proc=subprocess.Popen(args,env={**os.environ,'DISPLAY':''},stdout=subprocess.PIPE,stderr=open(out/'service.log','wb'))
url=proc.stdout.readline().decode().strip()
assert re.match(r'^http://127\.0\.0\.1:\d+/#\w{64}$',url),'no launch URL'
failures=[]
screenshots=[]
def record(x):
    print(x,flush=True)
def wait_until(expr,timeout=14000):
    end=time.monotonic()+timeout/1000
    while not pg.evaluate("()=>("+expr+")"):
        if time.monotonic()>end:raise AssertionError(expr+' timed out')
        pg.wait_for_timeout(70)
def ready():
    wait_until('!working && !reading',timeout=70000)
    if pg.locator('#alert').is_visible():
        raise AssertionError(pg.locator('#alert').inner_text())
    if pg.locator('#fatal').is_visible():
        raise AssertionError(pg.locator('#fatal').inner_text())
def act(name,idx=0):
    pg.locator('[data-act="'+name+'"]:visible').nth(idx).click()
def nav(name):
    ready()
    pg.locator('[data-nav="'+name+'"]:visible').first.click()
    ready()
    expect(pg.locator('#'+name)).to_be_visible()
def shot(name):
    ready()
    pg.evaluate('window.scrollTo(0,0)')
    pg.wait_for_timeout(175)
    pg.wait_for_selector('#toast',state='hidden',timeout=8000)
    pg.screenshot(path=out/(name+'.png'),animations="disabled")
    screenshots.append(name)
def accept():
    pg.locator('#dialogFoot [data-act="accept"]').click()
    ready()
def cancel():
    pg.locator('#dialogFoot [data-act="cancel"]').click()
def confirm_card(action,check_invalid=False):
    pg.locator(f'button[data-act="plan"][data-id="{action}"]:visible').first.click()
    ready()
    expect(pg.locator('#phrase')).to_be_visible()
    phrase=re.search(r'[a-fA-F0-9]{5}',pg.locator('label:has(#phrase)').inner_text())[0]
    if check_invalid:
        act('accept')
        expect(pg.locator('#modalError')).to_be_visible()
    pg.check('#checkCard')
    pg.check('#checkReady')
    pg.fill('#phrase',phrase)
    accept()
    expect(pg.locator('#dialogTitle')).to_contain_text('完成')
    cancel()
def set_file(selector,p):
    pg.locator(selector).set_input_files(p)
    ready()
def download(a,name=None,idx=0):
    with pg.expect_download(timeout=60000) as d:
        act(a,idx)
    ready()
    file=out/(name or d.value.suggested_filename)
    d.value.save_as(file)
    assert file.stat().st_size>0
    return file
def size_check():
    detail=pg.evaluate('''() => Array.from(document.querySelectorAll('body *')).filter(n=>n.getBoundingClientRect().right>innerWidth+3 && n.getBoundingClientRect().width>0 && !n.closest('#rail, .tablebox')).map(n=>n.id||n.className||n.tagName).slice(0,5)''')
    assert pg.evaluate('()=>document.documentElement.scrollWidth<=innerWidth+1'),(pg.viewport_size,detail)
try:
 with sync_playwright() as pw:
    browser=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True,args=['--disable-dev-shm-usage'])
    pg=browser.new_page(locale='zh-CN',viewport={'width':1366,'height':942},accept_downloads=True)
    pg.set_default_timeout(12000)
    pg.on("pageerror",lambda e:failures.append('script '+str(e)))
    pg.on("console",lambda m:failures.append(m.text[:220]) if m.type=='error' and 'Failed to load resource' not in m.text else None)
    pg.on("response",lambda r:failures.append(r.url.split('#')[0]+' '+str(r.status)) if r.status>=400 else None)
    try:
        pg.goto(url)
        pg.wait_for_selector('#modePill.demo')
        expect(pg.locator('#tuner')).to_contain_text('14.074.000')
        assert pg.evaluate('location.hash')==''
        record('PASS launch, session, simulated radio, default frequency')
        act('start');pg.fill('#runTitle','原厂接收基线');pg.fill('#runTag','1.40');accept()
        expect(pg.locator('#runInfo')).to_contain_text('原厂接收基线')
        act('versions')
        for n,val in enumerate(('1.40','1.01','1.12','1.00','1.01','1.11','13196','2.01','2.0.0.0_2.2.0.7_3.17.0.4')):
            pg.fill('#vs'+str(n),val)
        pg.check('#saveVs');accept()
        expect(pg.locator('#dialogBody')).to_contain_text('9 项相符')
        version_info=download('accept','versions.json')
        assert json.loads(version_info.read_text())['Result']['Matched']==9
        expect(pg.locator('#caseRows [data-id="A06"]')).to_contain_text('通过')
        record('PASS manually transcribed Icom 1.40 component list, automatic 9-field comparison')
        nav('monitor')
        pg.fill('#freq','145.500000');act('setfreq');accept()
        expect(pg.locator('#tuner')).to_contain_text('145.500.000')
        pg.select_option('#mode','FM');pg.select_option('#filter','1');act('setmode');accept()
        expect(pg.locator('#tuner')).to_contain_text('FM')
        act('test');ready();act('frames')
        raw=download('accept','frames.json')
        assert len(json.loads(raw.read_text())['Items'])==6
        act('settings');ready()
        expect(pg.locator('.setting-list tbody tr')).to_have_count(22)
        shot('settings')
        saved=download('accept','stock-settings.json')
        assert json.loads(saved.read_text())['Settings']['Safe']==3
        act('p2');accept()
        expect(pg.locator('#p2Panel')).to_contain_text('有应答')
        act('probe');ready()
        act('label');ready()
        expect(pg.locator('#p2Panel')).to_contain_text('发布标题 P2.4')
        for label in ('来源 NTP','自动开','往返 100 ms','时隙与跟踪时钟 NTP 余 28 分钟','固定 · 手动坐标','主页','VFO A','频谱标准','NB 设定','预计 TX'):
            expect(pg.locator('#p2Panel')).to_contain_text(label)
        record('PASS network slot lease, saved location, clock, home, RX and duplex live telemetry')
        expect(pg.locator('#p2Panel')).to_contain_text('固定位置')
        expect(pg.locator('#p2Panel')).to_contain_text('64 mA')
        for field in ("已配置关机后插入和持续供电两种交接", "MULTI kHz", "当前 DUP− 5.0000 MHz",
                      "待确认 DUP− 5.0001 MHz", "预计 TX 434.539.900", "计算通带 15000 Hz"):
            expect(pg.locator('#p2Panel')).to_contain_text(field)
        expect(pg.locator('#p2Panel')).to_contain_text('USB 断开后停止监测')
        expect(pg.locator('#p2Panel')).to_contain_text('关机橙灯、电流和停充需单独验证')
        act('screen-dialog');ready()
        act('grab-screen');ready()
        expect(pg.locator('#legend1')).to_contain_text('测试图案')
        pic=download('save-screen','test-pattern.png',1)
        act('promote');ready()
        set_file('#visualFile1',pic)
        pg.check('#attachScreen')
        act('check-screen');ready()
        expect(pg.locator('#visualResult')).to_contain_text('变化 0.00%')
        cancel()
        nav('validation');wait_until('bench.Run.OKCycles>=3')
        expect(pg.locator('#caseRows [data-id="A01"]')).to_contain_text('通过')
        expect(pg.locator('#caseRows [data-id="A02"]')).to_contain_text('通过')
        act('observe');accept()
        pg.locator('#panelTest [data-id="panel"]').click()
        wait_until("bench.Run.Target.Status=='pass'")
        expect(pg.locator('#caseRows [data-id="A03"]')).to_contain_text('通过')
        act('step')
        pg.check('#allowVFO');pg.check('#allowStep');accept()
        expect(pg.locator('#dialogTitle')).to_contain_text('往返通过')
        cancel()
        expect(pg.locator('#caseRows [data-id="A04"]')).to_contain_text('通过')
        record('PASS passive panel challenge and consent-gated 1 kHz round trip')
        act('end');accept()
        record('PASS core checks, receive controls, frame export, P2.4 diagnostics, baseline')
        act('start');pg.fill('#runTitle','开发版回归验证');pg.fill('#runTag','P2.4');accept()
        act('screen-dialog');ready()
        act('sample-visual');ready()
        pg.fill('#visLabel','演练色条与定位矩形')
        pg.check('#attachScreen')
        act('check-screen');ready()
        expect(pg.locator('#visualResult')).to_contain_text('(310, 42) – (387, 93)')
        shot('screens')
        box=pg.locator('#canvas1').bounding_box()
        pg.mouse.move(box['x']+8,box['y']+12);pg.mouse.down()
        pg.mouse.move(box['x']+120,box['y']+85,steps=6);pg.mouse.up()
        assert 90<int(pg.locator('#visWidth').input_value())<150
        pg.uncheck('#attachScreen')
        act('check-screen');ready()
        expect(pg.locator('#visualResult')).to_contain_text('变化 0.00%')
        cancel()
        expect(pg.locator('#caseRows [data-id="A05"]')).to_contain_text('待复查')
        record('PASS label read, PNG capture, import, pixel count and drag-select ROI')
        for name in ['config','mismatch','dsp','bcd']:
            pg.locator(f'#faults [data-id="{name}"]').click()
            ready()
        wait_until('bench.Run.Reconnects===1 && radio.Connected',timeout=14000)
        assert pg.evaluate('()=>bench.Run.Drops')==1
        pg.locator('#caseRows [data-id="M03"]').click()
        pg.fill('#noteText','模拟测试，第二张图片未显示。')
        pg.select_option('#noteResult','fail');accept()
        expect(pg.locator('#caseRows [data-id="M03"]')).to_contain_text('失败')
        pg.locator('#faults [data-id="tx"]').click();ready()
        nav('monitor')
        assert pg.locator('[data-act="setfreq"]').is_disabled()
        nav('validation')
        pg.locator('#faults [data-id="tx"]').click();ready()
        shot('validation')
        nav('events')
        expect(pg.locator('#eventRows')).to_contain_text('DSP 无应答')
        shot('incident')
        act('log-card');ready();pg.select_option('#logVolume','SIM-2');accept()
        expect(pg.locator('#logContents')).to_contain_text('watchdog reset')
        act('attach-log');accept()
        issues=json.loads(download('save-events').read_text())
        assert {'SCREEN','DSP','A01','C02','LINK','M03'}<=set(x['Code'] for x in issues['Issues'])
        nav('validation');act('end');accept()
        record('PASS fault injection, TX lockout, reconnect, manual case, SD log analysis')
        nav('reports')
        pg.select_option('#reportBase',index=1);act('compare');ready()
        expect(pg.locator('#reportBody')).to_contain_text('结果变差')
        report=download('export-report','demo-report.zip')
        with zipfile.ZipFile(report) as z:
            assert z.testzip() is None
            assert len(z.namelist())==6 and 'minutes.csv' in z.namelist()
            assert b'UTC_minute,Samples,Online,Offline' in z.read('minutes.csv')
            obj=json.loads(z.read('report.json'))
            assert obj['Demo'] and obj['Logs']['Fatal']==1 and obj['Drops']==1
            loss=next(i for i in obj['Issues'] if i['Code']=='LINK')
            assert loss['Before'] and loss['Following'] and not loss['Following'][0]['Online']
            assert obj['Visuals'][0]['Changed']==4056 and b'iVBOR' not in z.read('report.json')
            assert '演练色条与定位矩形' in z.read('report.html').decode()
            cmp=json.loads(z.read('comparison.json'))
            assert '工作频率' in cmp['Regressed']
            assert cmp['SettingMatches']==22 and len(cmp['SettingChanges'])==1 and cmp['SettingChanges'][0]['Title']=='DATA 调制源'
            assert cmp['SettingChanges'][0]['Before']=='USB' and cmp['SettingChanges'][0]['After']=='MIC'
            record('PASS 22 GET-only Icom settings, USB guard, comparison after DATA source change')
            assert '设置接收频率并回读' in cmp['Regressed']
        shot('comparison')
        record('PASS report export, case regression and difference summary')
        nav('package');act('sample');ready()
        pg.fill('#metaVersion','lab-140');pg.fill('#metaAuthor','Desk');
        notes=download('export-package')
        assert json.loads(notes.read_text())['Meta']['Version']=='lab-140'
        set_file('#recordInput',notes)
        nav('sd');pg.locator('[data-id="SIM-1"]').click()
        pg.select_option('#region','E')
        confirm_card('stage',True)
        expect(pg.locator('#cardInfo')).to_contain_text('1 / 1')
        confirm_card('restore')
        expect(pg.locator('#cardInfo')).to_contain_text('0 / 1')
        record('PASS stock project sidecar, simulated staging, confirmation gate and undo')
        nav('package');set_file('#bundleInput',sd)
        pg.fill('#fileSearch','SSTV');pg.fill('#appVersion','1.6-lab')
        pg.fill('#metaVersion','P2.4-LAB');pg.fill('#metaNotes','本地元数据验证')
        act('edit');ready()
        expect(pg.locator('#pkgHeader')).to_contain_text('不同 2 项')
        copy=download('export-package','test-fusion.zip')
        with zipfile.ZipFile(copy) as z:
            assert z.testzip() is None
            assert z.read('IC705-Fusion-P2.4-SD/IC-705/APPS/SSTV.BIN')[88:95]==b'1.6-lab'
        set_file('#bundleInput',copy)
        assert pg.input_value('#metaVersion')=='P2.4-LAB'
        assert pg.input_value('#appVersion')=='1.6-lab'
        shot('editor')
        nav('sd')
        pg.locator('[data-id="SIM-1"]').click()
        assert pg.locator('[data-id="install"]').is_disabled()
        pg.locator('[data-id="SIM-2"]').click()
        shot('card')
        confirm_card('install')
        expect(pg.locator('#cardInfo')).to_contain_text('48 / 48')
        receipt=json.loads(download('save-receipt').read_text())
        assert receipt['Demo'] and receipt['Verified']==48
        act('post-flash');pg.fill('#observed','Fusion P2.4-LAB')
        boot=json.loads(download('accept').read_text())
        assert boot['ObservedVersion']=='Fusion P2.4-LAB'
        confirm_card('stock')
        expect(pg.locator('#switchBoot')).to_contain_text('已停用')
        confirm_card('resume')
        expect(pg.locator('#switchBoot')).to_contain_text('已启用')
        confirm_card('restore')
        expect(pg.locator('#cardInfo')).to_contain_text('0 / 48')
        record('PASS actual P2.4 package edit/export/reimport, 48-file simulated install, stock/resume and old-file restore')
        nav('monitor')
        act('settings');ready()
        expect(pg.locator('.setting-list tbody tr')).to_have_count(22)
        shot('settings')
        saved=download('accept','stock-settings.json')
        assert json.loads(saved.read_text())['Settings']['Safe']==3
        act('p2');accept()
        act('test');ready()
        pg.wait_for_timeout(3500);shot('monitor')
        for w,h in [(1280,720),(1024,768),(820,900),(412,890)]:
            pg.set_viewport_size({'width':w,'height':h})
            for name in ['monitor','validation','events','package','sd','reports','help']:
                nav(name)
                size_check()
        record('PASS 28 responsive layout checks')
        pg.set_viewport_size({'width':1366,'height':910})
        nav('monitor')
        act('switch');accept();expect(pg.locator('#topStatus')).to_contain_text('未连接')
        shot('first')
        act('connect')
        pg.locator('#dialogFoot [data-act="accept"]').click()
        expect(pg.locator('#modalError')).to_be_visible()
        cancel()
        record('PASS isolated demo exit, cleared context and USB safety confirmation')
        act('quit')
        pg.locator('#dialogFoot [data-act="accept"]').click()
        pg.wait_for_selector('#fatal')
        proc.wait(timeout=15)
        assert proc.returncode==0
        assert not failures,failures
        record('PASS local shutdown, no script errors, saved '+str(len(screenshots))+' screenshots')
    except Exception:
        pg.screenshot(path=out/'failure.png')
        print('failures',failures,'error',pg.locator('#alert').text_content(),flush=True)
        raise
    finally:
        browser.close()
finally:
 if proc.poll() is None:
    proc.terminate()
 proc.wait()

