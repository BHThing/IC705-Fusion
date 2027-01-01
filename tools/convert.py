#!/usr/bin/env python3
"""Verify a known IC-705 Fusion distribution and export its exact SD or root layout.

The input is read only. Conversion operates on previously indexed archives,
never on firmware internals. Requires Python 3.10+ and releases.json.
"""
from __future__ import annotations

import argparse
import hashlib
from io import BytesIO
import json
from pathlib import Path
import struct
from zipfile import ZipFile

TABLE = Path(__file__).with_name("releases.json")
MAX_SIZE = 40 * 1024 * 1024


def sha(data):
    return hashlib.sha256(data).hexdigest()


def require(test, error="unexpected release structure"):
    if not test:
        raise ValueError(error)


def change_folder(data: bytes, old: str, new: str) -> bytes:
    """Rewrite only ZIP entry names, their lengths and directory offsets.

    Limited to known single-disk Fusion archives with simple deflate records.
    No generic ZIP extraction or desktop container parsing.
    """
    header = bytearray()
    directory = bytearray()
    trailer = bytearray(data[-22:])
    sig, disk, diskdir, local_n, count, size, pos, comment = struct.unpack("<4s4H2LH", trailer)
    require(sig == b"PK\x05\x06" and not (disk or diskdir or comment))
    require(pos + size == len(data) - 22 and 48 <= local_n == count <= 100)
    start = pos
    last = 0
    for _ in range(count):
        c = bytearray(data[pos:pos + 46])
        require(c[:4] == b"PK\x01\x02" and not any(c[30:36]))
        n = struct.unpack_from("<H", c, 28)[0]
        offset = struct.unpack_from("<L", c, 42)[0]
        require(offset == last)
        l = bytearray(data[offset:offset + 30])
        require(l[:4] == b"PK\x03\x04" and l[4:28] == c[6:30])
        require(l[6:10] == b"\x00\x00\x08\x00" and l[28:] == b"\x00\x00")
        name = data[pos + 46:pos + 46 + n]
        require(name == data[offset + 30:offset + 30 + n])
        s = name.decode("ascii")
        require(s.startswith(old) and not set(s.split("/")) & {".", "..", ""})
        require("\\" not in s and ":" not in s)
        target = (new + s[len(old):]).encode("ascii")
        struct.pack_into("<H", l, 26, len(target))
        struct.pack_into("<H", c, 28, len(target))
        struct.pack_into("<L", c, 42, len(header))
        p = offset + 30 + n
        last = p + struct.unpack_from("<L", l, 18)[0]
        header.extend(l + target)
        header.extend(data[p:last])
        directory.extend(c + target)
        pos += 46 + n
    require(last == start and pos == len(data) - 22)
    struct.pack_into("<LL", trailer, 12, len(directory), len(header))
    return bytes(header + directory + trailer)


def verify_sd(sd: bytes, ref: dict):
    require(len(sd) == ref["size"] and sha(sd) == ref["sha256"], "SD ZIP checksum mismatch")
    with ZipFile(BytesIO(sd)) as z:
        prefix = ref["prefix"]
        names = z.namelist()
        require(len(names) == len(set(names)) == ref["count"])
        require(all(name.startswith(prefix) for name in names))
        manifest = z.read(prefix + "FUSION-SHA256.json")
        require(sha(manifest) == ref["manifest"])
        expected = json.loads(manifest)["files"]
        actual = {name[len(prefix):]: sha(z.read(name))
                  for name in names if name.startswith(prefix + "IC-705/")}
        require(len(actual) == 48 and actual == expected, "card file mismatch")
        require(sum(p.startswith("IC-705/APPS/") for p in actual) == 42)


def convert(data: bytes, table: dict, output: str = "sd"):
    require(0 < len(data) <= MAX_SIZE, "input size out of range")
    fingerprint = sha(data)
    for ver, ref in table["sd"].items():
        if fingerprint == ref["sha256"]:
            sd = data
            break
        if fingerprint == ref["root"]["sha256"]:
            sd = change_folder(data, "", ref["prefix"])
            break
    else:
        desk = next((d for d in table["desk"].values() if d["sha256"] == fingerprint), None)
        require(desk, "unrecognized or changed ZIP, use an original release")
        require("sd" in desk, "Station Desk 1.0.0 does not contain firmware")
        ver = desk["sd"]
        ref = table["sd"][ver]
        p = desk["offset"]
        sd = data[p:p + ref["size"]]
    verify_sd(sd, ref)
    if output == "root":
        sd = change_folder(sd, ref["prefix"], "")
        ref = ref["root"]
        require(sha(sd) == ref["sha256"] and len(sd) == ref["size"], "output checksum mismatch")
    else:
        require(output == "sd", "invalid format")
    return ver, ref["file"], sd


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--format", choices=["sd", "root"], default="sd")
    parser.add_argument("--out", type=Path, help="existing output folder, default: verify only")
    opt = parser.parse_args()
    require(opt.archive.is_file() and opt.archive.stat().st_size <= MAX_SIZE, "invalid input")
    ver, name, data = convert(opt.archive.read_bytes(), json.loads(TABLE.read_text()), opt.format)
    print(f"{ver} | 48/48 | {sha(data)}  {name}")
    if opt.out:
        with (opt.out / name).open("xb") as dest:
            dest.write(data)
        print("Saved", opt.out / name)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as exc:
        raise SystemExit(f"Stopped: {exc}")
