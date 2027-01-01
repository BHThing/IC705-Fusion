#!/usr/bin/env python3
"""Bilingual offline APRS popup endurance test for the FAT panel simulator.

Use the output folder from test_fusion_p25.py for the initial keyboard
sequence. The normal simulator can also deliver unrelated positions over
time. Always tap Details to read, as the third button becomes Position
when a location is available. The arrow label then changes to APRS.
"""
import argparse
from pathlib import Path
import tempfile, os, subprocess, re, shutil

from test_fusion_ui import FW, SIM


def exercise(rd, panel, out, lang):
    start = (panel / (lang + '-alert.sim')).read_text()
    prefix, marker, _ = start.partition('shot ' + lang + '-msgtools.png')
    assert marker and 'p25rx ' not in prefix

    def msg(i, ssid=7):
        return ('p25rx RF W8TEST-9>APRS::BI1QSO-%d :TEST %04d REPEAT%04d{%04d\nwait 260\n'
                % (ssid, i, i, i))

    s = prefix + msg(0, 8) + 'wait 250\np25state\n'
    expected = [dict(unread=0, popup=0)]
    for i in range(1, 13):
        s += msg(i) + msg(i)
    s += 'wait 700\np25state\n'
    expected.append(dict(unread=8, local=8, popup=0, dupmsg=12))
    s += 'ui key EXIT\nwait 340\n' * 4 + 'wait 1450\np25state\n'
    expected.append(dict(unread=8, popup=1))
    for i in range(8, 0, -1):
        s += 'ui touch 298 221\nwait 1800\np25state\n'
        expected.append(dict(unread=i-1, popup=int(i > 1)))
    for i in range(13, 113):
        s += msg(i) + 'wait 1350\np25state\nui key EXIT\nwait 360\np25state\n'
        expected.append(dict(unread=1, popup=1))
        expected.append(dict(unread=1, popup=0, arrow=11))
        s += msg(i) + 'ui touch 432 37\nwait 355\np25state\nui touch 78 224\nwait 410\np25state\n'
        s += 'ui key EXIT\nwait 350\nui key EXIT\nwait 420\np25state\n'
        expected.append(dict(unread=1, popup=1))
        expected.append(dict(unread=0, popup=0, arrow=0))
        expected.append(dict(unread=0, popup=0))
    s += 'fit text\np2state\n'
    seq = out / (lang + '-stress.sim')
    seq.write_text(s)
    with tempfile.TemporaryDirectory() as temp:
        sd = Path(temp) / 'sd'
        (sd / 'IC-705').mkdir(parents=True)
        for n in ('LANG.FNT', 'LANG.TXT'):
            shutil.copyfile(rd / 'IC-705' / n, sd / 'IC-705' / n)
        env = {k:v for k,v in os.environ.items() if not k.startswith('FUSION_')}
        env['FUSION_TRACE'] = '1'
        result = subprocess.run([SIM / 'shackbox-card', '-o', out, '-c', sd,
                                 *(['-l'] if lang == 'zh' else []), seq], cwd=FW,
                                env=env, capture_output=True, timeout=300, text=True)
    log = result.stdout + '\n' + result.stderr
    (out / (lang + '.log')).write_text(log)
    assert result.returncode == 0 and 'TX=1' not in log and 'fit: 0 faults' in log, log[-300:]
    assert 'bad command' not in log
    rows = [dict(re.findall(r"(\w+)=(\S+)", x)) for x in log.splitlines() if x.startswith('P26 ')]
    assert len(rows) == len(expected), (len(rows), len(expected))
    for i, (row, check) in enumerate(zip(rows, expected)):
        assert all(row[k] == str(v) for k,v in check.items()), (i, row, check)
    for i in range(15, len(rows), 5):
        assert int(rows[i]['arrow']) == (1 if int(rows[i]['loc']) else 2)
    print(lang, '100 complete popup/EXIT/duplicate/reopen/read cycles plus overflow and wrong SSID passed',
          len(rows), 'snapshots', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sd', type=Path)
    parser.add_argument('panel', type=Path)
    parser.add_argument('out', type=Path)
    opt = parser.parse_args()
    if not __debug__:
        raise SystemExit('assertions required')
    opt.out.mkdir(exist_ok=True, parents=True)
    for language in ('zh', 'en'):
        exercise(opt.sd.resolve(), opt.panel.resolve(), opt.out.resolve(), language)
