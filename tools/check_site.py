"""Static checks for the GitHub Pages and offline distribution."""
from html.parser import HTMLParser
import json
from pathlib import Path
import re
from urllib.parse import urlsplit, unquote

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"


class Check(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.path = path
        self.ids, self.anchors = set(), set()

    def handle_starttag(self, tag, attrs):
        for key, value in attrs:
            if key == "id" and self.path.name == "index.html":
                assert value not in self.ids, value
                self.ids.add(value)
            if key not in ("href", "src") or not value:
                continue
            if value.startswith("#"):
                self.anchors.add(value[1:])
                continue
            if value.startswith(("data:", "blob:")):
                continue
            u = urlsplit(value)
            if u.scheme or u.netloc:
                assert tag == "a", (self.path.name, str(value)[:100])
                continue
            target = (self.path.parent / unquote(u.path)).resolve()
            assert target.is_relative_to(DOCS) and target.is_file(), (self.path, value)


def main():
    js = (DOCS / "releases.js").read_text(encoding="utf-8")
    data = json.loads(js.split("const FUSION_RELEASES = ", 1)[1].strip().removesuffix(";"))
    assert data == json.loads((ROOT / "tools/releases.json").read_text(encoding="utf-8"))
    for name in ("Home", "Map", "Incoming"):
        for locale in ("", "-EN"):
            assert (DOCS / f"screens/IC705-Fusion-P2.6-{name}{locale}.png").is_file()
    pages = list(DOCS.glob("*.html"))
    for path in pages:
        parser = Check(path)
        parser.feed(path.read_text(encoding="utf-8-sig"))
        if path.name == "index.html":
            missing = parser.anchors - parser.ids
            assert not missing, missing
            script = (DOCS / "fusion.js").read_text(encoding="utf-8")
            refs = set(re.findall(r"\$\('([\w-]+)'\)", script))
            assert refs <= parser.ids, refs - parser.ids
    print(f"{len(pages)} offline pages. All static resources present. Release catalogs match.")


if __name__ == "__main__":
    main()
