"""Action and layout checks for the fully local sample HTML."""
from pathlib import Path
import os,sys
from playwright.sync_api import sync_playwright,expect
body=Path(sys.argv[1]).read_text('utf8')
out=Path(os.environ['UI_ARTIFACTS']).resolve();out.mkdir(parents=True,exist_ok=True)
def run(browser,w,touch=False):
 c=browser.new_context(viewport={'width':w,'height':910},has_touch=touch,is_mobile=touch,locale='zh-CN',offline=True)
 p=c.new_page();problems=[]
 p.on('pageerror',lambda e:problems.append(str(e)))
 p.on('request',lambda r:problems.append(r.url[:100]) if not r.url.startswith(('data:','blob:','about:')) else None)
 p.on('console',lambda msg:problems.append(msg.text[:240]) if msg.type=='error' else None)
 p.on('download',lambda dl:problems.append('unexpected download'))
 p.on('filechooser',lambda fc:problems.append('unexpected file dialog'))
 p.set_default_timeout(6500)
 def use(sel):
    node=p.locator(sel+':visible').first
    if touch:node.tap()
    else:node.click()
    p.locator('#simulation').wait_for(state='hidden')
 def act(k):use('[data-act="'+k+'"]')
 def sample(k):use('[data-demo="'+k+'"]')
 def check():
    p.evaluate('document.fonts.ready')
    assert p.evaluate('document.documentElement.scrollWidth<=innerWidth+1'),(w,p.evaluate('document.documentElement.scrollWidth'))
    assert not problems,problems
 try:
    p.set_content(body,wait_until='load')
    expect(p.locator('.app-focus')).to_contain_text('2 个缺失')
    check()
    if w==1366:p.screenshot(path=out/'apps-preview.png')
    if w==390:p.screenshot(path=out/'apps-preview-phone.png')
    use('[data-page="guide"]');check()
    expect(p.locator('#simGuide')).to_be_visible()
    expect(p.locator('#scenarios')).to_be_hidden()
    p.screenshot(path=out/('guide-preview-'+str(w)+'.png'))
    for mode in ('aprs','map','aprs'):
        use('[data-tool="'+mode+'"]')
        frame=p.frame_locator('#toolFrame')
        def choose(sel):
            node=frame.locator(sel)
            if touch:node.tap()
            else:node.click()
        if mode=='aprs':
            choose('#reset');choose('#quick');choose('[data-op="quickitem:gate"]')
            expect(frame.locator('#lcd[data-page=gate]')).to_be_visible()
        else:
            expect(frame.locator('#status')).to_contain_text('校验通过')
            choose('#plus');expect(frame.locator('#scale')).to_contain_text('15 m/px')
            choose('#clear');choose('#pick')
            expect(frame.locator('#status')).to_contain_text('校验通过')
            assert frame.locator('#save').is_disabled() and frame.locator('#src').is_disabled()
        check()
        p.screenshot(path=out/('guide-'+mode+'-'+str(w)+'.png'))
        use('#leaveTool');expect(p.locator('#toolFrame')).to_have_count(0)
        expect(p.locator('#simGuide')).to_be_visible()
    use('#simGuide [data-act="goto-apps"]');check()
    expect(p.locator('.app-focus')).to_contain_text('2 个缺失')
    print('PASS preview',w,'help, APRS QUICK, iGate, O7M sample, zoom, close, reopen and return',flush=True)
    use('[data-page="monitor"]');sample('none');expect(p.locator('#appsBanner')).to_be_hidden()
    sample('two');check();expect(p.locator('#appsBanner')).to_contain_text('缺少 2 个应用')
    use('#appsBanner [data-act="goto-apps"]');expect(p.locator('.app-focus')).to_contain_text('2 个缺失')
    use('[data-page="monitor"]');use('#appsBanner [data-act="apps-fill"]')
    expect(p.locator('#appsRecord')).to_contain_text('48/48')
    expect(p.locator('#appsBadge')).to_be_hidden()
    act('apps-export');expect(p.locator('#detailData')).to_contain_text('RTTY.BIN')
    use('#detailClose')
    sample('changed');check();expect(p.locator('#appsPanel')).to_contain_text('PSK.BIN')
    assert not p.locator('[data-act="apps-fill"]').count()
    act('goto-setup');use('#detailClose')
    sample('many');check();expect(p.locator('[data-act="apps-select"]')).to_have_count(2)
    use('[data-act="apps-select"][data-volume="SIM-4"]');expect(p.locator('.app-focus')).to_contain_text('SSTV')
    act('apps-fill');expect(p.locator('#appsRecord')).to_contain_text('G:')
    use('[data-act="apps-select"][data-volume="SIM-3"]');expect(p.locator('.app-focus')).to_contain_text('2 个缺失')
    sample('interrupt');act('apps-fill');expect(p.locator('#appsRecord')).to_contain_text('模拟中断')
    expect(p.locator('.app-focus')).to_contain_text('1 个缺失')
    act('apps-fill');expect(p.locator('#appsPanel')).to_contain_text('48/48')
    act('apps-eject');expect(p.locator('.app-empty')).to_be_visible();check()
    p.select_option('#appSample','empty');act('apps-insert');expect(p.locator('.app-item')).to_have_count(42)
    act('apps-fill');expect(p.locator('#appsRecord')).to_contain_text('补齐 42 个')
    act('apps-rescan');check()
    print('PASS preview',w,'touch' if touch else 'desktop','six scenarios, progress, one click, recovery, no external requests',flush=True)
 finally:
    if problems:print('issues',problems[:3])
    c.close()
with sync_playwright() as pw:
 br=pw.chromium.launch(executable_path=os.environ.get('CHROMIUM','/usr/bin/chromium'),headless=True)
 try:
    for size in (1366,390):run(br,size,size<720)
 finally:br.close()
