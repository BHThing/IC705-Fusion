#!/usr/bin/env python3
"""Build the portable bilingual Fusion P2 operation gallery from the actual test frames."""
import argparse
import json
from pathlib import Path

from fusion_gallery import pack_png

HERE = Path(__file__).resolve().parent
LABELS = {
    'p': 'LVGL · 本地模拟',
    'b': 'ARM · APP.BIN',
    'a': 'ARM · SSTV.BIN',
    'u': 'LVGL · 测试相册',
    's': 'LVGL · 历史轨道回放',
}


def build(args):
    groups, rows = [], []
    sources = {'p': args.p2, 'b': args.boot, 'a': args.picker, 'u': args.ui, 's': args.sat}
    for line in (HERE / 'fusion_screens.txt').read_text(encoding='utf-8').splitlines():
        if line.startswith('# '):
            groups.append(line[2:])
            continue
        if not line:
            continue
        kind, stem, title, caption = line.split('|')
        if not groups or kind not in LABELS or not stem.replace('-', '').replace('_', '').isalnum():
            raise ValueError(f'Unexpected scene {stem}')
        pair = []
        for lang in ('zh', 'en'):
            if kind == 's':
                f = sources[kind] / lang / (stem + '.png')
            else:
                f = sources[kind] / (('en-' if lang == 'en' else '') + stem + '.png')
            pair.append(pack_png(f))
        if pair[0] == pair[1]:
            raise ValueError(f'Expected two different languages for {stem}')
        rows.append([len(groups) - 1, stem, title, caption, LABELS[kind], *pair])
    if not rows or len(set(r[1] for r in rows)) != len(rows):
        raise ValueError('Gallery is empty or contains duplicate keys')
    template = (HERE / 'fusion_screens.html').read_text(encoding='utf-8')
    data = json.dumps([groups, rows], ensure_ascii=False, separators=(',', ':')).replace('<', r'\u003c')
    if template.count('GALLERYDATA') != 1 or template.count('PAIRCOUNT') != 1:
        raise ValueError('Unexpected template')
    html = template.replace('PAIRCOUNT', str(len(rows))).replace('GALLERYDATA', data)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(html.encode('utf-8'))
    print(f'{args.out.name}: {len(groups)} groups, {len(rows)} bilingual pairs')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('p2', 'boot', 'picker', 'ui', 'sat', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    build(parser.parse_args())
