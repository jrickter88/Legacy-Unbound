#!/usr/bin/env python3
"""ci.py's android step on a headless emulator (docs/android.md, "CI"):
the debug APK (android.py build first) installed on its own emulator, then

  - leaving the game and coming back: Home and back, the screen off and on,
    several times (android_lifecycle.py; needs the disc);
  - the game's rules with damage on: gamecheck.py's fighting run, enemies
    attacking and hurting the player (about 2 minutes; needs the disc);
  - the same fight as the Mac's, frame for frame (fighthash.py against the
    file ci.py's state step left; needs the disc);
  - back to the start screen after a netplay session: the game joins a
    host on this machine (--host-exe, this worktree's game) through
    --emu-host (the emulator's alias for this machine), leaves, and the
    app starts itself again (android_netplay_restart.py; needs the disc);
  - the game's own online features through Android's HTTP
    (netcheck.py --android, against the mocks on this machine).

    python3 tools/scripts/android_ci.py [--avd gdl35] [--port 5584] [--gpu host] [--work DIR]
        [--host-exe build/ci-mac/gdl] [--emu-host 10.0.2.2]

The emulator is this script's own: the AVD (made from the
android-35 google_apis arm64-v8a image when it doesn't exist) started on
--port with no window, audio or saved snapshot, and every adb call pinned
to it (ANDROID_SERIAL), so a phone or handheld also attached to adb is
never touched. It is shut down at the end, pass or fail. Runs from several
worktrees take the AVD in turn (a lock beside it, ~/.android/avd/<avd>.gdl-ci.lock):
a second run waits instead of killing the first one's emulator. Prints each check,
then PASS or every failure; exits 0 or 1.
"""
import argparse
import fcntl
import os
import subprocess
import sys
import time

SCR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCR)
import android  # noqa: E402

IMAGE = "system-images;android-35;google_apis;arm64-v8a"


def tool(sdk, *names):
    for n in names:
        p = os.path.join(sdk, n)
        if os.path.isfile(p):
            return p
    return None


def make_avd(sdk, avd):
    p = subprocess.run([tool(sdk, "emulator/emulator"), "-list-avds"], capture_output=True, text=True)
    if avd in p.stdout.split():
        return None
    mgr = tool(sdk, "cmdline-tools/latest/bin/avdmanager", "cmdline-tools/bin/avdmanager", "tools/bin/avdmanager")
    if not mgr:
        return "no AVD %s and no avdmanager to make it (docs/android.md)" % avd
    if not os.path.isdir(os.path.join(sdk, *IMAGE.split(";"))):
        return "no AVD %s and no %s to make it from (sdkmanager '%s')" % (avd, IMAGE, IMAGE)
    p = subprocess.run([mgr, "create", "avd", "-n", avd, "-k", IMAGE, "-d", "pixel_6"], input="no\n",
                       capture_output=True, text=True)
    return None if p.returncode == 0 else "avdmanager create avd failed: %s" % p.stderr.strip()[-300:]


_lock = None


def lock(avd):
    """This run's hold on the AVD, until shut (or the process ends): an AVD
    runs one emulator at a time, and several worktrees' ci.py runs (and
    rc_check.py) share it. Waits for another run to finish with it rather
    than killing its emulator."""
    global _lock
    if _lock:
        return
    d = os.path.expanduser("~/.android/avd")
    os.makedirs(d, exist_ok=True)
    _lock = open(os.path.join(d, "%s.gdl-ci.lock" % avd), "w")
    try:
        fcntl.flock(_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        print("android: another run has the %s emulator; waiting for it" % avd, flush=True)
        t0 = time.time()
        fcntl.flock(_lock, fcntl.LOCK_EX)
        print("android: the emulator is free after %.0f s" % (time.time() - t0), flush=True)


def unlock():
    global _lock
    if _lock:
        fcntl.flock(_lock, fcntl.LOCK_UN)
        _lock.close()
        _lock = None


def boot(sdk, avd, port, gpu, log):
    """The emulator's process, booted; or an error string. Holds the AVD's
    lock (lock) from here to shut."""
    emu = tool(sdk, "emulator/emulator")
    if not emu:
        return "no emulator in the SDK (sdkmanager emulator)"
    lock(avd)
    serial = "emulator-%d" % port
    if serial in subprocess.run([android.adb_path(), "devices"], capture_output=True, text=True).stdout:
        android.adb("emu", "kill", check=False)  # one a crashed run left (we hold the lock)
        time.sleep(3)
    p = subprocess.Popen([emu, "-avd", avd, "-port", str(port), "-no-window", "-no-audio", "-no-snapshot-save",
                          "-no-boot-anim", "-gpu", gpu], stdout=log, stderr=subprocess.STDOUT)
    t0 = time.time()
    while time.time() - t0 < 240:
        if p.poll() is not None:
            return "the emulator stopped while booting (exit %d)" % p.returncode
        r = subprocess.run([android.adb_path(), "shell", "getprop", "sys.boot_completed"], capture_output=True,
                           text=True)
        if r.stdout.strip() == "1":
            print("android: %s booted in %.0f s" % (serial, time.time() - t0), flush=True)
            return p
        time.sleep(2)
    return p, "the emulator didn't boot in 240 s"


def shut(p):
    android.adb("emu", "kill", check=False)
    try:
        p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
    unlock()


def step(name, cmd, fails):
    t0 = time.time()
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print("\n".join("  " + l for l in r.stdout.rstrip().splitlines()), flush=True)  # FAIL is the summary's alone
    print("android: %s %s (%.0f s)" % (name, "passed" if r.returncode == 0 else "FAILED", time.time() - t0),
          flush=True)
    if r.returncode:
        bad = [l[5:] for l in r.stdout.splitlines() if l.startswith("FAIL ")]
        fails.append("%s: %s" % (name, "; ".join(dict.fromkeys(bad)) if bad else "exit %d" % r.returncode))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--avd", default="gdl35")
    ap.add_argument("--port", type=int, default=5584, help="the emulator's console port (an even number)")
    ap.add_argument("--gpu", default="host", help="host (Metal on a Mac) or swiftshader_indirect")
    ap.add_argument("--work", default=os.path.join(android.ROOT, "build", "android-ci"))
    ap.add_argument("--host-exe", help="this worktree's game, the netplay host (else that check is skipped)")
    ap.add_argument("--emu-host", default="10.0.2.2", help="the emulator's address for this machine (its alias)")
    a = ap.parse_args()
    os.makedirs(a.work, exist_ok=True)
    if not os.path.exists(android.APK):
        print("FAIL no debug APK (android.py build)")
        return 1
    sdk = android.find_sdk()
    os.environ["ANDROID_SERIAL"] = "emulator-%d" % a.port  # every adb call below, and the scripts'
    why = make_avd(sdk, a.avd)
    if why:
        print("FAIL " + why)
        return 1
    fails = []
    with open(os.path.join(a.work, "emulator.log"), "w") as log:
        p = boot(sdk, a.avd, a.port, a.gpu, log)
    if isinstance(p, str):
        print("FAIL " + p)
        return 1
    if isinstance(p, tuple):
        shut(p[0])
        print("FAIL " + p[1])
        return 1
    try:
        py = sys.executable
        # A fresh install: an app of another signer (rc_check.py's release
        # APKs on the same AVD) would refuse install -r.
        android.adb("uninstall", android.PACKAGE, check=False)
        r = subprocess.run([py, os.path.join(SCR, "android.py"), "install"], capture_output=True, text=True)
        if r.returncode:
            fails.append("install: " + (r.stderr or r.stdout).strip()[-300:])
            return 1
        step("net check", [py, os.path.join(SCR, "netcheck.py"), "--android", "--work",
                           os.path.join(a.work, "netcheck")], fails)
        if android.find_disc():
            r = subprocess.run([py, os.path.join(SCR, "android.py"), "push-disc"], capture_output=True, text=True)
            if r.returncode:
                fails.append("push-disc: " + (r.stderr or r.stdout).strip()[-300:])
            else:
                step("leaving and coming back", [py, os.path.join(SCR, "android_lifecycle.py"), "--out",
                                                 os.path.join(a.work, "lifecycle")], fails)
                step("the game's rules", [py, os.path.join(SCR, "gamecheck.py"), "--android", "--only", "fight",
                                          "--work", os.path.join(a.work, "gamecheck")], fails)
                # The same fight as the Mac's, frame for frame (ci.py's state
                # step leaves its file; docs/statehash.md "The same fight
                # everywhere").
                mac = os.path.join(android.ROOT, "build", "ci-state", "fighthash", "statehash.txt")
                step("the same fight as the Mac's", [py, os.path.join(SCR, "fighthash.py"), "--android", "--work",
                                                     os.path.join(a.work, "fighthash")] +
                     (["--against", mac] if os.path.exists(mac) else []), fails)
                if a.host_exe and os.path.isfile(a.host_exe):
                    step("back to the start screen after netplay",
                         [py, os.path.join(SCR, "android_netplay_restart.py"), "--exe", a.host_exe, "--address",
                          a.emu_host, "--out", os.path.join(a.work, "netplay-restart")], fails)
                else:
                    print("android: no host game (--host-exe); netplay's start again not checked", flush=True)
        else:
            print("android: no extracted disc; leaving and coming back not checked", flush=True)
    finally:
        shut(p)
        print("android: emulator shut down", flush=True)
        for f in fails:
            print("FAIL " + f)
        if not fails:
            print("PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
