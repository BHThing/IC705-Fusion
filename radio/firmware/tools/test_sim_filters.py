#!/usr/bin/env python3
"""Exercise the actual P2.2 touch panel, MAIN and twin PBT encoders.
The filter console reports IF width, shift and persisted per-slot data.
Run in a checkout with the screen simulator built.
"""
import pathlib
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SCRIPT = REPO / "sim" / "scripts" / "filters.txt"

# Main dial +3 clicks changes the third USB slot by +300 Hz. A soft
# filter survives DEF. PBT1/2 narrow by their difference, shift by their
# average. AM uses 200-Hz steps and FM never enters width-edit mode.
EXPECT = [
    "USB FIL2: 3.0k 2.4k 1.8k | SHARP | BW 2400 SFT 0 | PBT1 0 PBT2 0 | kept 0 0 0 0 0",
    "USB FIL3: 3.0k 2.4k 2.1k* | SHARP | BW 2100 SFT 0 | PBT1 0 PBT2 0 | kept 0 0 2 0 0",
    "USB FIL3: 3.0k 2.4k 2.1k* | SOFT | BW 2100 SFT 0 | PBT1 0 PBT2 0 | kept 0 0 2 0 0",
    "USB FIL3: 3.0k 2.4k 1.8k | SOFT | BW 1800 SFT 0 | PBT1 0 PBT2 0 | kept 0 0 0 0 0",
    "USB FIL3: 3.0k 2.4k 1.8k | SHARP | BW 1650 SFT 75 | PBT1 150 PBT2 0 | kept 0 0 0 3 0",
    "USB FIL3: 3.0k 2.4k 1.8k | SHARP | BW 1550 SFT 25 | PBT1 150 PBT2 -100 | kept 0 0 0 3 -2",
    "USB FIL3: 3.0k 2.4k 1.8k | SHARP | BW 1800 SFT 0 | PBT1 0 PBT2 0 | kept 0 0 0 0 0",
    "AM FIL2: 9.0k 6.4k* 3.0k | - | BW 6400 SFT 0 | PBT1 0 PBT2 0 | kept 0 159 0 0 0",
    "FM FIL1: 15.0k 10.0k 7.0k | - | BW 15000 SFT 0 | PBT1 0 PBT2 0",
    "FM FIL2: 15.0k 10.0k 7.0k | - | BW 10000 SFT 0 | PBT1 0 PBT2 0",
]


def main():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print(f"test_sim_filters: {what}")

    if not SIM.exists():
        print(f"test_sim_filters: {SIM} not built (python3 build.py --sim)")
        print("test_sim_filters 1 checks, 1 failed")
        return 1
    for old in (REPO / "sim" / "out").glob("filters_0*.png"):
        old.unlink()                    # this run's shots only
    r = subprocess.run([str(SIM), "-v", str(SCRIPT)], cwd=REPO, capture_output=True, text=True,
                       timeout=600)
    check(r.returncode == 0, f"simulator exit status {r.returncode}")
    out = r.stdout + r.stderr           # the console's answers and the log
    lines = [l for l in out.splitlines() if " FIL" in l and "|" in l]
    check(len(lines) == len(EXPECT), f"{len(lines)} filter lines, not {len(EXPECT)}")
    for got, want in zip(lines, EXPECT):
        check(got == want, f"got  {got!r}\n                  want {want!r}")
    for i in range(1, 6):
        check(any((REPO / "sim" / "out").glob(f"filters_0{i}_*.png")), f"shot filters_0{i} missing")
    print(f"test_sim_filters {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
