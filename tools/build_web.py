#!/usr/bin/env python3
"""Build a self-contained ZIP with the same files as GitHub Pages.

The separate single-page converter works offline. Its other tool links open
GitHub Pages. Use the complete ZIP if those tools also need to work offline.
"""
import base64
import hashlib
from pathlib import Path
import re
import sys
import zipfile

from check_site import DOCS, main as verify_site

ORIGIN = "https://bhthing.github.io/IC705-Fusion/"
BASE = "IC705-Fusion-P2.6"


def single_file():
    page = (DOCS / "index.html").read_text(encoding="utf-8")
    css = (DOCS / "fusion.css").read_text(encoding="utf-8")
    page = page.replace('<link rel="stylesheet" href="fusion.css">', '<style>' + css + '</style>')
    images = {}
    for branch in ("Home", "Map", "Incoming"):
        for suffix in ("", "-EN"):
            key = branch + suffix
            raw = (DOCS / "screens" / f"{BASE}-{key}.png").read_bytes()
            images[key] = "data:image/png;base64," + base64.b64encode(raw).decode("ascii")
    page = page.replace(f'src="screens/{BASE}-Home.png"', 'src="' + images["Home"] + '"')
    for s in ("releases", "fusion"):
        code = (DOCS / (s + ".js")).read_text(encoding="utf-8")
        if s == "fusion":
            import json
            old = "'screens/IC705-Fusion-P2.6-'+id+(lang?'-EN':'')+'.png'"
            assert code.count(old) == 1
            code = ("const LOCAL_SHOTS=" + json.dumps(images) + ";\n" +
                    code.replace(old, "LOCAL_SHOTS[id+(lang?'-EN':'')]"))
        assert "</script>" not in code.lower()
        page = page.replace(f'<script src="{s}.js"></script>', '<script>' + code + '</script>')
    page = re.sub(r'href="([A-Za-z0-9._-]+\.html)"', r'href="' + ORIGIN + r'\1"', page)
    page = page.replace('仅在本机处理，不上传文件', '本机转换，其他工具链接需联网')
    page = page.replace('Local only · no upload', 'Offline conversion · other tools online')
    return page.encode("utf-8")


def build(dest):
    verify_site()
    dest.mkdir(parents=True, exist_ok=True)
    pack = dest / (BASE + "-Web.zip")
    converter = dest / (BASE + "-Converter.html")
    if pack.exists() or converter.exists():
        raise FileExistsError("Use a new output directory")
    with zipfile.ZipFile(pack, "x") as archive:
        for path in sorted(DOCS.rglob("*")):
            if not path.is_file() or path.name == ".nojekyll":
                continue
            assert not path.is_symlink() and path.suffix not in {".zip", ".exe", ".dat"}
            z = zipfile.ZipInfo(pack.stem + "/" + path.relative_to(DOCS).as_posix(), (2027, 1, 1, 0, 0, 0))
            z.create_system = 3
            z.external_attr = 0o100644 << 16
            archive.writestr(z, path.read_bytes(), zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(pack) as archive:
        assert archive.testzip() is None
        for path in archive.namelist():
            assert archive.read(path) == (DOCS / path.split("/", 1)[1]).read_bytes()
    with converter.open("xb") as page:
        page.write(single_file())
    for path in (pack, converter):
        print(hashlib.sha256(path.read_bytes()).hexdigest(), path.name)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("python3 tools/build_web.py OUTPUT_DIRECTORY")
    build(Path(sys.argv[1]))
