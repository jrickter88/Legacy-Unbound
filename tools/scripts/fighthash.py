#!/usr/bin/env python3
"""The same fight on every platform (docs/statehash.md, "The same fight
everywhere"): gamecheck.py's fighting route into A1 with damage on, 1,500
frames on the fixed clock, a state hash every frame (GDL_STATEHASH_EVERY=1).
Every build must make the same game of it, frame for frame: a call the C
compiler got wrong on one platform (#348: enemies never hit on arm64, as
the PC's MSVC build didn't) shows as a different hash.

    python3 tools/scripts/fighthash.py --exe <gdl> --disc <disc> [--work DIR] [--against FILE]
    python3 tools/scripts/fighthash.py --android [--work DIR] [--against FILE]

Prints "fight-hash <sha256>" (the SHA-256 of the hash lines, which ci.py
puts in this machine's commit status for the other machine to compare)
and the run's combat counts (GDL_GAMECHECK), and fails when enemies never
hit (a fight that isn't one). --against compares frame by frame with
another machine's file (tools/scripts/statehash_diff.py names the first
frame and part that differ). Nothing is committed: each machine keeps its
file in --work (the game's hashes are output of the player's disc).
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys

SCR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(SCR))
sys.path.insert(0, SCR)
import gamecheck  # noqa: E402

FRAMES = 1500
PAD = "gamecheck_fight_pad.txt"
LINE = re.compile(r"^\d+ all=")


def digest(path):
    """SHA-256 of the file's hash lines (the header and anything else left out)."""
    h = hashlib.sha256()
    n = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if LINE.match(line):
                h.update(line.strip().encode() + b"\n")
                n += 1
    return h.hexdigest(), n


def run(exe, disc, work):
    """The hash file, or (None, why)."""
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "user"))
    sh = os.path.join(work, "statehash.txt")
    extra = {"GDL_STATEHASH_EVERY": "1"}
    if exe is None:
        rc = gamecheck.run_android(work, PAD, FRAMES, dict(extra, GDL_STATEHASH="statehash.txt"))
    else:
        rc = gamecheck.run_here(exe, disc, work, PAD, FRAMES, dict(extra, GDL_STATEHASH=sh))
    if rc is None:
        return None, "the run hung"
    if not os.path.exists(sh):
        return None, "the run left no state hashes (exit %s; %s)" % (rc, os.path.join(work, "gdl.log"))
    return sh, None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--exe")
    ap.add_argument("--disc")
    ap.add_argument("--android", action="store_true", help="on the attached device or emulator (android.py)")
    ap.add_argument("--work", default=os.path.join(ROOT, "build", "fighthash"))
    ap.add_argument("--against", help="another platform's statehash.txt of the same run, to compare frame by frame")
    a = ap.parse_args()
    if not a.android and not (a.exe and a.disc):
        ap.error("--exe and --disc, or --android")
    work = os.path.abspath(a.work)
    sh, why = run(None if a.android else os.path.abspath(a.exe), a.disc, work)
    if not sh:
        print("FAIL " + why)
        return 1
    d, n = digest(sh)
    print("fight-hash %s (%d frames, %s)" % (d, n, sh))
    fails = []
    lines = gamecheck.read_report(os.path.join(work, "gamecheck.txt"))
    if lines:
        t = lines[-1][2]
        print("fight: to frame %d, attacks %d, hits %d, struck %d, damage %d"
              % (lines[-1][0], t["attacks"], t["hits"], t["struck"], t["damage"]))
        if not t["hits"] or not t["damage"]:
            fails.append("the enemies never hit player 1: not a fight (gamecheck.py's fight run says why)")
    else:
        fails.append("no combat report (GDL_GAMECHECK)")
    if n < FRAMES - 60:
        fails.append("only %d frames hashed of %d" % (n, FRAMES))
    if a.against:
        p = subprocess.run([sys.executable, os.path.join(SCR, "statehash_diff.py"), a.against, sh],
                           capture_output=True, text=True)
        print(p.stdout.strip())
        if p.returncode:
            fails.append("the fight differs from %s (statehash_diff.py above names the first frame)" % a.against)
    for f in fails:
        print("FAIL " + f)
    if not fails:
        print("PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
