#!/usr/bin/env python3
"""The release-candidate gate (docs/release.md, "6. The release-candidate
gate"): checks the staged release files themselves, the ones
`tools/release.py --publish` would upload, on each machine, and posts the
result as a commit status that --publish requires.

    python3 tools/rc_check.py --staged build/release/X --version X [--disc DIR]
                              [--previous vA.B.C] [--commit SHA] [--post]
    python3 tools/rc_check.py --self-test

--staged is release.py's staging folder (on the Mac, a copy of the PC's).
Checks, on either machine unless named:

  a. the asset set: SHA256SUMS lists every staged file and each matches;
     only release.py's allow-listed names; every name an updater fetches
     (read from the updaters' sources: the PC launcher's Windows zip, the
     Switch's gdl.nro, the Mac zip, the Linux tarball, Android's APK) is
     there, so a rename can't break updates; and none the previous release
     had is missing (players on that platform would get no update);
  b. versions: each game binary in each asset (gdl.exe, gdl-launcher.exe,
     gdl.nro, the Mac app's and the Linux folder's gdl and gdl-launcher,
     the APK's libmain.so) carries GDL_VERSION=X, not dev; every game
     binary has the same net id (<port rev>/<decomp rev>). Against the
     previous release's net id: the same id while what the consoles must
     agree on (SIM, below: the simulation, netplay's protocol, the
     character records) changed since the previous release's tag fails
     (the versions would play together and could desync; --net-id-reviewed
     makes it a warning once the owner has decided); a new id when none of
     it changed is a warning (they could have played together:
     docs/release.md, "Playing with the last release"). Other shared files
     that changed are listed;
  c. a clean first run of this machine's asset (the Mac: the app from the
     Mac zip; the PC: gdl.exe from the Windows zip), unpacked into an empty
     folder with an empty user folder: with --disc, a headless run into A1
     that reports version X and stops at its frame limit, and the fighting
     run of tools/scripts/gamecheck.py when that is there; netcheck.py
     against the mock service as version X (the version the live service
     will see); and with no disc, and with a disc folder holding only
     VIDEO_TS, the game stops with exit 71 and says why in its log, never
     silently (v0.9.0's Mac);
  e. the Mac: the APK's signer matches the previous release's
     (apksigner), or players' installs over it fail.
  d. the update: the previous release's own launcher (the Mac app's, or
     the Windows zip's) updates itself to the RC through its updater
     against a mock feed serving the staged files, with a user folder
     holding a save and settings: the game in place is version X, the
     planted files are untouched, the new launcher clears the old app,
     and with --disc the new game starts. On the Mac, Android too, on an
     emulator of its own: the previous release's APK installed and
     started, a save planted (adb root), then the staged APK installed
     over it as Android's installer does after the in-app download: a
     higher versionCode, the data and save kept, version X starts. Skipped
     with a WARN when the staged APK isn't signed like the previous
     release's (a local test build). The in-app download and prompts
     aren't driven: a release APK reads its feed URL from its private
     gdl.ini and fetches over HTTPS only;
  f. online: the RC hosts a LAN game here and the previous release
     joins (netrun.py --join-exe; needs --disc): with the same net id
     their state hashes match; with another, the old one is refused by
     name ("another build"), as b says it should be;
  g. the live report service (the clients' default, gdl_report.h) takes
     this release's platforms and version (GET /v1/info). Until that
     route is deployed there, a loud WARN says what to check by hand.

The previous release (default: trailerparktycoon/Legacy-Unbound's latest,
from the public API, read-only) is downloaded into build/rc-check/<tag>.

--post sets this machine's status on --commit (default HEAD; the release
commit, on GitHub): "rc-check" from the PC, "rc-check-mac" from the Mac,
success or failure, with the SHA256SUMS digest in its description. Prints
each check, then PASS or every failure, and exits 0 or 1.
"""
import argparse
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import ci_status  # noqa: E402
import release  # noqa: E402

PUBLIC = "trailerparktycoon/Legacy-Unbound"
NOWINDOW = {"creationflags": 0x08000000} if os.name == "nt" else {}
NET_ID = re.compile(rb"(?<![0-9a-f])([0-9a-f]{10}/[0-9a-f]{10})(?![0-9a-f])")
# What a session's consoles must agree on, so a release may keep the
# previous release's net id only when none of it changed (docs/release.md,
# "Playing with the last release"; docs/netplay.md):
#   - the simulation: the decomp's code (its pin; only its src/, include/
#     and config/ count) and the port's game code over it in src/game (the
#     C, patches.txt, data_overrides.txt), rollback and the state hash
#     included;
#   - netplay's protocol: net.c, net_wire, net_sim, net_chat (quick chat
#     goes over the wire) and include/gdl_net*.h;
#   - the saves that cross the network: a character goes over only as a
#     record (savestore.c, charrec.c, gdl_charrec.h). The game's own save
#     files on the disk (save.c) and cross-save's bundles (savebundle.c)
#     never do.
# A change that only touches comments (or blank lines) doesn't count.
SIM = ("decomp", "src/game/", "src/platform/xdk/xapi/net.c", "src/platform/xdk/xapi/net_wire",
       "src/platform/xdk/xapi/net_sim", "src/platform/xdk/xapi/net_chat", "include/gdl_net",
       "src/platform/xdk/xapi/savestore", "src/platform/xdk/xapi/charrec.c", "include/gdl_charrec.h")
# In src/game but not the simulation: the start screen's pages, the crash
# reports, the debug and test reports, the build lists, and entry.c, the
# port's start and per-frame debug hooks (rollback, the state hash and
# netstate it calls are counted in their own files).
NOT_SIM = ("src/game/net_screen.c", "src/game/net_title.c", "src/game/gfx_menu.c", "src/game/buttons_menu.c",
           "src/game/menu_fit.c", "src/game/menu_fit.h",
           "src/game/ui_shots.c", "src/game/netcheck.c", "src/game/gamecheck.c", "src/game/fatal_log.c",
           "src/game/fatal_version.c", "src/game/win_crash.c", "src/game/mac_crash.c", "src/game/linux_crash.c",
           "src/game/android_crash.c", "src/game/stub_log.c", "src/game/player_watch.c", "src/game/tests/",
           "src/game/CMakeLists.txt", "src/game/entry.c")
DECOMP_CODE = ("src/", "include/", "config/")


def host():
    return "pc" if os.name == "nt" else "mac" if sys.platform == "darwin" else None


def context():
    return "rc-check" if host() == "pc" else "rc-check-mac"


def sha256(path):
    return release.sha256(path)


# ---- a. the asset set ----

def updater_names(root=ROOT):
    """{asset name: the updater that fetches it}, from their sources."""
    def define(rel, name):
        with open(os.path.join(root, rel), encoding="utf-8") as f:
            m = re.search(r'#define\s+%s\s+"([^"]+)"' % name, f.read())
        if not m:
            raise SystemExit("rc_check: %s defines no %s" % (rel, name))
        return m.group(1)
    out = {define("launcher/lc_update.h", "LC_WIN_ASSET"): "the PC launcher",
           define("launcher/lc_update.h", "LC_MAC_ASSET"): "the Mac launcher",
           define("include/gdl_update.h", "GDL_UPDATE_LINUX_ASSET"): "the Linux start screen"}
    with open(os.path.join(root, "src", "game", "net_screen.c"), encoding="utf-8") as f:
        nx = re.findall(r'#define\s+UPD_ASSET\s+"([^"]+)"', f.read())
    if not nx:
        raise SystemExit("rc_check: src/game/net_screen.c names no Switch asset (UPD_ASSET)")
    out[nx[0]] = "the Switch's start screen"
    java = os.path.join(root, "android", "app", "src", "main", "java", "org", "legacyunbound", "game",
                        "UpdateCheck.java")
    if os.path.exists(java):  # the public tree has no android/
        with open(java, encoding="utf-8") as f:
            m = re.search(r'ASSET\s*=\s*"([^"]+)"', f.read())
        if m:
            out[m.group(1)] = "Android's in-app updater"
    return out


def check_assets(staged, prev_names, fails, notes):
    names = sorted(n for n in os.listdir(staged))
    try:
        with open(os.path.join(staged, "SHA256SUMS"), encoding="ascii") as f:
            lines = [l.split() for l in f.read().splitlines() if l.strip()]
    except (OSError, UnicodeDecodeError):
        fails.append("a: no readable SHA256SUMS in %s" % staged)
        return
    sums = {}
    for l in lines:
        if len(l) != 2 or not re.fullmatch(r"[0-9a-f]{64}", l[0]):
            fails.append("a: SHA256SUMS has a malformed line: %s" % " ".join(l))
            continue
        sums[l[1]] = l[0]
    files = [n for n in names if n != "SHA256SUMS"]
    for n in files:
        if n not in sums:
            fails.append("a: %s isn't in SHA256SUMS" % n)
        elif sha256(os.path.join(staged, n)) != sums[n]:
            fails.append("a: %s doesn't match SHA256SUMS" % n)
    for n in sums:
        if n not in files:
            fails.append("a: SHA256SUMS lists %s, which isn't staged" % n)
    for n in names:
        if n not in release.ALLOWED or os.path.isdir(os.path.join(staged, n)):
            fails.append("a: %s is off release.py's allow-list" % n)
    upd = updater_names()
    for n, who in sorted(upd.items(), key=lambda x: x[1]):
        if n in files:
            notes.append("a: %s (%s) staged" % (n, who))
        elif prev_names is not None and n in prev_names:
            fails.append("a: %s isn't staged, but the previous release had it: %s would find no update"
                         % (n, who))
        else:
            notes.append("a: %s (%s) not in this release" % (n, who))


# ---- b. versions and the net id ----

def members(staged):
    """[(label, bytes)] of every game binary in the staged assets."""
    out = []
    p = lambda n: os.path.join(staged, n)
    if os.path.exists(p(release.WIN_ZIP)):
        with zipfile.ZipFile(p(release.WIN_ZIP)) as z:
            for i in z.namelist():
                if os.path.basename(i) in ("gdl.exe", "gdl-launcher.exe"):
                    out.append(("windows " + os.path.basename(i), z.read(i)))
    if os.path.exists(p("gdl.nro")):
        with open(p("gdl.nro"), "rb") as f:
            out.append(("switch gdl.nro", f.read()))
    if os.path.exists(p(release.MAC_ZIP)):
        with zipfile.ZipFile(p(release.MAC_ZIP)) as z:
            for i in z.namelist():
                if re.search(r"\.app/Contents/MacOS/(gdl|gdl-launcher)$", i):
                    out.append(("mac " + os.path.basename(i), z.read(i)))
    if os.path.exists(p(release.LINUX_ASSET)):
        with tarfile.open(p(release.LINUX_ASSET), "r:gz") as t:
            for m in t.getmembers():
                if m.isfile() and os.path.basename(m.name) in ("gdl", "gdl-launcher") and m.name.count("/") == 1:
                    out.append(("linux " + os.path.basename(m.name), t.extractfile(m).read()))
    if os.path.exists(p(release.ANDROID_APK)):
        with zipfile.ZipFile(p(release.ANDROID_APK)) as z:
            out.append(("android libmain.so", z.read("lib/arm64-v8a/libmain.so")))
    return out


def net_ids(data):
    return sorted(set(m.decode() for m in NET_ID.findall(data)))


def game(label):
    return "launcher" not in label


def git(*args, root=ROOT):
    p = subprocess.run(["git", "-C", root] + list(args), capture_output=True, text=True, errors="replace")
    return p.stdout if p.returncode == 0 else None


def comment_only(path, since, commit, root=ROOT):
    """Whether every changed line of path is a comment or blank."""
    d = git("diff", "-U0", "%s..%s" % (since, commit), "--", path, root=root)
    if d is None:
        return False
    hashes = path.endswith(".txt")
    for line in d.splitlines():
        if line.startswith(("+++", "---")) or not line.startswith(("+", "-")):
            continue
        t = line[1:].strip()
        if t and not t.startswith(("//", "/*", "*", "*/")) and not (hashes and t.startswith("#")):
            return False
    return True


def decomp_code_changed(since, commit, root=ROOT):
    """The decomp's code files that changed between the two pins, or None
    when the submodule can't say (then it counts as changed)."""
    pins = []
    for c in (since, commit):
        out = git("ls-tree", c, "decomp", root=root)
        if not out:
            return None
        pins.append(out.split()[2])
    if pins[0] == pins[1]:
        return []
    out = git("diff", "--name-only", pins[0], pins[1], root=os.path.join(root, "decomp"))
    if out is None:
        return None
    return [f for f in out.split() if f.startswith(DECOMP_CODE)]


def sim_changes(since, commit, root=ROOT):
    """(the files the consoles must agree on that changed since..commit,
    the shared files that changed without counting: comments only, or
    outside the list), or None when git can't say."""
    out = git("diff", "--name-only", "%s..%s" % (since, commit), root=root)
    if out is None:
        return None
    counted, other = [], []
    for f in out.split():
        if not f.startswith(("src/", "include/", "decomp")):
            continue
        if f == "decomp":
            code = decomp_code_changed(since, commit, root)
            if code is None or code:
                counted.append("decomp" + (" (%s)" % ", ".join(code[:4]) if code else " (the pin)"))
            else:
                other.append("decomp (no code)")
        elif f.startswith(SIM) and not f.startswith(NOT_SIM):
            (other if comment_only(f, since, commit, root) else counted).append(
                f + (" (comments)" if comment_only(f, since, commit, root) else ""))
        else:
            other.append(f)
    return counted, other


def check_versions(staged, version, prev_id, commit, fails, notes, warns, prev_tag=None, reviewed=False):
    ids = {}
    for label, data in members(staged):
        if b"GDL_VERSION=" + version.encode() + b"\0" not in data:
            got = re.search(rb"GDL_VERSION=([^\0]{1,20})\0", data)
            fails.append("b: %s isn't version %s (it says %s)" % (label, version,
                                                                    got.group(1).decode("ascii", "replace") if got
                                                                    else "nothing"))
        if game(label):
            got = net_ids(data)
            if len(got) != 1:
                fails.append("b: %s has %s net ids (%s)" % (label, len(got), ", ".join(got) or "none"))
            else:
                ids[label] = got[0]
    if not ids:
        fails.append("b: no game binary in %s" % staged)
        return None
    distinct = sorted(set(ids.values()))
    if len(distinct) != 1:
        fails.append("b: the platforms' net ids differ, so they couldn't play together: %s"
                     % ", ".join("%s %s" % kv for kv in sorted(ids.items())))
        return None
    nid = distinct[0]
    notes.append("b: every game binary is version %s, net id %s" % (version, nid))
    if not prev_id:
        warns.append("b: no previous net id to compare with")
        return nid
    # Since the previous release, if its tag is here (it was judged with
    # that id already), else since the commit the id names.
    base = prev_tag if prev_tag and git("rev-parse", "--verify", "-q", prev_tag + "^{commit}") else \
        prev_id.split("/")[0]
    got = sim_changes(base, commit)
    if got is None:
        warns.append("b: git can't compare %s with %s (fetch the tags); net id not checked" % (base, commit[:10]))
        return nid
    changed, other = got
    if other:
        notes.append("b: shared files changed since %s that the consoles needn't agree on: %s"
                     % (base, ", ".join(other[:12]) + (" ..." if len(other) > 12 else "")))
    if nid == prev_id and changed:
        msg = ("b: net id %s is the previous release's, but what the consoles must agree on changed since %s: %s. "
               "The versions would play together and could desync; build without -DGDL_NET_BUILD"
               % (nid, base, ", ".join(changed[:8]) + (" ..." if len(changed) > 8 else "")))
        if reviewed:
            warns.append(msg + " (--net-id-reviewed: the owner kept it)")
        else:
            fails.append(msg + ", or --net-id-reviewed when the owner has decided")
    elif nid == prev_id:
        notes.append("b: the previous release's net id (%s), and nothing the consoles must agree on changed since "
                     "%s: the two versions play together" % (nid, base))
    elif not changed:
        warns.append("b: net id %s is new (the previous release's is %s), but nothing the consoles must agree on "
                     "changed since %s: -DGDL_NET_BUILD=%s would let the two versions play together"
                     % (nid, prev_id, base, prev_id))
    else:
        notes.append("b: new net id %s (previous %s): the versions refuse each other cleanly" % (nid, prev_id))
    return nid


# ---- the previous release ----

def fetch_json(url):
    req = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json",
                                               "User-Agent": "gdl-port-rc-check"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def previous(tag, want, cache):
    """(tag, [asset names], {name: local path}) of the previous release,
    downloading the wanted assets once."""
    url = "https://api.github.com/repos/%s/releases/%s" % (PUBLIC, "tags/" + tag if tag else "latest")
    rel = fetch_json(url)
    tag = rel["tag_name"]
    d = os.path.join(cache, tag)
    os.makedirs(d, exist_ok=True)
    got = {}
    for a in rel.get("assets", []):
        if a["name"] not in want:
            continue
        path = os.path.join(d, a["name"])
        if not os.path.exists(path) or os.path.getsize(path) != a["size"]:
            req = urllib.request.Request(a["browser_download_url"], headers={"User-Agent": "gdl-port-rc-check"})
            with urllib.request.urlopen(req, timeout=300) as r, open(path + ".part", "wb") as f:
                shutil.copyfileobj(r, f)
            os.replace(path + ".part", path)
        got[a["name"]] = path
    return tag, [a["name"] for a in rel.get("assets", [])], got


def prev_net_id(paths):
    for n in ("gdl.nro", release.MAC_ZIP, release.ANDROID_APK):
        if n in paths:
            d = tempfile.mkdtemp(prefix="rc-prev-")
            try:
                shutil.copy(paths[n], os.path.join(d, n))
                for label, data in members(d):
                    if game(label):
                        ids = net_ids(data)
                        if len(ids) == 1:
                            return ids[0]
            finally:
                shutil.rmtree(d, ignore_errors=True)
    return None


# ---- c. a clean first run ----

def run_game(exe, cwd, env, timeout=300):
    try:
        p = subprocess.run([exe], cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=timeout, **NOWINDOW)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        rc = None
    try:
        with open(env["GDL_LOG"], encoding="utf-8", errors="replace") as f:
            log = f.read()
    except OSError:
        log = ""
    return rc, log


def unpack(staged, work, name="install"):
    """This machine's game from a folder of release assets, unpacked fresh
    into work/name: (exe, its folder for a disc beside it), or None."""
    if host() == "mac" and os.path.exists(os.path.join(staged, release.MAC_ZIP)):
        d = os.path.join(work, name)
        os.makedirs(d)
        # ditto keeps the app's signature and links as a player's unzip does.
        subprocess.run(["ditto", "-x", "-k", os.path.join(staged, release.MAC_ZIP), d], check=True)
        apps = [n for n in os.listdir(d) if n.endswith(".app")]
        return (os.path.join(d, apps[0], "Contents", "MacOS", "gdl"), d) if apps else None
    if host() == "pc" and os.path.exists(os.path.join(staged, release.WIN_ZIP)):
        d = os.path.join(work, name)
        with zipfile.ZipFile(os.path.join(staged, release.WIN_ZIP)) as z:
            z.extractall(d)
        top = os.path.join(d, release.WIN_TOP)
        return os.path.join(top, "gdl.exe"), top
    return None


def base_env(work, name):
    user = os.path.join(work, name + "-user")
    os.makedirs(user, exist_ok=True)
    env = dict(os.environ, GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", GDL_USER_DIR=user,
               GDL_LOG=os.path.join(work, name + ".log"), GDL_WATCHDOG="30")
    for k in ("GDL_DISC_DIR", "GDL_DISC_IMAGE", "GDL_NO_DAMAGE", "GDL_UPDATE_URL", "GDL_UPDATE_CURRENT",
              "GDL_REPORT_URL", "GDL_SYNC_URL", "GDL_STATEHASH", "GDL_START_WAVE", "GDL_PAD_SCRIPT"):
        env.pop(k, None)
    if os.name == "nt":
        env.update(APPDATA=os.path.join(user, "appdata"), LOCALAPPDATA=os.path.join(user, "localappdata"))
    if sys.platform == "darwin":
        env["SDL_VIDEODRIVER"] = "offscreen"
    return env


def check_first_run(staged, version, disc, work, fails, notes, warns):
    got = unpack(staged, work)
    if not got:
        warns.append("c: no asset for this machine (%s) in %s; first run not checked" % (host(), staged))
        return
    exe, beside = got
    if disc:
        env = dict(base_env(work, "first"), GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_FRAMES="1800",
                   GDL_START_WAVE="0x100", GDL_PAD_SCRIPT=os.path.join(ROOT, "tools", "scripts", "lockstep_pad.txt"))
        rc, log = run_game(exe, work, env)
        want = ["gdl: version %s" % version, "gdl: data: 7214 values from D:\\default.xbe into 202 data units",
                "gdl: GDL_START_WAVE=0x100: the Tower skipped", "gdl: stop: frame limit (1800 frames, GDL_FRAMES)"]
        missing = [w for w in want if w not in log]
        if rc != 0 or missing:
            fails.append("c: the first run (exit %s) lacks: %s (%s)" % (rc, "; ".join(missing) or "nothing",
                                                                         env["GDL_LOG"]))
        else:
            notes.append("c: the first run reports version %s, fills the data and plays A1 to frame 1800" % version)
        gc = os.path.join(ROOT, "tools", "scripts", "gamecheck.py")
        if os.path.exists(gc):
            p = subprocess.run([sys.executable, gc, "--exe", exe, "--disc", disc, "--only", "fight", "--work",
                                os.path.join(work, "gamecheck")], capture_output=True, text=True)
            if p.returncode:
                fails += ["c: gamecheck " + l[5:] for l in p.stdout.splitlines() if l.startswith("FAIL ")] or \
                    ["c: gamecheck.py failed"]
            else:
                notes.append("c: the fighting run's rules hold (gamecheck.py)")
        else:
            warns.append("c: tools/scripts/gamecheck.py isn't on this commit; the game's rules not checked")
    else:
        warns.append("c: no --disc; the first run and the game's rules not checked")
    # The online features as the live service will see this version.
    p = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "scripts", "netcheck.py"), "--exe", exe,
                        "--version", version, "--work", os.path.join(work, "netcheck")],
                       capture_output=True, text=True)
    if p.returncode:
        fails += ["c: netcheck " + l[5:] for l in p.stdout.splitlines() if l.startswith("FAIL ")] or \
            ["c: netcheck.py failed"]
    else:
        notes.append("c: report, codes, sync key and update check work as version %s" % version)
    # No disc, and a disc folder with only the video part (LU issue #2):
    # it must stop and say why, not leave silently.
    for name, setup in (("no disc", None), ("a VIDEO_TS-only disc folder", "VIDEO_TS")):
        d = os.path.join(beside, "disc")
        shutil.rmtree(d, ignore_errors=True)
        if setup:
            os.makedirs(os.path.join(d, setup))
            with open(os.path.join(d, setup, "VIDEO_TS.IFO"), "wb") as f:
                f.write(b"DVDVIDEO-VMG")
        env = dict(base_env(work, "nodisc"), GDL_FRAMES="60")
        rc, log = run_game(exe, work, env, timeout=60)
        if rc == 71 and "the game needs its data from default.xbe; stopping" in log:
            notes.append("c: with %s the game stops with exit 71 and says why" % name)
        else:
            fails.append("c: with %s the game gave exit %s without saying why in %s" % (name, rc, env["GDL_LOG"]))
        shutil.rmtree(d, ignore_errors=True)


# ---- d. the update from the previous release ----

def check_update(staged, prev, version, disc, work, fails, notes, warns):
    """The previous release's own launcher updates itself to the staged RC
    through its updater (gdl-launcher --cli update apply) against a mock
    feed serving the staged files (update_mock_server.py), with a user
    folder holding a save and settings, and gdl.ini beside the game; the
    game, the launcher and their files swapped, the planted files
    untouched, and the new game starts as version X."""
    pdir = os.path.join(work, "update-prev-assets")
    os.makedirs(pdir, exist_ok=True)
    for n in (release.MAC_ZIP, release.WIN_ZIP):
        if prev.get(n):
            shutil.copy(prev[n], os.path.join(pdir, n))
    got = unpack(pdir, work, "update")
    if not got or not unpack(staged, work, "update-probe"):
        warns.append("d: this machine's asset of the previous release or the RC is missing; the update not checked")
        return
    exe, beside = got
    mac = host() == "mac"
    launcher = os.path.join(os.path.dirname(exe), "gdl-launcher" + ("" if mac else ".exe"))
    user = os.path.join(work, "update-user")
    planted = {os.path.join(beside, "gdl.ini"): b"[video]\nvsync = 1\n",
               os.path.join(user, "gdl.ini"): b"[video]\nfullscreen = 1\n",
               os.path.join(user, "U", "0000000000000", "Game.xsv"): b"\x01a save the update must not touch\x02",
               os.path.join(user, "U", "0000000000000", "SaveMeta.xbx"): "\ufeffName=A\r\n".encode("utf-16-le")}
    for path, data in planted.items():
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
    before = {p: sha256(p) for p in planted}
    log = os.path.join(work, "update-feed.log")
    mock = subprocess.Popen([sys.executable, os.path.join(ROOT, "tools", "update_mock_server.py"), "--assets",
                             staged, "--tag", "v" + version, "--log", log],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, **NOWINDOW)
    try:
        line = mock.stdout.readline().split()
        if len(line) != 2 or line[0] != "listening":
            fails.append("d: the mock feed didn't start")
            return
        env = dict(base_env(work, "update"), GDL_USER_DIR=user, GDL_UPDATE_MODE="apply",
                   GDL_UPDATE_URL="http://127.0.0.1:%s/good/releases/latest" % line[1])
        p = subprocess.run([launcher, "--cli", "update", "apply"], env=env, cwd=work, capture_output=True,
                           text=True, timeout=600, **NOWINDOW)
        out = p.stdout + p.stderr
        if p.returncode or ("updated to v%s" % version) not in out:
            fails.append("d: the previous release's updater didn't update to v%s (exit %s): %s"
                         % (version, p.returncode, out.strip().splitlines()[-1:] or ""))
            return
        with open(exe, "rb") as f:
            if b"GDL_VERSION=" + version.encode() + b"\0" not in f.read():
                fails.append("d: after the update the game in place isn't version %s" % version)
        if {p: sha256(p) for p in planted} != before:
            fails.append("d: the update changed the save or the settings")
        subprocess.run([launcher, "--cli", "version"], env=env, cwd=work, capture_output=True, timeout=120,
                       **NOWINDOW)
        left = [n for n in os.listdir(beside) if n.endswith(".old") or n.startswith(".legacy-unbound")]
        if left:
            fails.append("d: the new launcher's start left %s" % ", ".join(left))
        if disc:
            genv = dict(env, GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_FRAMES="300")
            rc, glog = run_game(exe, work, genv)
            if rc != 0 or "gdl: version %s" % version not in glog:
                fails.append("d: the updated game didn't start as version %s (exit %s, %s)"
                             % (version, rc, genv["GDL_LOG"]))
        if not any(f.startswith("d:") for f in fails):
            notes.append("d: the previous release's updater installs v%s; the save and settings untouched%s"
                         % (version, ", and it starts" if disc else ""))
    finally:
        mock.stdin.close()
        try:
            mock.wait(timeout=10)
        except subprocess.TimeoutExpired:
            mock.kill()


def aapt_version(apk):
    """(versionCode, versionName) of an APK, or None (the SDK's aapt)."""
    sdk = os.path.dirname(os.path.dirname(apksigner() or "")) if apksigner() else None
    if not sdk:
        return None
    for v in sorted(os.listdir(sdk), reverse=True):
        aapt = os.path.join(sdk, v, "aapt")
        if os.path.exists(aapt):
            p = subprocess.run([aapt, "dump", "badging", apk], capture_output=True, text=True)
            m = re.search(r"versionCode='(\d+)' versionName='([^']*)'", p.stdout)
            return (int(m.group(1)), m.group(2)) if m else None
    return None


def check_android_update(staged, prev_apk, version, disc, fails, notes, warns, port=5586, same_code_ok=False):
    """The Mac: on an emulator of its own (android_ci.py's, on port), the
    previous release's APK installed and started once, a save planted in
    its private folder (adb root, which the emulator's google_apis image
    allows), then the staged APK installed over it as Android's installer
    does after the in-app updater's download (adb install -r): Android
    takes it (the same signer, a higher versionCode), the app's data and
    the save survive, and it starts as version X.

    Not driven: the in-app updater's own download and prompts. A release
    APK reads its feed URL from its private gdl.ini and fetches it over
    HTTPS only, so a local mock feed can't stand in without changing the
    emulator's trusted certificates; the device checklist keeps that step."""
    apk = os.path.join(staged, release.ANDROID_APK)
    if not os.path.exists(apk) or not prev_apk:
        notes.append("d (Android): no APK in this release or the previous one")
        return
    tool = apksigner()
    if not tool or signer(apk, tool) is None or signer(apk, tool) != signer(prev_apk, tool):
        warns.append("d (Android): the staged APK isn't signed like the previous release's (e); the update over it "
                     "not tried")
        return
    new, old = aapt_version(apk), aapt_version(prev_apk)
    if not new or not old:
        warns.append("d (Android): no aapt to read the APKs' versions; the update not tried")
        return
    if new[0] <= old[0] and not same_code_ok:
        fails.append("d (Android): versionCode %d isn't above the previous release's %d: Android refuses the update"
                     % (new[0], old[0]))
        return
    if not disc:
        warns.append("d (Android): no --disc; the update not tried")
        return
    sys.path.insert(0, os.path.join(ROOT, "tools", "scripts"))
    import android
    import android_ci
    serial = os.environ.get("ANDROID_SERIAL")
    os.environ["ANDROID_SERIAL"] = "emulator-%d" % port
    sdk = android.find_sdk()
    why = android_ci.make_avd(sdk, "gdl35")
    if why:
        warns.append("d (Android): %s; the update not tried" % why)
        return
    logf = tempfile.TemporaryFile()
    emu = android_ci.boot(sdk, "gdl35", port, "host", logf)
    try:
        if isinstance(emu, (str, tuple)):
            warns.append("d (Android): the emulator didn't start (%s); the update not tried"
                         % (emu if isinstance(emu, str) else emu[1]))
            if isinstance(emu, tuple):
                android_ci.shut(emu[0])
            return
        pk, files = android.PACKAGE, "/data/data/%s/files" % android.PACKAGE

        def sh(*a):
            return android.adb("shell", *a, check=False).stdout or ""

        def launch():
            sh("input", "keyevent", "KEYCODE_WAKEUP")
            sh("wm", "dismiss-keyguard")
            sh("am", "start", "-W", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.LAUNCHER",
               "-n", pk + "/.DiscActivity")

        def started(v, secs=60):
            t0 = time.time()
            while time.time() - t0 < secs:
                if "gdl: version %s" % v in sh("cat", files + "/gdl.log"):
                    return True
                time.sleep(2)
            return False

        android.adb("uninstall", pk, check=False)
        if android.adb("install", prev_apk, check=False).returncode:
            fails.append("d (Android): the previous release's APK didn't install on the emulator")
            return
        # The disc as the shell user, as android.py pushes it (files root
        # left there would block ci.py's next push on this AVD); root only
        # for the app's private folder.
        android.cmd_push_disc(argparse.Namespace(disc=disc))
        android.adb("root", check=False)
        time.sleep(3)
        launch()
        if not started(old[1]):
            fails.append("d (Android): the previous release didn't start on the emulator")
            return
        sh("am", "force-stop", pk)
        owner = sh("stat", "-c", "%u:%g", files).strip()
        save = files + "/U/0000000000000/Game.xsv"
        sh("mkdir", "-p", files + "/U/0000000000000")
        sh("sh", "-c", "printf 'a save the update must not touch' > %s && chown -R %s %s/U" % (save, owner, files))
        before = sh("sha256sum", save, files + "/gdl.ini")
        first = [l.strip() for l in sh("dumpsys", "package", pk).splitlines() if "firstInstallTime" in l]
        sh("rm", "-f", files + "/gdl.log")
        r = android.adb("install", "-r", apk, check=False)
        if r.returncode:
            fails.append("d (Android): Android refused the staged APK over the previous release: %s"
                         % (r.stdout + r.stderr).strip()[-200:])
            return
        info = sh("dumpsys", "package", pk)
        if "versionName=%s" % version not in info:
            fails.append("d (Android): after the update the app isn't version %s" % version)
        if [l.strip() for l in info.splitlines() if "firstInstallTime" in l] != first:
            fails.append("d (Android): the update reinstalled the app (its data would be gone)")
        if sh("sha256sum", save, files + "/gdl.ini") != before:
            fails.append("d (Android): the update changed the save or gdl.ini")
        launch()
        if not started(version):
            fails.append("d (Android): the updated app didn't start as version %s" % version)
        if not any(f.startswith("d (Android)") for f in fails):
            notes.append("d (Android): v%s installs over the previous release (versionCode %d over %d), keeps its "
                         "data and save, and starts; the in-app download and prompt aren't driven (checklist)"
                         % (version, new[0], old[0]))
    finally:
        if not isinstance(emu, (str, tuple)):
            # The AVD is shared with ci.py's android step, which installs a
            # debug-signed APK: no release-signed app left behind.
            android.adb("uninstall", android.PACKAGE, check=False)
            android_ci.shut(emu)
        logf.close()
        if serial is None:
            os.environ.pop("ANDROID_SERIAL", None)
        else:
            os.environ["ANDROID_SERIAL"] = serial


# ---- f. online with the previous release ----

def check_online(staged, prev, nid, prev_id, disc, work, fails, notes, warns):
    """The RC hosts a LAN game and the previous release joins, on this
    machine (netrun.py): with the same net id they play the same game (the
    state hashes match); with another, the old one is refused by name
    and plays on alone."""
    if not disc:
        warns.append("f: no --disc; online with the previous release not checked")
        return
    rc = unpack(staged, work, "online-rc")
    own = {release.MAC_ZIP: prev.get(release.MAC_ZIP), release.WIN_ZIP: prev.get(release.WIN_ZIP)}
    pdir = os.path.join(work, "prev-assets")
    os.makedirs(pdir, exist_ok=True)
    for n, path in own.items():
        if path:
            shutil.copy(path, os.path.join(pdir, n))
    old = unpack(pdir, work, "online-prev")
    if not rc or not old or not nid or not prev_id:
        warns.append("f: this machine's asset of the RC or the previous release (or a net id) is missing; online "
                     "with the previous release not checked")
        return
    scripts = os.path.join(ROOT, "tools", "scripts")
    env = dict(os.environ, GDL_FIXED_CLOCK="1", GDL_WATCHDOG="30")
    if sys.platform == "darwin":
        env["SDL_VIDEODRIVER"] = "offscreen"
    subprocess.run([sys.executable, os.path.join(scripts, "netrun.py"), "rc-online", "--frames", "600", "--no-ref",
                    "--exe", rc[0], "--join-exe", old[0], "--disc", disc, "--timeout", "120",
                    "--pad", os.path.join(scripts, "four_players_pad.txt"),
                    "--pad", os.path.join(scripts, "net_join_pad.txt")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **NOWINDOW)
    runs = os.path.join(ROOT, "scratch", "runs", "rc-online")
    try:
        with open(os.path.join(runs, "join1", "gdl.log"), encoding="utf-8", errors="replace") as f:
            joined = f.read()
    except OSError:
        fails.append("f: the previous release's console left no log (%s)" % runs)
        return
    refused = "the host has another build" in joined
    if nid != prev_id:
        if refused:
            notes.append("f: the previous release is refused by name (another build), as its net id says")
        else:
            fails.append("f: the net ids differ but the previous release wasn't refused by name (%s)" % runs)
        return
    if refused:
        fails.append("f: the same net id, yet the previous release was refused as another build (%s)" % runs)
        return
    p = subprocess.run([sys.executable, os.path.join(scripts, "rollback_check.py"),
                        os.path.join(runs, "host", "statehash.txt"), os.path.join(runs, "join1", "statehash.txt"),
                        "--skip-last", "60"], capture_output=True, text=True)
    if p.returncode:
        fails.append("f: with the same net id, the RC's and the previous release's games came apart (%s)" % runs)
    else:
        notes.append("f: the RC and the previous release play the same game together (state hashes match)")


# ---- e. the APK's signer ----

def apksigner():
    sdk = next((d for d in (os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT"),
                            os.path.expanduser("~/Library/Android/sdk"),
                            "/opt/homebrew/share/android-commandlinetools") if d and os.path.isdir(d)), None)
    bt = os.path.join(sdk, "build-tools") if sdk else None
    if not bt or not os.path.isdir(bt):
        return None
    vers = sorted(os.listdir(bt), key=lambda v: [int(x) if x.isdigit() else 0 for x in v.split(".")])
    exe = os.path.join(bt, vers[-1], "apksigner") if vers else None
    return exe if exe and os.path.exists(exe) else None


def signer(apk, tool):
    p = subprocess.run([tool, "verify", "--print-certs", apk], capture_output=True, text=True)
    m = re.search(r"Signer #1 certificate SHA-256 digest: ([0-9a-f]{64})", p.stdout)
    return m.group(1) if p.returncode == 0 and m else None


def check_apk(staged, prev_apk, fails, notes, warns):
    apk = os.path.join(staged, release.ANDROID_APK)
    if not os.path.exists(apk):
        notes.append("e: no APK in this release")
        return
    tool = apksigner()
    if not tool:
        fails.append("e: no apksigner (the Android SDK's build-tools) to check the APK's signer")
        return
    new = signer(apk, tool)
    if not new:
        fails.append("e: the APK's signature doesn't verify")
        return
    if not prev_apk:
        warns.append("e: the previous release has no APK to compare signers with")
        return
    old = signer(prev_apk, tool)
    if old != new:
        fails.append("e: the APK is signed by %s, the previous release's by %s: installs over it would fail"
                     % (new[:16], (old or "nothing")[:16]))
    else:
        notes.append("e: the APK's signer is the previous release's (%s...)" % new[:16])


# ---- g. the live report service ----

# Which report platform names each asset's builds send (gdl_report_platform).
ASSET_PLATFORMS = {release.WIN_ZIP: ("windows",), "gdl.nro": ("switch",), release.MAC_ZIP: ("mac",),
                   release.LINUX_ASSET: ("linux", "steamdeck"), release.ANDROID_APK: ("android",)}


def live_url(root=ROOT):
    with open(os.path.join(root, "include", "gdl_report.h"), encoding="utf-8") as f:
        return re.search(r'#define\s+GDL_REPORT_DEFAULT_URL\s+"([^"]+)"', f.read()).group(1)


def check_live(staged, version, fails, notes, warns, url=None):
    """The live service (the clients' default, gdl_report.h) takes this
    release's platforms and version (GET /v1/info, read-only)."""
    url = (url or live_url()).rstrip("/") + "/v1/info"
    try:
        info = fetch_json(url)
    except urllib.error.HTTPError as e:
        if e.code == 404:
            warns.append("g: !!! the live report service has no /v1/info yet (server/report needs a deploy, the "
                         "owner's step): check by hand that it takes %s and version %s"
                         % (", ".join(sorted({p for n in os.listdir(staged) for p in ASSET_PLATFORMS.get(n, ())})),
                            version))
        else:
            warns.append("g: %s answered %s; the live service not checked" % (url, e.code))
        return
    except (OSError, ValueError) as e:
        warns.append("g: %s couldn't be read (%s); the live service not checked" % (url, e))
        return
    have = set(info.get("platforms") or [])
    want = sorted({p for n in os.listdir(staged) for p in ASSET_PLATFORMS.get(n, ())})
    missing = [p for p in want if p not in have]
    if missing:
        fails.append("g: the live report service refuses platform %s: reports from those builds would bounce"
                     % ", ".join(missing))
    rule = info.get("version") or ""
    try:
        ok = re.fullmatch(rule, version) is not None
    except re.error:
        ok = None
    if ok is False:
        fails.append("g: the live report service's version rule %s refuses %s" % (rule, version))
    elif ok is None:
        warns.append("g: the live service's version rule %r isn't one Python reads; not checked" % rule)
    if not info.get("reports", True) or not info.get("sync", True):
        warns.append("g: at the live service reports are %s and cross-save %s" % (
            "on" if info.get("reports") else "OFF", "on" if info.get("sync") else "OFF"))
    if not missing and ok:
        notes.append("g: the live report service takes %s as version %s" % (", ".join(want), version))


# ---- the status ----

def digest(staged):
    return sha256(os.path.join(staged, "SHA256SUMS"))


def post(commit, ok, version, sums):
    name, tok = ci_status.repo(ROOT), ci_status.token()
    if not name or not tok:
        return "no %s repo or token to post on" % ci_status.ACCOUNT
    desc = "v%s %s SHA256SUMS %s" % (version, "PASS" if ok else "FAIL", sums)
    ok2, out = ci_status.set_status(tok, name, commit, context(), "success" if ok else "failure", desc)
    return None if ok2 else "posting failed: %s" % (str(out).splitlines() or ["?"])[-1]


def gate(statuses, sums, contexts=("rc-check", "rc-check-mac")):
    """None when every context's newest status is a success naming this
    SHA256SUMS digest, else why not (release.py --publish)."""
    if isinstance(statuses, str):
        return statuses
    for c in contexts:
        s = statuses.get(c)
        if not s:
            return "no %s status on the release commit: run tools/rc_check.py --post there" % c
        if s.get("state") != "success":
            return "%s is %s: %s" % (c, s.get("state"), s.get("description") or "")
        if sums not in (s.get("description") or ""):
            return ("%s passed other files (its SHA256SUMS digest isn't this staging's): run tools/rc_check.py "
                    "--post again on these" % c)
    return None


# ---- main ----

def check(a):
    staged = os.path.abspath(a.staged)
    version = re.sub(r"^[vV]", "", a.version)
    work = tempfile.mkdtemp(prefix="gdl-rc-check-")
    fails, notes, warns = [], [], []
    commit = subprocess.run(["git", "-C", ROOT, "rev-parse", a.commit or "HEAD"], capture_output=True,
                            text=True).stdout.strip()
    try:
        prev_tag, prev_names, prev = None, None, {}
        if not a.no_previous:
            # The net id's source, this machine's own asset (f) and the APK (e).
            want = {"gdl.nro", release.MAC_ZIP if host() == "mac" else release.WIN_ZIP}
            if host() == "mac":
                want.add(release.ANDROID_APK)
            try:
                prev_tag, prev_names, prev = previous(a.previous, want,
                                                      os.path.join(ROOT, "build", "rc-check"))
                notes.append("previous release: %s" % prev_tag)
            except (OSError, ValueError, KeyError) as e:
                warns.append("the previous release couldn't be read (%s); a, b and e not compared with it" % e)
        check_assets(staged, prev_names, fails, notes)
        nid = check_versions(staged, version, prev_net_id(prev), commit, fails, notes, warns, prev_tag,
                       a.net_id_reviewed)
        check_first_run(staged, version, a.disc, work, fails, notes, warns)
        if host() == "mac":
            check_apk(staged, prev.get(release.ANDROID_APK), fails, notes, warns)
        if not a.no_update:
            check_update(staged, prev, version, a.disc, work, fails, notes, warns)
            if host() == "mac":
                check_android_update(staged, prev.get(release.ANDROID_APK), version, a.disc, fails, notes, warns)
        if not a.no_online:
            check_online(staged, prev, nid, prev_net_id(prev), a.disc, work, fails, notes, warns)
        if not a.no_live:
            check_live(staged, version, fails, notes, warns)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    for n in notes:
        print("ok    " + n)
    for w in warns:
        print("WARN  " + w)
    for f in fails:
        print("FAIL  " + f)
    sums = digest(staged) if os.path.exists(os.path.join(staged, "SHA256SUMS")) else "none"
    print("%s v%s, SHA256SUMS %s, commit %s" % ("PASS" if not fails else "FAIL", version, sums, commit[:10]))
    if a.post:
        why = post(commit, not fails, version, sums)
        print("%s: %s" % (context(), why or "posted on %s" % commit[:10]))
        if why:
            return 1
    return 1 if fails else 0


def self_test():
    """The pure parts on fake files: a, b's version and id reading, the gate."""
    tmp = tempfile.mkdtemp(prefix="rc-check-test-")
    try:
        def stage(files):
            d = tempfile.mkdtemp(dir=tmp)
            for n, data in files.items():
                with open(os.path.join(d, n), "wb") as f:
                    f.write(data)
            with open(os.path.join(d, "SHA256SUMS"), "w") as f:
                for n in sorted(files):
                    f.write("%s  %s\n" % (hashlib.sha256(files[n]).hexdigest(), n))
            return d
        nid = b"0123456789/abcdef0123"
        nro = b"NRO GDL_VERSION=1.2.0\0 build " + nid + b"\0"
        ok_stage = stage({"gdl.nro": nro})
        f, n = [], []
        check_assets(ok_stage, None, f, n)
        assert not f, f
        f = []
        check_assets(ok_stage, ["gdl.nro", release.LINUX_ASSET], f, n)
        assert any("previous release had it" in x for x in f), f
        bad = stage({"gdl.nro": nro})
        with open(os.path.join(bad, "gdl.nro"), "ab") as fh:
            fh.write(b"x")
        f = []
        check_assets(bad, None, f, n)
        assert any("doesn't match" in x for x in f), f
        f, w = [], []
        assert check_versions(ok_stage, "1.2.0", None, "HEAD", f, n, w) == "0123456789/abcdef0123" and not f, f
        f = []
        check_versions(ok_stage, "1.2.1", None, "HEAD", f, n, w)
        assert any("isn't version 1.2.1 (it says 1.2.0)" in x for x in f), f
        f = []
        check_versions(stage({"gdl.nro": b"GDL_VERSION=1.2.0\0"}), "1.2.0", None, "HEAD", f, n, w)
        assert any("0 net ids" in x for x in f), f
        assert set(updater_names().values()) >= {"the PC launcher", "the Mac launcher", "the Linux start screen",
                                                  "the Switch's start screen"}
        good = {"rc-check": {"state": "success", "description": "v1 PASS SHA256SUMS abc"},
                "rc-check-mac": {"state": "success", "description": "v1 PASS SHA256SUMS abc"}}
        assert gate(good, "abc") is None
        assert "other files" in gate(good, "abd")
        assert "no rc-check-mac" in gate({"rc-check": good["rc-check"]}, "abc")
        assert "failure" in gate(dict(good, **{"rc-check": {"state": "failure", "description": "x"}}), "abc")
        print("rc_check self-test: PASS")
        return 0
    except AssertionError as e:
        print("rc_check self-test: FAIL %s" % e)
        return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--staged", help="release.py's staging folder (build/release/<version>)")
    ap.add_argument("--version")
    ap.add_argument("--disc", help="the extracted disc, for the first run and the game's rules")
    ap.add_argument("--previous", help="the previous release's tag (default: the latest)")
    ap.add_argument("--no-previous", action="store_true", help="don't compare with the previous release")
    ap.add_argument("--commit", help="the release commit (default HEAD)")
    ap.add_argument("--net-id-reviewed", action="store_true",
                    help="keeping the previous release's net id is the owner's decision: b's failure is a warning")
    ap.add_argument("--no-update", action="store_true", help="don't update the previous release to the RC (d)")
    ap.add_argument("--no-online", action="store_true", help="don't play the previous release online (f)")
    ap.add_argument("--no-live", action="store_true", help="don't ask the live report service (g)")
    ap.add_argument("--post", action="store_true", help="post %s on the commit" % context())
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if not a.staged or not a.version:
        ap.error("--staged and --version")
    return check(a)


if __name__ == "__main__":
    sys.exit(main())
