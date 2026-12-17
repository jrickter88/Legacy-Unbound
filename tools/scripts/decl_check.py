#!/usr/bin/env python3
"""Calls with no prototype in the game's C, on a compiler that isn't MSVC
(docs/build.md, "Undeclared calls").

    python3 tools/scripts/decl_check.py --build build/ci-mac [--list]

The game build compiles the decomp's units with -w and -Wno-error for
implicit declarations, as their MSVC-only declarations (#ifdef _MSC_VER)
leave some calls undeclared elsewhere. In C such a call passes floats as
doubles and reads the result as int: on arm64 enemy.8d.c's
LineCylinderCollide and fqdist calls never matched, and enemies never hit
the player (#348). This re-runs each C unit of the game (the decomp's
copies in gen/src/code, and src/game) with the build's own command
(ninja -t compdb), as -fsyntax-only, with -w and the -Wno-error flags
taken out and these made errors:

  implicit-function-declaration         a call with no prototype
  int-conversion                        an int used as a pointer, or back
  incompatible-function-pointer-types   a function pointer of another type

Each finding is "<kind> <name>" (the function, or the file for the other
two); tools/scripts/decl_allow.txt lists the known ones, each with why it
is safe. A finding not on that list fails, so a new undeclared call can't
slip in; one on the list that no longer occurs is reported, to be taken
off. --list prints every finding. Prints PASS or the failures; exits 0 or 1.
"""
import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ALLOW = os.path.join(ROOT, "tools", "scripts", "decl_allow.txt")
CHECKS = ("implicit-function-declaration", "int-conversion", "incompatible-function-pointer-types")
DROP = ("-w", "-Wall", "-Wextra", "-fpermissive", "-c", "-MD")
DROP_ARG = ("-o", "-MT", "-MF")
UNDECLARED = re.compile(r"call to undeclared (?:library )?function '([^']+)'|"
                        r"implicit declaration of function '([^']+)'")


def units(build):
    p = subprocess.run(["ninja", "-C", build, "-t", "compdb"], capture_output=True, text=True)
    if p.returncode:
        sys.exit("decl_check: ninja -t compdb failed in %s: %s" % (build, p.stderr.strip()))
    out = []
    for e in json.loads(p.stdout):
        f = e["file"]
        if f.endswith(".c") and ("/gen/src/code/" in f or "/src/game/" in f):
            out.append(e)
    return out


def command(e):
    args = shlex.split(e["command"])
    cmd, skip = [], False
    for a in args:
        if skip:
            skip = False
            continue
        if a in DROP_ARG:
            skip = True
            continue
        if a in DROP or a.startswith("-Wno-error=") or a.startswith("-Werror"):
            continue
        cmd.append(a)
    # The checks only: every other warning off, these three errors.
    cmd[1:1] = ["-fsyntax-only", "-Wno-everything"] + ["-Werror=" + c for c in CHECKS]
    return cmd


def findings(e):
    p = subprocess.run(command(e), cwd=e["directory"], capture_output=True, text=True)
    out = set()
    rel = os.path.basename(e["file"])
    for line in p.stderr.splitlines():
        if ": error:" not in line:
            continue
        m = UNDECLARED.search(line)
        if m:
            out.add(("implicit-function-declaration", m.group(1) or m.group(2), rel))
            continue
        kind = next((c for c in CHECKS if "[-Werror,-W%s]" % c in line), None)
        if kind:
            out.add((kind, rel, rel))
        elif "error:" in line and "fatal error" in line:
            out.add(("does-not-compile", rel, rel))
    return out


def allowed():
    out = {}
    if os.path.exists(ALLOW):
        with open(ALLOW, encoding="utf-8") as f:
            for line in f:
                line = line.split("#", 1)[0].strip()
                if line:
                    kind, name = line.split()
                    out[(kind, name)] = True
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--build", required=True, help="a game build folder (GDL_GAME_C, Ninja)")
    ap.add_argument("--list", action="store_true", help="print every finding")
    a = ap.parse_args()
    es = units(os.path.abspath(a.build))
    if not es:
        sys.exit("decl_check: no game C units in %s's compile database" % a.build)
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        found = set().union(*pool.map(findings, es))
    allow = allowed()
    by = {}
    for kind, name, unit in found:
        by.setdefault((kind, name), set()).add(unit)
    if a.list:
        for (kind, name), us in sorted(by.items()):
            print("%s %s  (%s)" % (kind, name, ", ".join(sorted(us))))
    new = sorted(k for k in by if k not in allow)
    gone = sorted(k for k in allow if k not in by)
    print("decl_check: %d units, %d findings, %d allowed" % (len(es), len(by), len(by) - len(new)))
    for kind, name in gone:
        print("note: %s %s is on decl_allow.txt but no longer occurs: take it off" % (kind, name))
    for kind, name in new:
        print("FAIL %s %s in %s" % (kind, name, ", ".join(sorted(by[(kind, name)]))))
    if not new:
        print("PASS")
    return 1 if new else 0


if __name__ == "__main__":
    sys.exit(main())
