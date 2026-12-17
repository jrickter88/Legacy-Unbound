#!/usr/bin/env python3
"""Leaving the game and coming back on Android (docs/android.md, "CI"):
Home, then back, and the screen off, then on, several times, on the
attached device or emulator (ANDROID_SERIAL) with the debug APK installed
and the disc pushed (android.py).

    python3 tools/scripts/android_lifecycle.py [--out DIR] [--cycles 3]

The game starts on the real clock with GDL_STATEHASH's file as a frame
counter (a line every 30 frames, flushed: src/game/statehash.c). First its picture
must not be black. Then each cycle: Home (KEYCODE_HOME), a wait, back
through the launcher icon's intent; then the screen off
(KEYCODE_SLEEP), a wait, on (KEYCODE_WAKEUP) and the keyguard dismissed.
After each return:

  - gdl.log has one more "app in the background" and "app in the
    foreground" (src/platform/sdl/platform.c, #342: the render thread gives
    the GL context back and takes it again);
  - the frame count goes on rising;
  - the picture (screencap) is not black: #342's bug was a black screen
    with the game and its sound running on.

At the end: no "GL error" or "GL context was lost" in gdl.log, and the game
still running. Prints each step, then PASS or every failure; exits 0 or 1.
"""
import argparse
import os
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import android  # noqa: E402

PACKAGE = android.PACKAGE


def sh(*args):
    return android.adb("shell", *args, check=False).stdout or ""


def run_file(name):
    data = android.run_as_cat(name)
    return data.decode("utf-8", "replace") if data else ""


def frame():
    """The newest frame in the state hash file, or -1."""
    for line in reversed(run_file("lifecycle.txt").splitlines()):
        w = line.split()
        if len(w) > 1 and w[0].isdigit() and w[1].startswith("all="):
            return int(w[0])
    return -1


def lit(out):
    """The share of the screen that isn't black (screencap's raw RGBA)."""
    p = subprocess.run([android.adb_path(), "exec-out", "screencap"], capture_output=True)
    b = p.stdout
    if p.returncode or len(b) < 16:
        return -1.0
    w, h, fmt = struct.unpack("<III", b[:12])
    # Android 9+ adds a colour space word to the header.
    head = 16 if len(b) >= 16 + w * h * 4 else 12
    px = b[head:head + w * h * 4]
    if out:
        with open(out, "wb") as f:
            f.write(b"P6 %d %d 255\n" % (w, h))
            f.write(b"".join(px[i:i + 3] for i in range(0, len(px), 4)))
    n = bright = 0
    step = 4 * 97  # every 97th pixel
    for i in range(0, len(px) - 3, step):
        n += 1
        if px[i] + px[i + 1] + px[i + 2] > 48:
            bright += 1
    return bright / n if n else -1.0


def wait_frames(since, need, secs):
    """Until the report is need frames past since; the frame reached."""
    t0 = time.time()
    f = frame()
    while f < since + need and time.time() - t0 < secs:
        time.sleep(1)
        f = frame()
    return f


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=os.path.join(android.ROOT, "build", "android-lifecycle"))
    ap.add_argument("--cycles", type=int, default=3)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    fails = []

    def check(ok, what):
        print(("ok   " if ok else "FAIL ") + what, flush=True)
        if not ok:
            fails.append(what)
        return ok

    android.adb("shell", "am", "force-stop", PACKAGE)
    for n in ("gdl.log", "lifecycle.txt"):
        android.adb("shell", "run-as", PACKAGE, "rm", "-f", "files/" + n, check=False)
    sh("input", "keyevent", "KEYCODE_WAKEUP")
    sh("wm", "dismiss-keyguard")
    env = "GDL_STATEHASH=lifecycle.txt;GDL_START_SCREEN=0;GDL_MOVIES=0"
    android.adb("shell", "am", "start", "-W", "-n", android.ACTIVITY, "--es", "env", "'%s'" % env)
    try:
        f = wait_frames(0, 150, 60)
        if not check(f >= 150, "the game is running (frame %d)" % f):
            return finish(a, fails)
        time.sleep(3)
        share = lit(os.path.join(a.out, "start.ppm"))
        if not check(share > 0.02, "the picture before leaving isn't black (%.0f%% lit)" % (share * 100)):
            return finish(a, fails)
        for c in range(1, a.cycles + 1):
            for how in ("home", "screen"):
                log = run_file("gdl.log")
                bg, fg = log.count("gdl: app in the background"), log.count("gdl: app in the foreground")
                if how == "home":
                    sh("input", "keyevent", "KEYCODE_HOME")
                    time.sleep(3)
                    # The launcher icon's intent, as a player taps it: DiscActivity
                    # brings the running game's task (GameActivity, its own
                    # task) back. monkey's launcher event didn't.
                    sh("am", "start", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.LAUNCHER",
                       "-n", PACKAGE + "/.DiscActivity")
                else:
                    sh("input", "keyevent", "KEYCODE_SLEEP")
                    time.sleep(3)
                    sh("input", "keyevent", "KEYCODE_WAKEUP")
                    sh("wm", "dismiss-keyguard")
                time.sleep(2)
                f0 = frame()
                f1 = wait_frames(f0, 60, 20)
                log = run_file("gdl.log")
                what = "cycle %d, %s:" % (c, "Home and back" if how == "home" else "screen off and on")
                check(log.count("gdl: app in the background") > bg and log.count("gdl: app in the foreground") > fg,
                      "%s the game went to the background and came back" % what)
                check(f1 >= f0 + 60, "%s frames go on (%d to %d)" % (what, f0, f1))
                share = lit(os.path.join(a.out, "cycle%d-%s.ppm" % (c, how)))
                check(share > 0.02, "%s the picture isn't black (%.0f%% lit)" % (what, share * 100))
        log = run_file("gdl.log")
        check("GL error" not in log and "GL context was lost" not in log, "no GL errors in gdl.log")
        check(android.running(), "the game is still running")
    finally:
        android.adb("shell", "am", "force-stop", PACKAGE, check=False)
    return finish(a, fails)


def finish(a, fails):
    with open(os.path.join(a.out, "gdl.log"), "w", encoding="utf-8") as f:
        f.write(run_file("gdl.log"))
    for f in fails:
        print("FAIL " + f)
    if not fails:
        print("PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
