#!/usr/bin/env python3
"""Back to the start screen after a netplay session on Android
(docs/android.md, "CI"; net_title.c): the app starts itself again in a new
process, as the PC's game starts a new gdl.exe.

    python3 tools/scripts/android_netplay_restart.py --exe build/mac/gdl [--address 10.0.2.2] [--out DIR]

On the attached emulator (ANDROID_SERIAL) with the debug APK installed and
the disc pushed (android.py). A headless host runs here (--exe, this
worktree's build: the same netplay build id as the APK) on GDL_NET_PORT;
the game on the emulator joins it through --address, the emulator's
alias for this machine (10.0.2.2, Android's emulator networking), is ready half a second after the host lets it in
without a press (GDL_NET_READY), plays and leaves at GDL_NET_LEAVE_AT. Then:

  - gdl.log says the game starts again, and a later "gdl: start screen"
    (the log goes on: GDL_RESTARTED);
  - the app runs in a new process (pidof), and goes on running;
  - its picture isn't black;
  - no crash in logcat (the hwui FORTIFY abort at exit included).

Prints each step, then PASS or every failure; exits 0 or 1.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

SCR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCR)
import android  # noqa: E402
from android_lifecycle import lit, run_file, sh  # noqa: E402

PACKAGE = android.PACKAGE
PORT = 47490


def pid():
    return (android.adb("shell", "pidof", PACKAGE, check=False).stdout or "").strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--exe", required=True, help="this worktree's game (the host)")
    ap.add_argument("--out", default=os.path.join(android.ROOT, "build", "android-netplay-restart"))
    ap.add_argument("--address", default="10.0.2.2", help="the emulator's address for this machine")
    ap.add_argument("--leave-at", type=int, default=600)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    disc = android.find_disc()
    if not disc:
        print("FAIL no extracted disc")
        return 1
    fails = []

    def check(ok, what):
        print(("ok   " if ok else "FAIL ") + what, flush=True)
        if not ok:
            fails.append(what)
        return ok

    user = tempfile.mkdtemp(prefix="gdl-nr-host-")
    env = dict(os.environ, GDL_HEADLESS="1", GDL_DISC_DIR=disc, GDL_USER_DIR=user, GDL_STUBS="continue",
               GDL_NET="host", GDL_NET_PLAYERS="2", GDL_NET_PORT=str(PORT), GDL_NET_BIND="127.0.0.1",
               GDL_FRAMES="100000", GDL_MOVIES="0")
    with open(os.path.join(a.out, "host.log"), "w") as hl:
        host = subprocess.Popen([os.path.abspath(a.exe)], env=env, stdout=hl, stderr=subprocess.STDOUT,
                                cwd=user)
    try:
        android.adb("shell", "am", "force-stop", PACKAGE)
        android.adb("shell", "run-as", PACKAGE, "rm", "-f", "files/gdl.log", check=False)
        android.adb("logcat", "-c", check=False)
        sh("input", "keyevent", "KEYCODE_WAKEUP")
        sh("wm", "dismiss-keyguard")
        join = "GDL_NET=join;GDL_NET_ADDRESS=%s:%d;GDL_NET_LEAVE_AT=%d;GDL_NET_READY=500;GDL_MOVIES=0" % (
            a.address, PORT, a.leave_at)
        android.adb("shell", "am", "start", "-W", "-n", android.ACTIVITY, "--es", "env", "'%s'" % join)
        time.sleep(2)
        first = pid()
        check(first != "", "the game started (process %s)" % first)
        t0, again, stale = time.time(), "", False
        while time.time() - t0 < 180:
            log = run_file("gdl.log")
            if "the game starts again" in log:
                again = log
                break
            # Builds with different ids never play: the joiner goes on alone
            # and never leaves, so say why now instead of after the wait.
            with open(os.path.join(a.out, "host.log"), errors="replace") as hl:
                stale = "has another build" in log or "not let in" in hl.read()
            if stale or host.poll() is not None:
                break
            time.sleep(1)
        if stale:
            check(False, "stale build id: the APK and the host (--exe) were built from different commits "
                  "(gdl.log, host.log)")
            return 1
        if not check(again != "", "the joiner left and the game starts again (gdl.log)"):
            return 1
        t0, now = time.time(), ""
        while time.time() - t0 < 60:
            now = pid()
            log = run_file("gdl.log")
            if now and now != first and log.rfind("gdl: start screen") > log.find("the game starts again"):
                break
            time.sleep(1)
        check(now != "" and now != first, "a new process (%s, was %s)" % (now, first))
        log = run_file("gdl.log")
        check(log.rfind("gdl: start screen") > log.find("the game starts again"),
              "the start screen after starting again, in the same gdl.log")
        time.sleep(5)
        share = lit(os.path.join(a.out, "start-screen.ppm"))
        check(share > 0.02, "the start screen's picture isn't black (%.0f%% lit)" % (share * 100))
        check(pid() == now, "the game is still running in it")
        cat = subprocess.run([android.adb_path(), "logcat", "-d"], capture_output=True).stdout
        text = cat.decode("utf-8", "replace")
        check("FORTIFY" not in text and "Fatal signal" not in text and "FATAL EXCEPTION" not in text,
              "no crash in logcat")
    finally:
        with open(os.path.join(a.out, "gdl.log"), "w") as f:
            f.write(run_file("gdl.log"))
        with open(os.path.join(a.out, "logcat.txt"), "wb") as f:
            f.write(subprocess.run([android.adb_path(), "logcat", "-d"], capture_output=True).stdout)
        android.adb("shell", "am", "force-stop", PACKAGE, check=False)
        host.kill()
        host.wait()
        shutil.rmtree(user, ignore_errors=True)
        for f in fails:
            print("FAIL " + f)
        if not fails:
            print("PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
