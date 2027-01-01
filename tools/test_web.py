#!/usr/bin/env python3
"""Check the offline web UI using Playwright and a loopback-only server.

Example: python3 tools/test_web.py --assets /path/to/verified/P2.6
"""
from argparse import ArgumentParser
from contextlib import contextmanager
from functools import partial
from hashlib import sha256
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
from threading import Thread

from playwright.sync_api import sync_playwright

from check_site import DOCS, ROOT


class Quiet(SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass


@contextmanager
def serve():
    handler = partial(Quiet, directory=str(DOCS))
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}/"
        finally:
            server.shutdown()
            thread.join()


def load(page, file, expected_ok):
    page.locator("#file").set_input_files(file)
    page.locator("#outputs:not([hidden]), .results.error").first.wait_for(
        state="visible", timeout=45000)
    assert page.locator("#outputs").is_visible() == expected_ok
    if expected_ok:
        assert page.locator("#percent").inner_text() == "48 / 48"
    else:
        for link in ("#sdLink", "#rootLink"):
            assert page.locator(link).get_attribute("href") is None


def download(page, link, ref):
    with page.expect_download(timeout=30000) as action:
        page.locator(link).click()
    artifact = action.value
    assert artifact.suggested_filename == ref["file"]
    assert sha256(artifact.path().read_bytes()).hexdigest() == ref["sha256"]
    return artifact


def check_page(browser, origin, width, assets):
    mobile = width < 600
    ctx = browser.new_context(viewport={"width": width, "height": 850},
                              is_mobile=mobile, has_touch=mobile, accept_downloads=True)
    page = ctx.new_page()
    bad = []
    page.on("pageerror", lambda exc: bad.append(str(exc)))
    page.on("console", lambda msg: bad.append(msg.text) if msg.type == "error" else None)
    page.on("request", lambda r: bad.append(r.url[:100])
            if not r.url.startswith((origin, "blob:", "data:")) else None)
    try:
        page.goto(origin)
        for language in ("zh-CN", "en"):
            if page.locator("html").get_attribute("lang") != language:
                page.locator("#lang").click()
            assert page.locator("html").get_attribute("lang") == language
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
            for key in ("Incoming", "Map", "Home"):
                control = page.locator(f'[data-screen="{key}"]')
                if mobile:
                    control.tap()
                else:
                    control.click()
                assert control.get_attribute("aria-pressed") == "true"
                suffix = "-EN.png" if language == "en" else ".png"
                assert page.locator("#shot").get_attribute("src").endswith(key + suffix)
            page.locator("#shot").evaluate("img => img.decode()")
        ctx.set_offline(True)
        load(page, {"name": "unrecognized.zip", "mimeType": "application/zip", "buffer": b"PK"}, False)
        if assets:
            catalog = json.loads((ROOT / "tools/releases.json").read_text(encoding="utf-8"))
            ref = catalog["sd"]["P2.6"]
            win = catalog["desk"]["1.2.7"]
            load(page, assets / win["file"], True)
            root = download(page, "#rootLink", ref["root"])
            load(page, root.path(), True)
            restored = download(page, "#sdLink", ref)
            if (assets / ref["file"]).exists():
                assert (assets / ref["file"]).read_bytes() == restored.path().read_bytes()
            page.locator("#clear").click()
            assert not page.locator("#outputs").is_visible()
            load(page, {"name": "example.dat", "mimeType": "application/octet-stream",
                        "buffer": b"not firmware"}, False)
        assert not bad, bad
        print("Passed", width, "px")
    finally:
        ctx.close()


def main():
    parser = ArgumentParser()
    parser.add_argument("--assets", type=Path, help="directory with the original 1.2.7 Windows ZIP")
    parser.add_argument("--chromium", help="optional installed Chromium executable path")
    args = parser.parse_args()
    with serve() as origin, sync_playwright() as pw:
        browser = pw.chromium.launch(headless=True, executable_path=args.chromium)
        try:
            for width in (320, 390, 768, 1366):
                check_page(browser, origin, width, args.assets)
        finally:
            browser.close()


if __name__ == "__main__":
    main()
