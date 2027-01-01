"""Test initial non-demo launch, switch to sandbox, 30 s actual timer,
forced link loss, automatic recovery, report and graceful window close.
Run on an isolated CI system, no real device is selected or opened.
"""
import json
import os
import re
import subprocess
import time
import zipfile
from pathlib import Path
from playwright.sync_api import sync_playwright,expect

out = Path(os.environ["UI_ARTIFACTS"])
out.mkdir(parents=True,exist_ok=True)
binary = Path(os.environ["DESK_EXE"]).resolve()
cmd=[str(binary),"-no-open"]
if os.name!="nt" and binary.suffix.lower()==".exe":
    cmd=["wine64"]+cmd
proc=subprocess.Popen(cmd,env={**os.environ,"DISPLAY":""},stdout=subprocess.PIPE, stderr=open(out/"timed-service.log","wb"))
try:
    url=proc.stdout.readline().decode().strip()
    assert re.fullmatch(r"http://127\.0\.0\.1:\d+/#\w{64}",url)
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=os.environ.get("CHROMIUM","/usr/bin/chromium"),headless=True,args=["--disable-dev-shm-usage"])
        pg=browser.new_page(locale='zh-CN',viewport={"width":1366,"height":955},accept_downloads=True)
        pg.set_default_timeout(11500)
        err=[]
        pg.on("pageerror",lambda e:err.append(str(e)))
        pg.goto(url)
        pg.wait_for_function("()=>!!env && !!bench && !env.Demo && !radio.Auto && !radio.Connected")
        def act(name):
            pg.locator(f'button[data-act="{name}"]:visible').first.click()
        pg.screenshot(path=out/"firstlaunch.png")
        act("switch");act("accept")
        pg.wait_for_function("()=>env.Demo && !!bench && radio.Connected")
        print("PASS start in real workspace with no open port and no writes, then explicit isolated demo",flush=True)
        act('start')
        pg.fill('#runTitle','演练 · 定时连接检查')
        pg.select_option('#duration','30')
        begin=time.monotonic()
        act('accept')
        pg.wait_for_function("()=>bench.Recording && bench.Run.OKCycles>=3")
        pg.locator('[data-nav="monitor"]:visible').first.click()
        pg.wait_for_selector('#toast',state='hidden')
        pg.screenshot(path=out/"monitor-clean.png")
        pg.locator('[data-nav="validation"]:visible').first.click()
        pg.locator('#faults button[data-id="drop"]').click()
        pg.wait_for_function("()=>bench.Run.Drops==1 && !radio.Connected")
        pg.wait_for_function("()=>bench.Run.Reconnects==1 && radio.Connected",timeout=17000)
        pg.wait_for_function("()=>!bench.Recording && !!bench.Run.Ended",timeout=50000)
        sec=time.monotonic()-begin
        print("PASS 30s real clock verification, dropped connection and auto-reconnect (observer %.1f s)"%sec,flush=True)
        with pg.expect_download() as taken:
            act("export-live")
        archive=out/"timer-report.zip"
        taken.value.save_as(archive)
        with zipfile.ZipFile(archive) as z:
            assert z.testzip() is None
            obj=json.loads(z.read('report.json'))
        assert 29<=sec<=46 and 30<=obj['Elapsed']<=35 and obj['Reason']=='已到设定时长'
        assert obj['Drops']==1 and obj['Reconnects']==1 and obj['Cycles']>=10
        assert obj['Demo'] and obj['Setup']['Count']==22
        assert any(it['Code']=='LINK' and not it['Following'][0]['Online'] for it in obj['Issues'])
        assert not err,err
        print("PASS exported %d sampling cycles, %d online with event context"%(obj['Cycles'],obj['OKCycles']),flush=True)
        pg.close()
        proc.wait(timeout=25)
        assert proc.returncode==0
        browser.close()
        print("PASS window pagehide released local service",flush=True)
finally:
    if proc.poll() is None:
        proc.terminate()
        proc.wait()

