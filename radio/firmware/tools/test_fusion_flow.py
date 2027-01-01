#!/usr/bin/env python3
"""Real FAT image with independently generated photos, checked after the C flow."""
from pathlib import Path
from test_fusion_codec import profiles
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageOps

# Keep the middle row for the identity/hand-off checks. Add non-symmetric
# colour bars at the top to verify the JPEG -> TX -> RX -> BMP channel order.
BARS = ((255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0),
        (255, 0, 255), (255, 0, 0), (0, 0, 255), (0, 0, 0))


def run(path, fat):
    root = Path(path)
    card = root / "flow.img"
    print(f"FAT{fat}", flush=True)
    subprocess.run(["mkfs.vfat", "-C", "-F", str(fat), card, "16384" if fat == 16 else "65536"], check=True)
    first, second = root / "left.jpg", root / "right.jpg"
    src = Image.new("RGB", (320, 240), (7, 7, 7))
    src.paste((248, 248, 248), (160, 0, 320, 240))
    for i, colour in enumerate(BARS):
        src.paste(colour, (i*40, 0, (i+1)*40, 48))
    src.save(first)
    ImageOps.invert(src).resize((640, 480)).save(second)
    flags = [] if fat == 16 else ["all"]
    subprocess.run([sys.argv[1], card, first, second] + flags, check=True)
    subprocess.run(["fsck.vfat", "-n", card], check=True)
    for i, orig in enumerate((first, second), 1):
        output = root / f"photo-{i}.jpg"
        subprocess.run(["mcopy", "-i", card, f"::IC-705/PICTURE/PH{i:06d}.JPG", output], check=True)
        assert orig.read_bytes() == output.read_bytes()
    cases = [(320, 240, 0, 6), (800, 616, 1, 24), (320, 240, 0, 19)]
    if fat == 32:
        cases += [(320 if w == 160 else w, h*2 if h <= 128 else h, i%2, code)
                  for i, (code, _, w, h, _, _) in enumerate(profiles()) if code not in (6, 19, 24)]
        cases.append((256, 240, 0, 28))  # AVT 90, three VIS frames
        cases.append((320, 240, 0, 19))  # Robot 12, 3 ms porch before Y
    for i, (w, h, inv, code) in enumerate(cases, 1):
        output = root / f"decoded-{i}.bmp"
        subprocess.run(["mcopy", "-i", card, f"::SHACKBOX/SSTV/SSTV{i:04d}.BMP", output], check=True)
        with Image.open(output) as frame:
            assert frame.size == (w, h)
            left, right = (frame.getpixel((x, h//2))[0] for x in (w//4, 3*w//4))
            assert (left > 190 and right < 60) if inv else (left < 60 and right > 190)
            for j, colour in enumerate(BARS):
                want = tuple(255-c for c in colour) if inv else colour
                if code in (21, 22, 23):
                    want = (round(sum(a*b for a, b in zip(want, (0.299, 0.587, 0.114)))),) * 3
                got = frame.getpixel(((2*j+1)*w//16, h//10))
                assert max(abs(a-b) for a, b in zip(got, want)) <= 24, (code, j, want, got)
    print(f"fusion_flow_colours {len(cases)*len(BARS)} RGB triplets matched")
    print(f"fusion_flow_files {2+len(cases)} checks, 0 failed")
    if fat == 32 and os.environ.get("FUSION_FLOW_CARD"):
        target = Path(os.environ["FUSION_FLOW_CARD"])
        with target.open("xb") as out, card.open("rb") as src:
            shutil.copyfileobj(src, out)


if __name__ == "__main__":
    for fat in (16, 32):
        with tempfile.TemporaryDirectory() as path:
            run(path, fat)
