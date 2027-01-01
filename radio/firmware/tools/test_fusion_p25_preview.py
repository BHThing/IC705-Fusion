#!/usr/bin/env python3
"""Exercise the stand-alone P2.5 panel from the physical QUICK entry, offline."""
from pathlib import Path
from playwright.sync_api import sync_playwright
import argparse, os

def run(browser,content,out,phone,en):
    viewport={'width':390,'height':844} if phone else {'width':1366,'height':920}
    ctx=browser.new_context(viewport=viewport,has_touch=phone,is_mobile=phone,offline=True)
    page=ctx.new_page()
    page.set_default_timeout(3700)
    errors=[]
    page.on('pageerror',lambda e: errors.append(str(e)))
    page.on('console',lambda msg:errors.append(msg.text[:240]) if msg.type=='error' else None)
    page.on('request',lambda r: errors.append(r.url[:100]) if not r.url.startswith('data:') else None)
    page.set_content(content,wait_until='load')
    ev=page.evaluate
    ev('document.fonts.ready')
    name=('phone' if phone else 'desktop')+('-en' if en else '-zh')
    seen=set()
    steps=[]
    def photo(tag,full=False):
        if out is None:return
        dst=out/(name+'-'+tag+'.png')
        if full:page.screenshot(path=dst,full_page=True)
        else:page.locator('#view').screenshot(path=dst)
    def check(js):
        assert ev(js), (name,steps[-5:],js,ev('[s.page,s.phase,s.ask,s.flash]'),errors)
        seen.add(ev('s.page'))
        assert not errors,errors
    def button(op):
        return page.locator('[data-op="'+op+'"]').last
    def hit(*ops):
        for op in ops:
            steps.append(op)
            el=button(op)
            try:
                if phone:el.tap()
                else:el.click()
            except Exception:
                print(name,steps[-6:],ev('s.page'),errors,flush=True)
                photo('failure',True)
                raise
            seen.add(ev('s.page'))
    def select(k,v):
        page.locator('select[data-option='+k+']').select_option(v)
    def enter(name,code):
        hit('edit:'+name)
        hit(*['input:'+k if k!=' ' else 'space' for k in code],'ent')
    def phase(target):
        for _ in range(35):
            if ev("s.phase")==target:return
            page.wait_for_timeout(80)
        check("s.phase==='"+target+"'")
    if en:hit('lang')
    check("s.page==='map' && document.body.scrollWidth <= innerWidth && document.fonts.status==='loaded'")
    photo('overview',True)
    hit('reset','func','funcpage:2')
    photo('function')
    hit('quickitem:setup')
    check("s.page==='setup' && !watch()")
    hit('exit','func','funcpage:2','quickitem:gate')
    check("s.page==='gate' && !s.online")
    hit('exit','quick')
    check("s.page==='quick' && s.sel===0")
    photo('quick')
    hit('multi:1','multi:1','push')
    check("s.page==='map' && !watch()")
    hit('exit','quick','next','quickitem:setup','bind')
    check("watch() && s.page==='setup' && !s.manual")
    select('air','b');check('!watch() && s.rx')
    select('air','a');check("watch()")
    hit('feed','home','quick','quickitem:rx')
    check("s.page==='rx' && rows().length>=3")
    photo('rx')
    hit('multi:1','push','raw');check("s.raw && s.page==='detail'")
    hit('exit','go:stations','sort','filter')
    check("s.page==='stations' && s.sort===1 && s.filter===1")
    hit('row:0','locate')
    check("s.page==='map' && !s.follow && s.selected!==''")
    hit('preset:map')
    m=ev('s.mpp')
    hit('dial:1','multi:1')
    check('s.mpp<'+str(m)+' && !!s.selected')
    hit('push');check('s.help');hit('exit')
    hit('dial:-1')
    check('s.mpp==='+str(m))
    if not phone:
        page.locator('#lcd').hover()
        page.mouse.wheel(0,-90)
        page.wait_for_timeout(170)
        check('s.mpp<'+str(m));hit('out')
    # Pointer events on the actual rendered, scaled LCD. Use a held pointer on
    # the touchscreen layout too, even though a Playwright tap is instantaneous.
    box=button('centre').bounding_box()
    x=box['x']+box['width']/2;y=box['y']+box['height']/2
    page.mouse.move(x,y);page.mouse.down();page.wait_for_timeout(615);page.mouse.up()
    page.wait_for_timeout(115)
    check('s.expanded');photo('pad')
    hit('east');check('!s.follow && s.x>0')
    hit('exit','centre');check('s.follow && !s.expanded')
    box=page.locator('#view').bounding_box()
    page.mouse.move(box['x']+.32*box['width'],box['y']+.48*box['height'])
    page.mouse.down()
    page.mouse.move(box['x']+.5*box['width'],box['y']+.36*box['height'],steps=6)
    page.mouse.up();page.wait_for_timeout(130)
    check('!s.follow && s.x<0')
    hit('centre');select('position','fixed');select('sd','no')
    check("s.follow && !s.sd && s.position==='fixed'");photo('grid')
    select('position','none');hit('centre');check("!validPos()")
    hit('home','quick','quickitem:gate')
    check("s.page==='gate'")
    hit('preset:gate','connect','exit');check("!s.online")
    hit('connect','accept');phase('read');hit('relay');check('!s.relay')
    hit('connect')
    enter('pass','12')
    hit('connect','accept');phase('denied');check('!s.pass && !s.relay')
    select('net','down');enter('pass','12345')
    hit('connect','accept');phase('wait')
    select('net','fail');phase('retry')
    select('net','ok');phase('ok');check('!s.relay')
    hit('near','accept','relay','accept','feed');check('s.relay && s.gated>0 && s.drops>0 && s.isCount>0')
    photo('relay')
    hit('go:services');enter('radius','125');check('s.radius===125')
    hit('post','accept');check('s.posts===1')
    hit('post','accept');check('s.posts===1')
    hit('auto','minutes:60','multi:-1')
    check('s.interval===30');photo('interval')
    hit('accept','fast','fast','fast');check('s.posts===2 && s.period===30')
    hit('auto','minutes:0','accept');check('s.period===0')
    select('position','saved')
    hit('post','accept');check('s.posts===2 && !validPos()')
    hit('forget');check('!s.near && !s.pass && !s.relay && !s.online')
    hit('go:gate','go:wlan','wifi:down');check("s.net==='down'")
    hit('preset:message','row:0','reply')
    check("s.page==='compose' && !!s.dest")
    enter('body','HELLO 73')
    hit('send');check("s.page==='compose' && !s.manual")
    hit('go:setup','manual','accept','exit')
    select('air','busy');hit('send');check("s.page==='compose' && s.busy")
    select('air','a');hit('send');check("s.page==='ask' && s.ask==='send'")
    photo('message')
    hit('exit','send','accept');check("s.page==='legacy'")
    hit('go:setup','go:beacon');check("s.page==='beacon'")
    hit('go:gps','poscycle','go:setup')
    hit('home','menu','go:legacy','go:gate','reset')
    check("s.page==='home' && !s.manual && !s.rx && !s.pass && !s.bound && s.rf.length===0")
    assert set(ev('ids'))<=seen,seen
    assert not errors,errors
    print(name,len(steps),'actions,',len(seen),'screens, no errors',flush=True)
    ctx.close()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('html',type=Path)
    parser.add_argument('out',nargs='?',type=Path)
    parser.add_argument('--short',action='store_true')
    args=parser.parse_args()
    if args.out:args.out.mkdir(parents=True,exist_ok=True)
    content=args.html.read_text(encoding='utf-8')
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=os.getenv('CHROMIUM') or None,args=['--no-sandbox'])
        for mobile,en in [(False,False),(True,True),(True,False),(False,True)][:2 if args.short else 4]:
            run(browser,content,args.out,mobile,en)
        browser.close()

if __name__=='__main__':main()
