#!/usr/bin/env python3
"""Build, install and run the Android APK (docs/android.md).

    python3 tools/scripts/android.py build [--python <python with capstone>] [--release --version 1.2.3]
    python3 tools/scripts/android.py install
    python3 tools/scripts/android.py push-disc [--disc <extracted disc folder>]
    python3 tools/scripts/android.py run --out <folder> [--env NAME=value ...] [--push FILE ...]
                                         [--timeout SECS] [--keep-going]
    python3 tools/scripts/android.py screenshot --out <file.png>

build: finds the Android SDK (ANDROID_HOME, ANDROID_SDK_ROOT, the usual
folders) and its newest NDK, writes android/local.properties, and runs
Gradle's assembleDebug in android/: `gradle` from PATH, else the pinned
GRADLE_VERSION downloaded once into build/gradle (its SHA-256 checked
against services.gradle.org's). CMake is the host's (cmake.dir), so the
SDK's own CMake isn't needed. The APK is
android/app/build/outputs/apk/debug/app-debug.apk, debug-signed.

install, push-disc, run and screenshot use adb on the one device or
emulator attached (ANDROID_SERIAL picks one of several).

push-disc copies the extracted disc (GDL_DISC_DIR, else assets/disc here
or in the main checkout, as ci.py finds it) to the app's external files
folder, Android/data/<package>/files/disc, where the game looks first.
Nothing is copied anywhere else, and nothing of it is written in the tree.

run starts the game with the given settings (the intent's "env" extra,
GameActivity), waits for its process to end (GDL_FRAMES ends it; --timeout
stops it), and copies the run files from the app's files folder into
--out: gdl.log, exit-state.txt, and any file a setting names by a bare
name (GDL_STATEHASH=statehash.txt). --push FILE first copies a file (a pad
script) to the external files folder; a setting refers to it as
$EXT/<name>.
"""

import argparse
import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PROJECT = os.path.join(ROOT, "android")
PACKAGE = "org.legacyunbound.game"
ACTIVITY = PACKAGE + "/.GameActivity"
EXT = "/storage/emulated/0/Android/data/%s/files" % PACKAGE
APK = os.path.join(PROJECT, "app", "build", "outputs", "apk", "debug", "app-debug.apk")
RELEASE_APK = os.path.join(PROJECT, "app", "build", "outputs", "apk", "release", "app-release.apk")
GRADLE_VERSION = "8.10.2"
GRADLE_URL = "https://services.gradle.org/distributions/gradle-%s-bin.zip" % GRADLE_VERSION
RUN_FILES = ("gdl.log", "exit-state.txt", "missing.txt", "fatal.txt")


def fail(msg):
    print("android: " + msg, file=sys.stderr)
    sys.exit(1)


def find_sdk():
    cands = [os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT"),
             os.path.expanduser("~/Library/Android/sdk"), os.path.expanduser("~/Android/Sdk"),
             "/opt/homebrew/share/android-commandlinetools", "/usr/local/share/android-commandlinetools"]
    for d in cands:
        if d and os.path.isdir(os.path.join(d, "platform-tools")):
            return d
    fail("no Android SDK with platform-tools (set ANDROID_HOME; docs/android.md)")


def find_ndk(sdk):
    d = os.path.join(sdk, "ndk")
    vers = sorted((v for v in os.listdir(d) if re.match(r"^\d+\.\d+\.\d+$", v)),
                  key=lambda v: tuple(int(x) for x in v.split("."))) if os.path.isdir(d) else []
    if not vers:
        fail("no NDK in %s (sdkmanager 'ndk;27.2.12479018'; docs/android.md)" % d)
    if int(vers[-1].split(".")[0]) < 27:
        fail("NDK %s is older than r27" % vers[-1])
    return vers[-1]


def adb_path():
    return os.path.join(find_sdk(), "platform-tools", "adb")


def adb(*args, capture=True, check=True):
    p = subprocess.run([adb_path()] + list(args), capture_output=capture, text=capture)
    if check and p.returncode:
        fail("adb %s failed: %s" % (" ".join(args), (p.stderr or "").strip() if capture else p.returncode))
    return p


def gradle():
    g = shutil.which("gradle")
    if g:
        return g
    top = os.path.join(ROOT, "build", "gradle")
    exe = os.path.join(top, "gradle-%s" % GRADLE_VERSION, "bin", "gradle")
    if os.path.exists(exe):
        return exe
    os.makedirs(top, exist_ok=True)
    z = os.path.join(top, "gradle-%s-bin.zip" % GRADLE_VERSION)
    print("android: downloading Gradle %s" % GRADLE_VERSION)
    with urllib.request.urlopen(GRADLE_URL + ".sha256") as r:
        want = r.read().decode().strip().split()[0]
    with urllib.request.urlopen(GRADLE_URL) as r, open(z, "wb") as f:
        shutil.copyfileobj(r, f)
    with open(z, "rb") as f:
        got = hashlib.sha256(f.read()).hexdigest()
    if got != want:
        os.remove(z)
        fail("Gradle's SHA-256 doesn't match (%s, want %s)" % (got, want))
    with zipfile.ZipFile(z) as zf:
        zf.extractall(top)
    os.remove(z)
    os.chmod(exe, 0o755)
    return exe


def cmd_build(a):
    sdk = find_sdk()
    ndk = find_ndk(sdk)
    cmake = shutil.which("cmake")
    if not cmake or not shutil.which("ninja"):
        fail("cmake and ninja must be on PATH")
    ver = re.search(r"cmake version (\S+)", subprocess.run([cmake, "--version"], capture_output=True,
                                                           text=True).stdout)
    with open(os.path.join(PROJECT, "local.properties"), "w") as f:
        f.write("sdk.dir=%s\ncmake.dir=%s\n" % (sdk, os.path.dirname(os.path.dirname(os.path.realpath(cmake)))))
    python = a.python or sys.executable
    if a.release and not (os.environ.get("GDL_ANDROID_KEYSTORE") and
                          os.environ.get("GDL_ANDROID_KEYSTORE_PASSWORD_FILE")):
        fail("--release needs GDL_ANDROID_KEYSTORE and GDL_ANDROID_KEYSTORE_PASSWORD_FILE (docs/android.md)")
    cmd = [gradle(), "-p", PROJECT, "assembleRelease" if a.release else "assembleDebug",
           "-Pgdl.python=" + python, "-Pgdl.ndkVersion=" + ndk,
           "-Pgdl.cmakeVersion=" + (ver.group(1) if ver else "3.22.1+"), "-Pgdl.version=" + a.version,
           "-Pgdl.netBuild=" + (a.net_build or "")]
    env = dict(os.environ, ANDROID_HOME=sdk)
    if not env.get("JAVA_HOME"):
        jh = subprocess.run(["/usr/libexec/java_home", "-v", "17+"], capture_output=True, text=True)
        if jh.returncode == 0:
            env["JAVA_HOME"] = jh.stdout.strip()
    # Gradle's CMake build runs gen_game.py in the same Ninja build as the
    # compile, and Ninja decides what is stale before it starts: a unit the
    # generator rewrote (a patches.txt change) kept its old object until
    # the next build. So the generated sources come first, in a build of
    # their own, in each CMake build folder Gradle already has (a fresh
    # one is all new anyway), and after Gradle nothing may be stale.
    cxx = sorted(glob.glob(os.path.join(PROJECT, "app", ".cxx", "*", "*", "arm64-v8a", "build.ninja")))
    for nf in cxx:
        if subprocess.run([cmake, "--build", os.path.dirname(nf), "--target", "gdl_gen"], env=env).returncode:
            fail("the generated sources failed in %s" % os.path.dirname(nf))
    print("$ " + " ".join(cmd))
    rc = subprocess.run(cmd, env=env).returncode
    if rc:
        fail("gradle failed (%d)" % rc)
    # The folder this build used (Gradle keeps one per configuration): the
    # one its Ninja wrote last.
    logs = glob.glob(os.path.join(PROJECT, "app", ".cxx", "*", "*", "arm64-v8a", ".ninja_log"))
    if logs:
        d = os.path.dirname(max(logs, key=os.path.getmtime))
        # The targets Gradle builds (app/build.gradle's cmake targets).
        n = subprocess.run(["ninja", "-C", d, "-n", "gdl", "SDL2"], capture_output=True, text=True).stdout
        left = [l for l in n.splitlines() if re.search(r"\] Building", l) and "datarun_table" not in l]
        if left:
            fail("the build left %d stale objects in %s (e.g. %s)" % (len(left), d, left[0].split("] ", 1)[-1]))
    apk = RELEASE_APK if a.release else APK
    if a.release:
        # Signed with the release key, or not at all: never the debug key.
        bt = os.path.join(sdk, "build-tools")
        apksigner = os.path.join(bt, sorted(os.listdir(bt))[-1], "apksigner") if os.path.isdir(bt) else None
        p = subprocess.run([apksigner, "verify", "--print-certs", apk], capture_output=True, text=True,
                           env=env) if apksigner else None
        if not p or p.returncode or "CN=Legacy Unbound" not in p.stdout:
            fail("the release APK isn't signed with the release key")
    print("android: %s (%d bytes)" % (os.path.relpath(apk, ROOT), os.path.getsize(apk)))


def cmd_install(a):
    if not os.path.exists(APK):
        fail("no APK; run build first")
    adb("install", "-r", APK, capture=False)


def find_disc():
    cands = [os.environ.get("GDL_DISC_DIR"), os.path.join(ROOT, "assets", "disc")]
    p = subprocess.run(["git", "-C", ROOT, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                       capture_output=True, text=True)
    if p.returncode == 0 and p.stdout.strip():
        cands.append(os.path.join(os.path.dirname(p.stdout.strip()), "assets", "disc"))
    for d in cands:
        if d and any(os.path.isfile(os.path.join(d, n)) for n in ("default.xbe", "Default.xbe")):
            return d
    return None


def cmd_push_disc(a):
    disc = a.disc or find_disc()
    if not disc:
        fail("no extracted disc (--disc, GDL_DISC_DIR or assets/disc)")
    adb("shell", "mkdir", "-p", EXT)
    adb("shell", "rm", "-rf", EXT + "/disc")
    # adb push of a folder copies it as <dest>/<its name>; the disc folder
    # may have any name, so its contents go into disc/.
    adb("shell", "mkdir", "-p", EXT + "/disc")
    for n in sorted(os.listdir(disc)):
        adb("push", os.path.join(disc, n), EXT + "/disc/", capture=False)
    # Pushed files belong to the shell user (mode 2770 folders), which the
    # app can't read; readable by all, inside the app's own folder.
    adb("shell", "chmod", "-R", "a+rX", EXT + "/disc")
    print("android: disc in %s/disc" % EXT)


def running():
    p = adb("shell", "pidof", PACKAGE, check=False)
    return p.returncode == 0 and p.stdout.strip() != ""


def run_as_cat(name):
    p = subprocess.run([adb_path(), "exec-out", "run-as", PACKAGE, "cat", "files/" + name],
                       capture_output=True)
    return p.stdout if p.returncode == 0 and not p.stdout.startswith(b"cat: ") else None


def cmd_run(a):
    os.makedirs(a.out, exist_ok=True)
    adb("shell", "am", "force-stop", PACKAGE)
    for f in a.push or []:
        adb("push", f, EXT + "/", capture=False)
    env = [e.replace("$EXT", EXT) for e in (a.env or [])]
    names = set(RUN_FILES)
    for e in env:
        v = e.split("=", 1)[1] if "=" in e else ""
        if v and "/" not in v and re.match(r"^[\w.-]+\.(txt|log|dump|ppm)$", v):
            names.add(v)
    for n in sorted(names):
        adb("shell", "run-as", PACKAGE, "rm", "-f", "files/" + n, check=False)
    adb("logcat", "-c", check=False)
    # adb shell hands its words to the device's shell: one quoted word.
    adb("shell", "am", "start", "-W", "-n", ACTIVITY, "--es", "env",
        "'" + ";".join(env).replace("'", "'\\''") + "'", capture=False)
    t0 = time.time()
    time.sleep(2)
    while running():
        if time.time() - t0 > a.timeout:
            print("android: still running after %d s; stopping it" % a.timeout)
            adb("shell", "am", "force-stop", PACKAGE)
            break
        time.sleep(1)
    print("android: the game ran %.0f s" % (time.time() - t0))
    for n in sorted(names):
        data = run_as_cat(n)
        if data is not None:
            with open(os.path.join(a.out, n), "wb") as f:
                f.write(data)
            print("android: %s (%d bytes)" % (os.path.join(a.out, n), len(data)))
    with open(os.path.join(a.out, "logcat.txt"), "wb") as f:
        f.write(subprocess.run([adb_path(), "logcat", "-d"], capture_output=True).stdout)


def cmd_screenshot(a):
    p = subprocess.run([adb_path(), "exec-out", "screencap", "-p"], capture_output=True)
    if p.returncode or not p.stdout.startswith(b"\x89PNG"):
        fail("screencap failed")
    with open(a.out, "wb") as f:
        f.write(p.stdout)
    print("android: %s" % a.out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("--python", help="the Python CMake runs the generators with (needs capstone)")
    b.add_argument("--release", action="store_true",
                   help="the players' APK, signed with the release key (GDL_ANDROID_KEYSTORE)")
    b.add_argument("--version", default="dev", help="the release's version (dotted integers), else dev")
    b.add_argument("--net-build", help="the netplay build id <port rev>/<decomp rev> (GDL_NET_BUILD), for a release "
                   "that plays with an earlier one; default: from git")
    sub.add_parser("install")
    d = sub.add_parser("push-disc")
    d.add_argument("--disc")
    r = sub.add_parser("run")
    r.add_argument("--out", required=True)
    r.add_argument("--env", action="append", help="NAME=value; $EXT is the app's external files folder")
    r.add_argument("--push", action="append", help="a file to copy to the external files folder first")
    r.add_argument("--timeout", type=int, default=600)
    s = sub.add_parser("screenshot")
    s.add_argument("--out", required=True)
    a = ap.parse_args()
    {"build": cmd_build, "install": cmd_install, "push-disc": cmd_push_disc, "run": cmd_run,
     "screenshot": cmd_screenshot}[a.cmd](a)


if __name__ == "__main__":
    main()
