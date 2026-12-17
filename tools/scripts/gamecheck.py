#!/usr/bin/env python3
"""The game's real rules checked headless, with damage on (docs/statehash.md,
"Real rules"). Every other CI game run sets GDL_NO_DAMAGE=1, so a game
where enemies never hit the player passed them all.

    python3 tools/scripts/gamecheck.py --exe build/ci-mac/gdl --disc <disc> [--work DIR] [--only idle|fight|pickup] [--no-damage]
    python3 tools/scripts/gamecheck.py --android [--work DIR] [--only idle|fight|pickup]

--no-damage is the check's own check: idle and fight with GDL_NO_DAMAGE=1
must fail on player 1's damage (ci.py runs it after the real runs).

--android runs the same games on the attached Android device or emulator
(ANDROID_SERIAL), with the APK installed and the disc pushed (android.py).

Runs into A1 (GDL_START_WAVE=0x100, A1 from frame 800) on the fixed clock,
one player, 2,400 frames each, GDL_GAMECHECK's report (src/game/gamecheck.c)
read back:

  idle:   gamecheck_idle_pad.txt, the player standing still among the
          grunts that gather at the start of A1: enemies attack, their
          hits land, player 1's health falls, player 1 dies and the game
          puts them back in play (a lone player continues with no input,
          so idling never reaches game over), and the run goes on to its
          frame limit, no crash;
  fight:  gamecheck_fight_pad.txt, from frame 830 the player turning,
          stepping and swinging among them: the player's blows land, and
          enemies attack, hit and hurt the player;
  pickup: gamecheck_pickup_pad.txt, the stick held up from frame 2200:
          player 1 takes the green gem by the wall: the pickups count and
          player 1's crystals go up;
  save:   after the pickup run (not on Android), its save and one in
          v0.9.5's format read back after a relaunch.

Prints each run's totals, then PASS or every failure, and exits 0 or 1.
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCR = os.path.join(ROOT, "tools", "scripts")

# name, pad, frames, what must hold
RUNS = (("idle", "gamecheck_idle_pad.txt", 2400, ("attacks", "hits", "damage", "hurt", "deaths", "back")),
        ("fight", "gamecheck_fight_pad.txt", 2400, ("struck", "attacks", "hits", "damage", "hurt")),
        ("pickup", "gamecheck_pickup_pad.txt", 2400, ("pickups", "gems")))
# The pickup run also saves player 1 to this slot just before its end
# (gamecheck.c's GDL_GAMECHECK_SAVE), for the save check after it.
SAVE_SLOT, FORMAT_SLOT = 3, 5
WHY = {"attacks": "no enemy started an attack",
       "hits": "no enemy attack landed",
       "struck": "the player's blows never landed (the pad script missed the fight)",
       "damage": "player 1 never lost health",
       "hurt": "player 1's health never fell below its start",
       "deaths": "player 1 never died",
       "back": "player 1 died and the game never put them back in play",
       "pickups": "player 1 picked nothing up",
       "gems": "player 1's crystals didn't go up (the green gem not taken)"}
LINE = re.compile(r"frame (\d+) mode 0x([0-9a-f]+) hp ([-\d.]+),\S+ attacks (\d+) hits (\d+) struck (\d+) "
                  r"damage (\d+) pickups (\d+) deaths (\d+) back (\d+) over (\d+) gold (-?\d+) keys (-?\d+) "
                  r"potions (-?\d+) gems (-?\d+)")


def read_report(path):
    """[(frame, hp1, {counter: n})], one per line of the report."""
    out = []
    try:
        f = open(path, encoding="utf-8", errors="replace")
    except OSError:
        return out
    with f:
        for line in f:
            m = LINE.match(line)
            if m:
                g = m.groups()
                out.append((int(g[0]), float(g[2]), dict(zip(
                    ("attacks", "hits", "struck", "damage", "pickups", "deaths", "back", "over", "gold", "keys", "potions",
                     "gems"), map(int, g[3:])))))
    return out


def settings(name, pad, frames):
    """The run's settings, the same on every platform."""
    return dict(GDL_FIXED_CLOCK="1", GDL_WATCHDOG="30", GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", GDL_MOVIES="0",
                GDL_START_SCREEN="0", GDL_START_WAVE="0x100", GDL_WAITS_FREE="1", GDL_INTERPOLATE="0",
                GDL_FRAMES=str(frames))


def run_here(exe, disc, d, pad, frames, extra=None, log="gdl.log", report="gamecheck.txt"):
    """exe on this machine: its exit code, or None when it hung. pad None:
    no pad script (and no start wave)."""
    env = dict(os.environ, GDL_DISC_DIR=disc, GDL_USER_DIR=os.path.join(d, "user"),
               GDL_LOG=os.path.join(d, log), GDL_GAMECHECK=os.path.join(d, report), **settings(None, pad, frames))
    if pad:
        env["GDL_PAD_SCRIPT"] = os.path.join(SCR, pad)
    else:
        env.pop("GDL_START_WAVE", None)
        env.pop("GDL_PAD_SCRIPT", None)
    for n in (log, report):  # never a report left from an earlier run
        if os.path.exists(os.path.join(d, n)):
            os.remove(os.path.join(d, n))
    if sys.platform == "darwin":
        env["SDL_VIDEODRIVER"] = "offscreen"
    for k in ("GDL_NO_DAMAGE", "GDL_DATA_VERIFY", "GDL_STATEHASH"):
        env.pop(k, None)
    env.update(extra or {})
    try:
        return subprocess.run([exe], cwd=d, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=300).returncode
    except subprocess.TimeoutExpired:
        return None


def run_android(d, pad, frames, extra=None):
    """On the attached Android device or emulator (ANDROID_SERIAL), through
    android.py run with the APK installed and the disc pushed: 0 when the
    game ended at its frame limit (gdl.log's "stop: frame limit"), None
    when it hung. extra: more settings (a file one names by a bare name
    comes back into d)."""
    cmd = [sys.executable, os.path.join(SCR, "android.py"), "run", "--out", d, "--timeout", "600",
           "--push", os.path.join(SCR, pad), "--env", "GDL_PAD_SCRIPT=$EXT/" + pad,
           "--env", "GDL_GAMECHECK=gamecheck.txt"]
    for k, v in dict(settings(None, pad, frames), **(extra or {})).items():
        cmd += ["--env", "%s=%s" % (k, v)]
    out = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout
    with open(os.path.join(d, "android-run.txt"), "w") as f:
        f.write(out)
    if "still running after" in out:
        return None
    try:
        with open(os.path.join(d, "gdl.log"), encoding="utf-8", errors="replace") as f:
            return 0 if "gdl: stop: frame limit" in f.read() else 1
    except OSError:
        return 1


def one(exe, disc, work, name, pad, frames, want, no_damage=False):
    """The failures of one run, and a line of its totals. exe None: on
    Android. no_damage: with GDL_NO_DAMAGE=1 (--no-damage)."""
    d = os.path.join(work, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "user"))
    report = os.path.join(d, "gamecheck.txt")
    extra = {"GDL_GAMECHECK_SAVE": "%d:%d" % (frames - 10, SAVE_SLOT)} if name == "pickup" else {}
    if no_damage:
        extra["GDL_NO_DAMAGE"] = "1"
    rc = run_android(d, pad, frames) if exe is None else run_here(exe, disc, d, pad, frames, extra)
    if rc is None:
        return ["%s: hung" % name], ""
    returncode = rc
    lines = read_report(report)
    if not lines:
        return ["%s: no report (exit %d; see %s)" % (name, returncode, os.path.join(d, "gdl.log"))], ""
    last = lines[-1]
    tot = last[2]
    # Player 1's health once in A1 (the first line with any) and its lowest after.
    first = next((i for i, l in enumerate(lines) if l[1] > 0), None)
    start = lines[first][1] if first is not None else 0.0
    low = min(l[1] for l in lines[first:]) if first is not None else 0.0
    tot = dict(tot, hurt=int(low < start),
               gems=tot["gems"] - lines[first][2]["gems"] if first is not None else 0)
    summary = "%s: to frame %d, %s, player 1's health %.0f to %.0f (lowest %.0f)" % (
        name, last[0], ", ".join("%s %d" % (k, tot[k]) for k in
                                 ("attacks", "hits", "struck", "damage", "pickups", "gems", "deaths", "back")),
        start, last[1], low)
    fails = ["%s: %s" % (name, WHY[k]) for k in want if not tot[k]]
    if returncode != 0:
        fails.append("%s: exit %d, not the frame limit (see %s)" % (name, returncode, os.path.join(d, "gdl.log")))
    elif last[0] < frames:
        fails.append("%s: the report stopped at frame %d of %d" % (name, last[0], frames))
    return fails, summary


# ---- saves ----

# A save the way the game writes it (docs/xapi.md, "save"; checked against
# one v0.9.5 wrote): <user>/U/0000000000<slot as UTF-16 hex>/Game.xsv is
# the SHA-1 of the P_SAVE record, then the record (0x2A74 bytes, struct
# P_SAVE in the decomp's shared/player.h), and SaveMeta.xbx is
# "Name=<name>\r\n" in UTF-16 with a BOM.
P_SAVE = 0x2A74
FORMAT_SAVE = {"name": "CI", "class": 6, "leveltot": 16, "exp": 153, "gold_found": 77, "gems": 3}


def write_save(user, slot, f):
    body = bytearray(P_SAVE)
    body[0:len(f["name"])] = f["name"].encode("ascii")
    alt = f["class"]
    struct.pack_into("<h", body, 0x8, alt)                          # last_alttype
    struct.pack_into("<H", body, 0xE, f["leveltot"])                # leveltot
    struct.pack_into("<i", body, 0x10 + alt * 0x18, f["exp"])       # atts[alt].exp
    struct.pack_into("<i", body, 0x190 + alt * 0x1C + 0x14, f["gold_found"])  # stats[alt].gold_found
    struct.pack_into("<h", body, 0x350 + alt * 0x254 + 0x1E, f["gems"])       # stuff[alt].crystals[0]
    d = os.path.join(user, "U", "0000000000%02X" % ord(str(slot)))
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "Game.xsv"), "wb") as fh:
        fh.write(hashlib.sha1(bytes(body)).digest() + bytes(body))
    with open(os.path.join(d, "SaveMeta.xbx"), "wb") as fh:
        fh.write(("\ufeffName=%s\r\n" % f["name"]).encode("utf-16-le"))


SAVE_LINE = re.compile(r"(save|load) slot (\d+) rc (-?\d+) name (\S*) class (-?\d+) leveltot (\d+) exp (-?\d+) "
                       r"gold_found (-?\d+) gems (-?\d+)")


def save_facts(path):
    """{(save|load, slot): {fact: value}} from a report."""
    out = {}
    try:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        return out
    for l in lines:
        m = SAVE_LINE.match(l)
        if m:
            g = m.groups()
            out[(g[0], int(g[1]))] = {"rc": int(g[2]), "name": g[3], "class": int(g[4]), "leveltot": int(g[5]),
                                     "exp": int(g[6]), "gold_found": int(g[7]), "gems": int(g[8])}
    return out


def save_check(exe, disc, work):
    """After the pickup run: the game started again with its user folder
    (a relaunch) reads back the save it wrote, and a save in v0.9.5's
    format written here (write_save): every fact the same. The failures,
    and a line."""
    d = os.path.join(work, "pickup")
    wrote = save_facts(os.path.join(d, "gamecheck.txt")).get(("save", SAVE_SLOT))
    if not wrote or wrote["rc"] != 1:
        return ["save: the pickup run didn't save player 1 (%s)" % os.path.join(d, "gamecheck.txt")], ""
    write_save(os.path.join(d, "user"), FORMAT_SLOT, FORMAT_SAVE)
    rc = run_here(exe, disc, d, None, 60, {"GDL_GAMECHECK_LOAD": "%d,%d" % (SAVE_SLOT, FORMAT_SLOT)},
                  log="relaunch.log", report="relaunch.txt")
    got = save_facts(os.path.join(d, "relaunch.txt"))
    fails = []
    if rc != 0:
        fails.append("save: the relaunch exit %s (%s)" % (rc, os.path.join(d, "relaunch.log")))
    for slot, want, what in ((SAVE_SLOT, dict(wrote), "the save it wrote"),
                             (FORMAT_SLOT, dict(FORMAT_SAVE, rc=1), "a save in v0.9.5's format")):
        have = got.get(("load", slot))
        if have != want:
            fails.append("save: after a relaunch the game read %s back as %s, not %s" % (what, have, want))
    return fails, ("save: slot %d written in A1 (class %d, level total %d, %d exp, %d gems) and read back after a "
                   "relaunch, and a v0.9.5-format save read too" % (SAVE_SLOT, wrote["class"], wrote["leveltot"],
                                                                    wrote["exp"], wrote["gems"]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--exe")
    ap.add_argument("--disc")
    ap.add_argument("--android", action="store_true",
                    help="on the attached Android device or emulator (APK installed, disc pushed) instead")
    ap.add_argument("--work", default=os.path.join(ROOT, "build", "gamecheck"))
    ap.add_argument("--only", choices=[r[0] for r in RUNS])
    ap.add_argument("--no-damage", action="store_true",
                    help="the check's own check: idle and fight with GDL_NO_DAMAGE=1 must fail on player 1's damage")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)  # the games run in their own folders
    if not a.android and not (a.exe and a.disc):
        ap.error("--exe and --disc, or --android")
    if a.no_damage:
        if a.android:
            ap.error("--no-damage runs here only")
        missed = []
        for name, pad, frames, want in RUNS[:2]:
            f, summary = one(os.path.abspath(a.exe), a.disc, a.work, name, pad, frames, want, no_damage=True)
            print(summary)
            if "%s: %s" % (name, WHY["damage"]) not in f:
                missed.append(name)
        for name in missed:
            print("FAIL %s: with GDL_NO_DAMAGE=1 it still saw player 1 lose health: the check can't see damage" % name)
        if not missed:
            print("PASS (with damage off, idle and fight fail on player 1's damage, as they must)")
        return 1 if missed else 0
    fails = []
    for name, pad, frames, want in RUNS:
        if a.only and name != a.only:
            continue
        f, summary = one(None if a.android else os.path.abspath(a.exe), a.disc, a.work, name, pad, frames, want)
        if summary:
            print(summary)
        fails += f
        if name == "pickup" and not a.android:
            f, summary = save_check(os.path.abspath(a.exe), a.disc, a.work)
            if summary:
                print(summary)
            fails += f
    for f in fails:
        print("FAIL " + f)
    if not fails:
        print("PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
