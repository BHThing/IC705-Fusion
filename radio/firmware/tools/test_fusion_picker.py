#!/usr/bin/env python3
"""Exercise the offline Fusion SSTV picker in headless Chromium.

Optional UI test. Requires Playwright and Chromium. Serve just the supplied
generated preview to an isolated test page using a browser response fixture.
No HTTP service, radio, attached card or firmware image is used.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil

from playwright.sync_api import sync_playwright


def exercise(browser, html, width, touch, screenshots):
    context = browser.new_context(viewport={"width": width, "height": 900}, has_touch=touch,
                                  is_mobile=touch, device_scale_factor=2 if touch else 1,
                                  service_workers="block")
    page = context.new_page()
    page.set_default_timeout(6000)
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    url = "http://127.0.0.1/preview.html"

    def local(route):
        if route.request.url == url:
            route.fulfill(status=200, content_type="text/html; charset=utf-8", body=html)
        else:
            errors.append(route.request.url)
            route.abort()

    context.route("**/*", local)
    page.goto(url + "#pick")
    page.wait_for_selector("#touch [data-go='mode-list']")
    finger = context.new_cdp_session(page) if touch else None
    sheet, popup = page.locator("#modeRows"), page.locator("#modePopup")
    assert page.locator("#touch button").count() == 2  # selector and EXIT only
    for selector in ("#select", ".side", ".foot", "#prev", "#next"):
        assert page.locator(selector).is_hidden(), "duplicate mode navigation " + selector
    assert page.locator("#profileNumber").text_content() == "01 / 28"
    assert page.locator("#facts dd").all_text_contents() == ["160 × 120", "9 秒", "1 分钟", "02"]

    def click(target):
        if touch:
            target.tap()
        else:
            target.click()

    def frame(name):
        if screenshots:
            page.locator(".frame").screenshot(path=screenshots / f"{width}-{name}.png")

    def wait_frames(n=4):
        page.evaluate("""n => new Promise(resolve => {
            const frame=()=>--n ? requestAnimationFrame(frame) : resolve();
            requestAnimationFrame(frame);
        })""", n)

    def verify(n):
        assert popup.is_visible()
        assert sheet.locator("button").count() == 28
        assert sheet.locator("[aria-pressed=true]").get_attribute("data-mode") == str(n)
        assert page.locator("#touch").get_attribute("inert") is not None
        rect = sheet.bounding_box()
        assert 0 < rect["x"] < width-rect["width"]
        h = rect["height"]/5
        y = sheet.evaluate("node => node.scrollTop")
        assert abs(y - h*min(23, max(0, n-3))) < 2, (width, n, y, h)
        labels = sheet.locator("button").evaluate_all("bs=>bs.map(b=>b.getAttribute('aria-label'))")
        assert len(set(labels)) == 28 and all("×" in label and "秒" in label for label in labels)
        assert "Robot BW 8" in labels[0] and "Pasokon P7" in labels[-1]
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")

    def open_list(n):
        click(page.locator("#touch [data-go='mode-list']"))
        verify(n)

    def choose(n):
        click(sheet.locator(f"[data-mode='{n}']"))
        assert popup.is_hidden()
        assert page.locator("#touch").get_attribute("inert") is None

    def drag(start, stop):
        rect = sheet.bounding_box()
        x = round(rect["x"]+rect["width"]*.4)
        y1 = round(rect["y"]+rect["height"]*start)
        y2 = round(rect["y"]+rect["height"]*stop)
        before = page.evaluate("window.scrollY")
        if touch:
            def send(kind, y):
                points = [] if y is None else [{"x": x, "y": y}]
                finger.send("Input.dispatchTouchEvent", {"type": kind, "touchPoints": points})
            send("touchStart", y1)
            for i in range(1, 13):
                send("touchMove", round(y1+(y2-y1)*i/12))
            wait_frames(8)
            send("touchEnd", None)
        else:
            page.mouse.move(x, y1)
            page.mouse.down()
            page.mouse.move(x, y2, steps=14)
            page.mouse.up()
        wait_frames(22)
        assert popup.is_visible(), "drag selected a row"
        assert abs(before - page.evaluate("window.scrollY")) < 2, "scroll leaked to the page"
        assert page.url.endswith("#mode-list")
        return sheet.evaluate("node=>node.scrollTop")

    frame("button")
    open_list(1)
    frame("list")
    assert drag(.20, .80) == 0  # top edge must not become a tap
    down = drag(.89, .09)
    assert down > 0
    assert drag(.11, .77) < down
    if not touch:
        pos = sheet.evaluate("node=>node.scrollTop")
        page.mouse.wheel(0, 360)
        page.wait_for_function("old=>document.getElementById('modeRows').scrollTop > old", arg=pos)
    click(page.locator("#modeCancel"))
    assert page.url.endswith("#pick")
    open_list(1)
    page.keyboard.press("End")
    assert page.locator(":focus").get_attribute("data-mode") == "28"
    page.keyboard.press("Enter")
    assert page.url.endswith("#mode28")
    open_list(28)
    frame("last")
    page.keyboard.press("Escape")
    assert page.url.endswith("#mode28")
    # Open a different album file directly in the dialog and verify it is
    # kept across cancellation, selection and the two optional timings.
    page.goto(url + "#mode-list~mode16~back-rx2")
    page.wait_for_selector("#modePopup:not([hidden])")
    verify(16)
    choose(16)
    assert page.url.endswith("#mode16~back-rx2")
    click(page.locator("#touch [data-go='avt3']"))
    open_list(16)
    assert "99 秒" in sheet.locator("[data-mode='16']").get_attribute("aria-label")
    choose(16)
    assert page.url.endswith("#avt3~back-rx2")
    assert page.locator("#facts dd").nth(1).text_content() == "99 秒"
    open_list(16)
    choose(17)
    assert page.url.endswith("#mode17~back-rx2")
    page.goto(url + "#mode-list~r12p~back2")
    page.wait_for_selector("#modePopup:not([hidden])")
    verify(2)
    click(page.locator("#modeCancel"))
    assert page.url.endswith("#r12p~back2")
    open_list(2)
    choose(1)
    for n in range(2, 29):
        open_list(n-1)
        choose(n)
        assert page.url.endswith(f"#mode{n}~back2")
        assert page.locator("#profileNumber").text_content() == f"{n:02d} / 28"
        assert page.evaluate("document.documentElement.scrollWidth <= window.innerWidth")
    assert page.locator("#facts dd").all_text_contents() == ["640 × 496", "408 秒", "7 分钟", "115"]
    click(page.locator("#touch [data-go='back2']"))
    assert page.url.endswith("#back2")
    assert page.locator(".foot").is_visible()
    assert page.locator("#select" if width <= 850 else ".side").is_visible()
    assert not errors, errors
    print(width, "touch" if touch else "mouse", "28 choices, scroll both ways, cancel, variants, photo OK")
    context.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("html", type=Path)
    parser.add_argument("--chromium", default=shutil.which("chromium"))
    parser.add_argument("--screenshots", type=Path)
    args = parser.parse_args()
    if not __debug__:
        raise SystemExit("test assertions are required")
    if args.screenshots:
        args.screenshots.mkdir(parents=True, exist_ok=False)
    html = args.html.read_bytes()
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=args.chromium, headless=True)
        for width in (1240, 390, 320, 768):
            exercise(browser, html, width, width <= 768, args.screenshots)
        browser.close()


if __name__ == "__main__":
    main()
