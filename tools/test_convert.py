"""Run with: python3 tools/test_convert.py [--assets DOWNLOAD_DIRECTORY]."""
from argparse import ArgumentParser
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZIP_DEFLATED
from io import BytesIO

from convert import change_folder, convert, sha, TABLE


def reject(data, table):
    try:
        convert(data, table)
    except ValueError:
        return
    raise AssertionError("invalid input accepted")


def test_all(folder=None):
    catalog = json.loads(TABLE.read_text())
    with TemporaryDirectory() as tmp:
        path = Path(tmp, "small.zip")
        prefix = "example/"
        with ZipFile(path, "w", ZIP_DEFLATED) as z:
            for i in range(48):
                z.writestr(prefix + str(i), bytes(range(i)))
        original = path.read_bytes()
        out = change_folder(original, prefix, "")
        with ZipFile(BytesIO(out)) as result:
            assert result.testzip() is None
            assert result.namelist() == list(map(str, range(48)))
        assert original == change_folder(out, "", prefix)
        for b in (b"", b"PK", b"unrelated", original, original[:-2], bytes(4096)):
            reject(b, catalog)
    if not folder:
        print("Synthetic conversion and rejection checks passed.")
        return
    tested = 0
    for v, ref in catalog["sd"].items():
        file = folder / ref["file"]
        if not file.exists():
            continue
        data = file.read_bytes()
        version, filename, root = convert(data, catalog, "root")
        assert version == v and filename == ref["root"]["file"]
        assert sha(root) == ref["root"]["sha256"]
        assert convert(root, catalog) == (v, file.name, data)
        with ZipFile(BytesIO(data)) as orig, ZipFile(BytesIO(root)) as dst:
            assert len(dst.namelist()) == len(orig.namelist())
            for name in dst.namelist():
                assert dst.read(name) == orig.read(ref["prefix"] + name)
        reject(bytes([data[0] ^ 1]) + data[1:], catalog)
        reject(data[:-7], catalog)
        print(v, "all files unchanged, reverse conversion identical")
        tested += 1
    for v, ref in catalog["desk"].items():
        path = folder / ref["file"]
        if not path.exists():
            continue
        if "sd" not in ref:
            reject(path.read_bytes(), catalog)
            print(v, "no bundled SD, correctly rejected")
            continue
        version, filename, data = convert(path.read_bytes(), catalog)
        assert version == ref["sd"] and filename == catalog["sd"][version]["file"]
        if (folder / filename).exists():
            assert data == (folder / filename).read_bytes()
        print(v, "->", version, "verified")
        tested += 1
    if not tested:
        raise SystemExit("No supported assets found")
    print("Release checks passed:", tested)


if __name__ == "__main__":
    parser = ArgumentParser()
    parser.add_argument("--assets", type=Path)
    test_all(parser.parse_args().assets)
