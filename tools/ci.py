#!/usr/bin/env python3
"""Local CI gate for the port. Run before every push; it must print PASS.

    python3 tools/ci.py [--full] [--skip-build] [--arch Win32|x64] [--no-switch] [--no-pc64]

Only the steps the branch's changes need run: ci.py diffs the branch, with
any uncommitted and untracked files, against its merge base with
origin/main and looks each path up in PATH_STEPS (one map, below). Docs and
tools/ Python run the guard, lint and unit tests; Switch-only code skips the
PC builds; shared or unknown paths, the decomp pin, ci.py itself and a
decomp that isn't the pinned one run everything. --full runs everything.

Steps: personal-data and game-file guard on the branch, Python lint,
generator self-test, the data units without their values
(GDL_DATA_AT_RUNTIME's generated sources, audited), the online server's
Go tests (skipped without Go; docs/online.md), CMake build, ctest
(headless smoke tests), pointer
size of the built game, the Nintendo Switch build when devkitPro is
installed (skipped otherwise; docs/switch.md), on Windows the 64-bit game
build of the Switch's C and a short headless run of it when the player's
disc is extracted (docs/pc64.md) and a GDL_DATA_VERIFY run of it (every
value the run-time data fill would store matches the compiled one,
docs/data-at-runtime.md), on a Mac the arm64 game build, its ctest, a
headless run of it with the disc, its app and the updater on it
(docs/macos.md), on a Mac the Android APK on a headless emulator (its
online features, Home and the screen off and back; docs/android.md), the
state checks on a game build (rollback's snapshots,
waits on the sound side, rollback itself), decomp untouched.
One line per step, with its time; the full log goes to build/ci.log (grep
it rather than reading it whole).

The PC and the Mac each run their share (STEP_HOSTS, below): the PC the
Windows builds, the Mac the platform-neutral steps.

On Windows the default is the 32-bit reference build: the Visual Studio
generator with -A Win32 (--arch x64 for the 64-bit one), in build/ci-<arch>.
Elsewhere it is the host's default compiler in build/ci. CMake comes from
$CMAKE, else Visual Studio's own copy (via vswhere), else PATH, skipping the
MSYS and devkitPro builds, which can't drive MSVC. The guard runs
tools/hooks/guard.py with Git for Windows' sh where there is one.
"""

import argparse
import fnmatch
import glob
import json
import os
import py_compile
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ci_status  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOG = os.path.join(ROOT, "build", "ci.log")
GEN = os.path.join(ROOT, "tools", "scripts", "gen_game.py")
sys.path.insert(0, os.path.join(ROOT, "tools", "scripts"))
from decomp_dir import decomp_dir  # noqa: E402  GDL_DECOMP_DIR, else decomp/

DECOMP = decomp_dir()
# Configures pass the decomp on only when it isn't the submodule, so the
# default commands are as before (an existing build folder keeps its cache).
DECOMP_ARGS = [] if DECOMP == os.path.join(ROOT, "decomp") else ["-DGDL_DECOMP_DIR=" + DECOMP]
CONFIG = "RelWithDebInfo"
WINDOWS = os.name == "nt"
MAC = sys.platform == "darwin"
ARCH_BITS = {"Win32": 32, "x64": 64, "ARM64": 64}
# Visual Studio major version -> CMake generator. 2022 (v143) first: it is
# the reference toolset.
VS_GENERATORS = [(17, "Visual Studio 17 2022"), (18, "Visual Studio 18 2026"),
                 (16, "Visual Studio 16 2019")]
# Builds of cmake, sh and git that can't drive MSVC or read native git
# worktree links.
FOREIGN = ("devkitpro", "msys", "cygwin", "mingw")
# LNK4006 means the linker kept one of two definitions of a symbol and
# dropped the other without an error, which once let a partial copy shadow
# the real function (docs/lessons, "Duplicate-symbol shadowing"). Symbols
# known to be harmless go here, with a reason.
LNK4006_ALLOWED = set()

# Which machine runs this ci.py: "pc" (Windows) or "mac". Elsewhere every
# step it can run, posting a status no merge needs.
HOST = "pc" if WINDOWS else "mac" if sys.platform == "darwin" else None
BUILD = os.path.join(ROOT, "build", "ci")
BUILD_ROOT = os.path.join(ROOT, "build")
# Child processes get no console window of their own on Windows.
NOWINDOW = {"creationflags": 0x08000000} if WINDOWS else {}


def log(text):
    with open(LOG, "a", encoding="utf-8", errors="replace") as f:
        f.write(text if text.endswith("\n") else text + "\n")


def run(cmd, env=None, cwd=ROOT):
    log("$ " + " ".join(cmd))
    p = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       universal_newlines=True, encoding="utf-8", errors="replace", **NOWINDOW)
    log(p.stdout)
    return p


def foreign(path):
    return any(f in path.lower() for f in FOREIGN)


def which_native(name):
    """The first `name` on PATH that isn't an MSYS-style build."""
    for d in os.environ.get("PATH", "").split(os.pathsep):
        for ext in ((".exe", "") if WINDOWS else ("",)):
            p = os.path.join(d, name + ext)
            if os.path.isfile(p) and not (WINDOWS and foreign(p)):
                return p
    return None


def git_for_windows():
    """Git for Windows' install folder, or None."""
    dirs = [os.path.join(os.environ[v], "Git")
            for v in ("ProgramW6432", "ProgramFiles", "ProgramFiles(x86)") if os.environ.get(v)]
    git = which_native("git")  # <Git>\cmd\git.exe
    if git:
        dirs.insert(0, os.path.dirname(os.path.dirname(git)))
    for d in dirs:
        if os.path.isfile(os.path.join(d, "bin", "sh.exe")) and \
                os.path.isfile(os.path.join(d, "cmd", "git.exe")):
            return d
    return None


GIT_DIR = git_for_windows() if WINDOWS else None
GIT = os.path.join(GIT_DIR, "cmd", "git.exe") if GIT_DIR else "git"


def git_env():
    """Environment for git and sh children: Git for Windows' tools first."""
    env = dict(os.environ)
    if GIT_DIR:
        env["PATH"] = os.pathsep.join([os.path.join(GIT_DIR, "cmd"), os.path.join(GIT_DIR, "bin"),
                                       env.get("PATH", "")])
    return env


def find_sh():
    if os.environ.get("GDL_SH"):
        return os.environ["GDL_SH"]
    if GIT_DIR:
        return os.path.join(GIT_DIR, "bin", "sh.exe")
    return shutil.which("sh")


def vs_instances():
    """Visual Studio installs with the C++ tools, as (major, path), 2022 first."""
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    if not os.path.isfile(vswhere):
        return []
    p = run([vswhere, "-all", "-products", "*", "-format", "json", "-utf8",
             "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"])
    try:
        found = [(int(i["installationVersion"].split(".")[0]), i["installationPath"])
                 for i in json.loads(p.stdout)]
    except (ValueError, KeyError):
        return []
    order = [m for m, _ in VS_GENERATORS]
    return sorted(found, key=lambda v: order.index(v[0]) if v[0] in order else len(order))


def find_cmake(instances):
    if os.environ.get("CMAKE"):
        return os.environ["CMAKE"]
    for _, path in instances:
        p = os.path.join(path, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake", "CMake",
                         "bin", "cmake.exe")
        if os.path.isfile(p):
            return p
    return which_native("cmake")


def step_guard():
    env = git_env()
    base = run([GIT, "merge-base", "origin/main", "HEAD"], env=env).stdout.strip()
    if not base:
        return "no merge base with origin/main"
    sh = find_sh()
    if not sh:
        return "no sh (install Git for Windows, or set GDL_SH)"
    p = run([sys.executable, "tools/hooks/guard.py", "range", base + "..HEAD"], env=env)
    if p.returncode:
        return "guard.py failed"
    # Both guards' one email exemption (the Switch's licence notices), and
    # that nothing else is exempt. The test lives with the private hooks.
    test = os.path.join(ROOT, "tools", "hooks", "test_guards.py")
    if not os.path.isfile(test):
        return None
    p = run([sys.executable, test, sh], env=env)
    return None if p.returncode == 0 else "tools/hooks/test_guards.py failed"


def step_lint():
    for d in ("tools",):
        for dirpath, _, names in os.walk(os.path.join(ROOT, d)):
            for n in names:
                if n.endswith(".py"):
                    try:
                        py_compile.compile(os.path.join(dirpath, n), doraise=True)
                    except py_compile.PyCompileError as e:
                        log(str(e))
                        return "syntax error in " + n
    return None


# The issue forms' labeller (.github/workflows/issue-labels.yml) and the
# pull requests' contribution check (contrib.yml): in the public tree's own
# .github/, and here in the export's overlay.
GH_SCRIPTS = os.path.join(ROOT, "tools", "publish", "public", ".github", "scripts")
if not os.path.isdir(GH_SCRIPTS):
    GH_SCRIPTS = os.path.join(ROOT, ".github", "scripts")


def step_unit():
    """Unit tests: the issue labeller, the contribution check, the release-candidate gate's pure parts
    (rc_check.py --self-test), the release replies' drafts (release_issues.py --self-test) (stdlib; they never connect)."""
    p = run([sys.executable, os.path.join(GH_SCRIPTS, "issue_labels.py"), "--self-test"])
    if p.returncode or "issue_labels: PASS" not in p.stdout:
        return "the issue labeller's self-test failed"
    p = run([sys.executable, os.path.join(GH_SCRIPTS, "contrib_check.py"), "--self-test"])
    if p.returncode or "contrib_check: PASS" not in p.stdout:
        return "the contribution check's self-test failed"
    p = run([sys.executable, os.path.join(ROOT, "tools", "rc_check.py"), "--self-test"])
    if p.returncode or "rc_check self-test: PASS" not in p.stdout:
        return "the release-candidate gate's self-test failed"
    p = run([sys.executable, os.path.join(ROOT, "tools", "release_issues.py"), "--self-test"])
    if p.returncode or "release_issues self-test: PASS" not in p.stdout:
        return "the release replies' self-test failed"
    return None


def step_gen():
    """The generator copies, patches, deletes stale files and fails loudly."""
    tmp = tempfile.mkdtemp(prefix="gdl-gen-")
    try:
        dec, out = os.path.join(tmp, "decomp"), os.path.join(tmp, "out")
        os.makedirs(os.path.join(dec, "src", "game"))
        os.makedirs(os.path.join(dec, "include"))
        with open(os.path.join(dec, "src", "game", "a.c"), "w", newline="\n") as f:
            f.write("int a(void) { return 1; }\n")
        with open(os.path.join(dec, "src", "game", "b.c"), "w", newline="\n") as f:
            f.write("int b;\n")
        good, bad = os.path.join(tmp, "good.txt"), os.path.join(tmp, "bad.txt")
        with open(good, "w", newline="\n") as f:
            f.write("@@ src/game/a.c\n<<<\nreturn 1;\n===\nreturn 2;\n>>>\n")
        with open(bad, "w", newline="\n") as f:
            f.write("@@ src/game/a.c\n<<<\nreturn 3;\n===\nreturn 2;\n>>>\n")
        gen = [sys.executable, GEN, "--decomp", dec, "--out", out]
        if run(gen + ["--patches", good]).returncode:
            return "generator failed on a good patch"
        with open(os.path.join(out, "src", "game", "a.c")) as f:
            if "return 2;" not in f.read():
                return "patch not applied"
        with open(os.path.join(dec, "src", "game", "a.c")) as f:
            if "return 1;" not in f.read():
                return "generator changed its input"
        if run(gen + ["--patches", good, "--check"]).returncode:
            return "output stale right after generating"
        os.remove(os.path.join(dec, "src", "game", "b.c"))
        run(gen + ["--patches", good])
        if os.path.exists(os.path.join(out, "src", "game", "b.c")):
            return "stale file not removed"
        if run(gen + ["--patches", bad]).returncode == 0:
            return "a patch that does not apply passed"
        if run([sys.executable, GEN, "--decomp", dec, "--out", os.path.join(dec, "gen")]).returncode == 0:
            return "generator wrote inside the decomp"
        if run([sys.executable, GEN, "--out", os.path.join(BUILD, "gen")]).returncode:
            return "generator failed on decomp/"
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return None


def step_datarun():
    """gen_game.py --data-at-runtime writes the data units without the game's
    values (datarun.py's self-test first), and datagen.py --audit passes them
    with the generated header and table (docs/data-at-runtime.md)."""
    scripts = os.path.join(ROOT, "tools", "scripts")
    if run([sys.executable, os.path.join(scripts, "datarun.py"), "--selftest"]).returncode:
        return "datarun.py self-test failed"
    datagen = os.path.join(DECOMP, "tools", "scripts", "datagen.py")
    if not os.path.exists(datagen):
        return "skipped (the decomp has no datagen.py)"
    tmp = tempfile.mkdtemp(prefix="gdl-datarun-")
    try:
        out, table = os.path.join(tmp, "gen"), os.path.join(tmp, "datarun_table.c")
        if run([sys.executable, GEN, "--out", out, "--data-at-runtime", "--datarun-table", table,
                "--rdata-cache", os.path.join(BUILD_ROOT, "gen-rdata")]).returncode:
            return "gen_game.py --data-at-runtime failed"
        files = [table, os.path.join(out, "include", "gdl_datarun.h")]
        for sub in ("data", "rdata"):
            for dp, _, names in os.walk(os.path.join(out, "src", sub)):
                files += [os.path.join(dp, n) for n in names if n.endswith(".c")]
        sys.path.insert(0, scripts)
        import gen_game
        xbe = gen_game.find_xbe(DECOMP, None)
        audit = [sys.executable, datagen, "--audit"] + (["--xbe", xbe] if xbe else []) + files
        p = run(audit)
        if p.returncode:
            return "datagen.py --audit failed on the run-time data sources"
        log("datarun: %d generated sources audited%s" % (len(files), "" if xbe else " (no XBE)"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return None


class Build:
    """Configure, build, test and check one configuration."""

    def __init__(self, arch, options=()):
        self.arch = arch
        self.options = list(options)
        self.cmake = None
        self.instances = vs_instances() if WINDOWS else []

    def configure_args(self):
        if WINDOWS:
            gens = dict(VS_GENERATORS)
            for major, _ in self.instances:
                if major in gens:
                    return ["-G", gens[major], "-A", self.arch]
            return ["-A", self.arch]
        gen = ["-G", "Ninja"] if shutil.which("ninja") else []
        # A Mac has no system SDL2: the build makes it (docs/macos.md).
        sdl = ["-DGDL_FETCH_SDL2=ON"] if MAC else []
        return gen + ["-DCMAKE_BUILD_TYPE=" + CONFIG] + sdl

    def build(self):
        self.cmake = find_cmake(self.instances)
        if not self.cmake:
            return "no usable cmake (set CMAKE)"
        log("cmake: " + self.cmake)
        if run([self.cmake, "-S", ROOT, "-B", BUILD] + self.configure_args() + self.options
               + DECOMP_ARGS).returncode:
            return "configure failed"
        # Quiet, and at most four jobs: the PC is shared.
        tool = ["--", "/v:minimal", "/nologo"] if WINDOWS else []
        p = run([self.cmake, "--build", BUILD, "--config", CONFIG, "--parallel", "4"] + tool)
        if p.returncode:
            return "build failed"
        dups = sorted(set(re.findall(r"warning LNK4006: (\S+) already defined", p.stdout))
                      - LNK4006_ALLOWED)
        if dups:
            return "LNK4006 duplicate symbols: " + ", ".join(dups[:5])
        return None

    def test(self):
        ctest = os.path.join(os.path.dirname(self.cmake), "ctest")
        if not os.path.exists(ctest) and not os.path.exists(ctest + ".exe"):
            ctest = shutil.which("ctest") or ctest
        if run([ctest, "--test-dir", BUILD, "-C", CONFIG, "--output-on-failure"]).returncode:
            return "headless tests failed"
        return None

    def check_bits(self):
        """The built game reports the pointer size the arch asks for."""
        exe = [p for p in (os.path.join(BUILD, CONFIG, "gdl.exe"), os.path.join(BUILD, "gdl.exe"),
                           os.path.join(BUILD, "gdl")) if os.path.isfile(p)]
        if not exe:
            return "no gdl executable in " + os.path.relpath(BUILD, ROOT)
        env = dict(os.environ, GDL_HEADLESS="1", GDL_FRAMES="1", SDL_AUDIODRIVER="dummy")
        p = run([exe[0]], env=env)
        m = re.search(r"gdl: 1 frames, clock (\d+) us \(fixed\), (\d+)-bit", p.stdout)
        if p.returncode or not m:
            return "gdl did not run headless"
        if m.group(1) != "16666":
            return "fixed clock gave %s us for one frame, not 16666" % m.group(1)
        want = ARCH_BITS.get(self.arch)
        if want and int(m.group(2)) != want:
            return "%s build is %s-bit" % (self.arch, m.group(2))
        return None


def find_devkitpro():
    """devkitPro's install folder, or None. On Windows $DEVKITPRO is often
    the MSYS path /opt/devkitpro, so C:\\devkitPro is tried too."""
    cands = [os.environ.get("DEVKITPRO")]
    cands.append(r"C:\devkitPro" if WINDOWS else "/opt/devkitpro")
    for d in cands:
        if d and os.path.isfile(os.path.join(d, "cmake", "Switch.cmake")) and \
                os.path.isdir(os.path.join(d, "libnx")):
            return d
    return None


def msys_path(p):
    """C:\\a\\b -> /c/a/b, for devkitPro's MSYS cmake."""
    p = os.path.abspath(p).replace("\\", "/")
    return "/" + p[0].lower() + p[2:] if re.match(r"^[A-Za-z]:", p) else p


def nro_ok(path):
    """An NRO header ("NRO0" at 0x10) and an AArch64 ELF beside it."""
    try:
        with open(path, "rb") as f:
            if f.read(0x14)[0x10:] != b"NRO0":
                return False
        with open(os.path.splitext(path)[0] + ".elf", "rb") as f:
            h = f.read(20)
        return h[:4] == b"\x7fELF" and h[4] == 2 and h[18:20] == b"\xb7\x00"
    except OSError:
        return False


def step_switch():
    """The Switch NROs build with devkitPro (docs/switch.md). Nothing runs:
    there is no headless Switch, so the NROs are checked, not started."""
    dkp = find_devkitpro()
    if not dkp:
        return "skipped (no devkitPro)"
    out = os.path.join(ROOT, "build", "ci-switch")
    # On Windows the build runs in devkitPro's MSYS shell, with its cmake and
    # make, so every path is given in MSYS form.
    host = msys_path if WINDOWS else (lambda p: p)
    configure = [a.split("=", 1)[0] + "=" + host(a.split("=", 1)[1]) for a in DECOMP_ARGS] + [
                 "-S", host(ROOT), "-B", host(out), "-G", "Unix Makefiles",
                 "-DCMAKE_TOOLCHAIN_FILE=%s/cmake/Switch.cmake" % host(dkp),
                 "-DCMAKE_BUILD_TYPE=Release",
                 # devkitA64's gcc writes C:/ paths into depfiles, which
                 # MSYS make reads as two targets.
                 "-DCMAKE_DEPENDS_USE_COMPILER=OFF",
                 "-DPython3_EXECUTABLE=" + host(sys.executable)] + REQUIRE_HTTP  # switch-curl
    build = ["--build", host(out), "--parallel", "4"]
    # A data stub at an address inside another object (a field read through
    # its own lbl_ extern) is a separate, zeroed copy on the Switch, which
    # broke hardware runs 32 and 33: switch_stubs.py fails the build on any.
    env = dict(os.environ, GDL_STUB_ALIAS="fail")
    if WINDOWS:
        bash = os.path.join(dkp, "msys2", "usr", "bin", "bash.exe")
        if not os.path.isfile(bash):
            return "skipped (no devkitPro msys2 shell)"
        q = lambda args: " ".join("'" + a.replace("'", "'\\''") + "'" for a in args)
        p = run([bash, "-lc", "cmake %s && cmake %s" % (q(configure), q(build))], env=env)
    else:
        cmake = shutil.which("cmake")
        if not cmake:
            return "no cmake for the Switch build"
        env["DEVKITPRO"] = dkp
        p = run([cmake] + configure, env=env)
        if p.returncode == 0:
            p = run([cmake] + build, env=env)
    if p.returncode:
        return "Switch build failed"
    for nro in ("gdl.nro", os.path.join("src", "platform", "smoke", "gdl_smoke.nro")):
        if not nro_ok(os.path.join(out, nro)):
            return "bad or missing " + nro.replace("\\", "/")
    return switch_worklist(out)


def switch_worklist(out):
    """gdl_game links with its stubs; then the worklist, with the boot
    path's import table when the reference build made one
    (tools/scripts/switch_stubs.py)."""
    stubs = os.path.join(out, "switch-stubs")
    link = os.path.join(stubs, "link.json")
    if not any(n.endswith(".c") for _, _, ns in os.walk(os.path.join(DECOMP, "src")) for n in ns):
        return None                                     # no decomp C, no gdl_game
    if not os.path.exists(os.path.join(out, "src", "game", "gdl_game_link.elf")) or not os.path.exists(link):
        return "gdl_game_link.elf or switch-stubs/link.json missing"
    args = [sys.executable, os.path.join(ROOT, "tools", "scripts", "switch_stubs.py"), "report",
            "--out", stubs, "--link", link]
    boot = os.path.join(BUILD, "boot")
    if os.path.exists(os.path.join(boot, "plan.json")):
        args += ["--boot-dir", boot]
        with open(os.path.join(boot, "imports.txt"), encoding="utf-8") as f:
            first = f.readline().split(None, 1)              # "xbe <path>"
        if len(first) == 2 and os.path.exists(first[1].strip()):
            args += ["--xbe", first[1].strip()]
    if run(args).returncode:
        return "switch_stubs.py report failed"
    log("switch worklist: " + os.path.join(stubs, "switch_stubs.md"))
    return None


# The pc64 run's endings that aren't failures: the frame limit, or a stub
# or the game's own error stopping it, as gdl.nro would on the console.
PC64_FRAMES = 600
PC64_STOPS = {0: "frame limit", 70: "missing function", 71: "fatal error", 72: "file error"}


def find_disc():
    """The player's extracted disc: $GDL_DISC_DIR, else assets/disc here or in
    the main checkout (worktrees share it; nothing is copied)."""
    cands = [os.environ.get("GDL_DISC_DIR"), os.path.join(ROOT, "assets", "disc")]
    p = run([GIT, "-C", ROOT, "rev-parse", "--path-format=absolute", "--git-common-dir"],
            env=git_env())
    if p.returncode == 0 and p.stdout.strip():
        cands.append(os.path.join(os.path.dirname(p.stdout.strip().splitlines()[-1]), "assets", "disc"))
    for d in cands:
        if d and any(os.path.isfile(os.path.join(d, n)) for n in ("default.xbe", "Default.xbe")):
            return d
    return None


# Configured into every game build CI makes for a platform that ships
# (src/update/CMakeLists.txt): a build that would have no HTTP fails its
# configure instead of shipping with no reports, codes, sync or updates.
REQUIRE_HTTP = ["-DGDL_REQUIRE_HTTP=ON"]


def net_check(exe, what):
    """The game's own online features (tools/scripts/netcheck.py, docs/report.md,
    "Tests"): exe sends a report, makes and redeems a one-off code, pushes,
    pulls and pairs a sync key, and checks the release feed, against local
    mocks of the report service and the feed. No disc. About 2 s."""
    p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "netcheck.py"), "--exe", exe,
             "--work", os.path.join(os.path.dirname(exe), "netcheck")])
    if p.returncode:
        fails = [l[5:] for l in (p.stdout or "").splitlines() if l.startswith("FAIL ")]
        return "%s net check: %s" % (what, "; ".join(fails) if fails else "netcheck.py failed: see ci.log")
    return None


def step_pc64():
    """The Switch's game build for 64-bit Windows (GDL_GAME_C, docs/pc64.md):
    the decomp's C, stubs and src/game over the PC platform layer, in
    build/ci-pc64, which must have HTTP (REQUIRE_HTTP) and reach the mock
    report service and feed (net_check). With the disc, a headless fixed-clock run of up to
    PC64_FRAMES frames that must end the way gdl.nro would, not in a crash,
    a hang or the watchdog."""
    if not WINDOWS:
        return "skipped (Windows only)"
    b = Build("x64")
    b.cmake = find_cmake(b.instances)
    if not b.cmake:
        return "no usable cmake (set CMAKE)"
    out = os.path.join(ROOT, "build", "ci-pc64")
    if run([b.cmake, "-S", ROOT, "-B", out] + b.configure_args() + ["-DGDL_GAME_C=ON"] + REQUIRE_HTTP
           + DECOMP_ARGS).returncode:
        return "configure failed"
    if run([b.cmake, "--build", out, "--config", CONFIG, "--parallel", "4", "--target", "gdl",
            "gdl_game_link", "--", "/v:minimal", "/nologo"]).returncode:
        return "build failed"
    why = net_check(os.path.join(out, CONFIG, "gdl.exe"), "pc64")  # WinHTTP
    if why:
        return why
    disc = find_disc()
    if not disc:
        log("pc64: no extracted disc; built, not run")
        return None
    why = fight_check(os.path.join(out, CONFIG, "gdl.exe"), disc, os.path.join(out, "fighthash"))
    if why:
        return why
    work = os.path.join(out, "run")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    env = dict(os.environ, GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_FRAMES=str(PC64_FRAMES),
               GDL_WATCHDOG="30", GDL_LOG=os.path.join(work, "gdl.log"))
    log("$ gdl.exe (pc64, in %s)" % work)
    try:
        p = subprocess.run([os.path.join(out, CONFIG, "gdl.exe")], cwd=work, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180, **NOWINDOW)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        rc = None
    try:
        with open(os.path.join(work, "gdl.log"), encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        text = ""
    log(text)
    if rc is None:
        return "gdl.exe (pc64) hung for 180 s"
    if "gdl: starting the game" not in text:
        return "gdl.exe (pc64) did not start the game (exit %d)" % rc
    if rc not in PC64_STOPS:
        why = re.search(r"gdl: crash: .*|gdl: watchdog: no new frame.*", text)
        return "gdl.exe (pc64) exit 0x%X: %s" % (rc & 0xFFFFFFFF, why.group(0) if why else "see ci.log")
    m = re.search(r"gdl: missing function (\S+)", text)
    frames = re.findall(r"gdl: frame (\d+)", text)
    log("pc64: stopped on %s%s after %s frames" % (PC64_STOPS[rc], " " + m.group(1) if m and rc == 70
                                                 else "", frames[-1] if frames else "under 600"))
    # Every value the run-time data fill (GDL_DATA_AT_RUNTIME) would store
    # must be the one this build compiled in.
    env = dict(env, GDL_DATA_VERIFY="1", GDL_LOG=os.path.join(work, "verify.log"))
    log("$ gdl.exe GDL_DATA_VERIFY=1 (pc64)")
    try:
        p = subprocess.run([os.path.join(out, CONFIG, "gdl.exe")], cwd=work, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120, **NOWINDOW)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        return "gdl.exe GDL_DATA_VERIFY=1 (pc64) hung"
    try:
        with open(os.path.join(work, "verify.log"), encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        text = ""
    m = re.search(r"gdl: data: verify: (\d+) values in (\d+) units, (\d+) differ from the build, "
                  r"(\d+) don't fit", text)
    log(m.group(0) if m else text[-2000:])
    if rc != 0 or not m or int(m.group(1)) == 0:
        return "GDL_DATA_VERIFY failed (exit %d): see ci.log" % rc
    return None


def menu_fit_check(exe, disc, work):
    """GDL_MENU_FIT: the game, headless, measures every line its option
    menus can show against the scroll on frame 60 (the font is loaded by
    then) and exits 1 on an overflow, which it prints. None if all fit."""
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "user"))
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", GDL_HEADLESS="1",
               GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_MENU_FIT="60", GDL_FRAMES="600", GDL_WATCHDOG="30",
               GDL_USER_DIR=os.path.join(work, "user"))
    log("$ gdl GDL_MENU_FIT=60 (in %s)" % work)
    try:
        p = subprocess.run([exe], cwd=work, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=120, text=True, errors="replace")
    except subprocess.TimeoutExpired:
        return "menu fit check hung for 120 s"
    lines = [l for l in p.stdout.splitlines() if l.startswith("gdl: menu fit: ")]
    log("\n".join(lines))
    shutil.rmtree(work, ignore_errors=True)
    if not any("lines measured" in l for l in lines):
        return "menu fit check didn't run (exit %d): see ci.log" % p.returncode
    if p.returncode:
        over = [l[len("gdl: menu fit: "):] for l in lines if "lines measured" not in l]
        return "menu text past the scroll: " + "; ".join(over[:3])
    return None


def step_mac():
    """The game build for arm64 macOS (GDL_GAME_C, docs/macos.md) in
    build/ci-mac: build (the generated sources first, then nothing left
    stale after it), with HTTP (REQUIRE_HTTP), ctest, no new call with no
    prototype in the game's C (decl_check.py), the net check
    (net_check), with the disc a headless run of up to
    PC64_FRAMES frames that must end as pc64's does (offscreen video: no
    window) and every menu line inside the scroll (menu_fit_check), then package_macos.py's app, signed ad hoc and verified. The
    launcher's carried upscaler models run on the macOS upscaler too."""
    if not MAC:
        return "skipped (macOS only)"
    cmake = find_cmake([])
    if not cmake:
        return "no usable cmake (set CMAKE)"
    out = os.path.join(ROOT, "build", "ci-mac")
    gen = ["-G", "Ninja"] if shutil.which("ninja") else []
    if run([cmake, "-S", ROOT, "-B", out] + gen + ["-DCMAKE_BUILD_TYPE=" + CONFIG, "-DGDL_GAME_C=ON",
            "-DGDL_DATA_AT_RUNTIME=ON", "-DGDL_FETCH_SDL2=ON", "-DPython3_EXECUTABLE=" + sys.executable]
           + REQUIRE_HTTP + DECOMP_ARGS).returncode:
        return "configure failed"
    # The generated sources first, in a build of their own: Ninja decides
    # what is stale before a build starts, so a unit gen_game.py rewrites
    # in the same build (a patches.txt change) kept its old object until
    # the next one. Then the build, after which nothing may be left to do.
    if run([cmake, "--build", out, "--target", "gdl_gen"]).returncode:
        return "build failed (gdl_gen)"
    if run([cmake, "--build", out, "--parallel"]).returncode:
        return "build failed"
    if gen:
        # A dry run always predicts the generator's declared byproduct
        # (datarun_table.c) and the link after it; any other compile is a
        # stale object.
        left = [l for l in run(["ninja", "-C", out, "-n"]).stdout.splitlines()
                if re.search(r"\] Building", l) and "datarun_table" not in l]
        if left:
            return "the build left stale objects (%d to build again, e.g. %s): see ci.log" % (
                len(left), left[0].split("] ", 1)[-1])
    ctest = shutil.which("ctest", path=os.path.dirname(cmake)) or shutil.which("ctest") or "ctest"
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen")
    if run([ctest, "--test-dir", out, "--output-on-failure", "--timeout", "300"], env=env).returncode:
        return "ctest failed"
    # Calls with no prototype in the game's C (the decomp's MSVC-only
    # declarations): a float passed as a double broke enemy hits (#348).
    if gen:
        p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "decl_check.py"), "--build", out])
        if p.returncode:
            fails = [l[5:] for l in (p.stdout or "").splitlines() if l.startswith("FAIL ")]
            return "undeclared calls: " + ("; ".join(fails) if fails else "decl_check.py failed: see ci.log")
    else:
        log("mac: no Ninja; the undeclared-call check needs its compile database, skipped")
    why = net_check(os.path.join(out, "gdl"), "mac")  # libcurl
    if why:
        return why
    # The macOS upscaler (realesrgan-ncnn-vulkan 20220424) loads the models
    # the launcher carries (launcher/models): the launcher fetches it into
    # a cache once, then upscales a test picture with each.
    p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "upscaler_check.py"), "--launcher",
             os.path.join(out, "gdl-launcher")])
    if p.returncode == 3:
        log("mac: upscaler check skipped (no upscaler download)")
    elif p.returncode:
        return "upscaler_check.py failed: see ci.log"
    disc = find_disc()
    if disc:
        work = os.path.join(out, "run")
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(os.path.join(work, "user"))
        env = dict(env, GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_FRAMES=str(PC64_FRAMES), GDL_WATCHDOG="30",
                   GDL_USER_DIR=os.path.join(work, "user"), GDL_LOG=os.path.join(work, "gdl.log"))
        log("$ gdl (mac, in %s)" % work)
        try:
            rc = subprocess.run([os.path.join(out, "gdl")], cwd=work, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=180).returncode
        except subprocess.TimeoutExpired:
            return "gdl (mac) hung for 180 s"
        try:
            with open(os.path.join(work, "gdl.log"), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            text = ""
        log(text)
        if "gdl: starting the game" not in text:
            return "gdl (mac) did not start the game (exit %d)" % rc
        if rc not in PC64_STOPS:
            why = re.search(r"gdl: crash: .*|gdl: watchdog: no new frame.*", text)
            return "gdl (mac) exit %d: %s" % (rc, why.group(0) if why else "see ci.log")
        frames = re.findall(r"gdl: frame (\d+)", text)
        log("mac: stopped on %s after %s frames" % (PC64_STOPS[rc], frames[-1] if frames else "under 600"))
        # Every menu line against the scroll, in the game's own font, at
        # each aspect (src/game/menu_fit.c).
        why = menu_fit_check(os.path.join(out, "gdl"), disc, os.path.join(out, "menu-fit"))
        if why:
            return why
        # Live input: virtual pads and keys against a pad script.
        p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "vpad_check.py"), "--exe",
                 os.path.join(out, "gdl"), "--disc", disc, "--work", os.path.join(out, "vpad-check")])
        shutil.rmtree(os.path.join(out, "vpad-check"), ignore_errors=True)
        if p.returncode:
            return "vpad_check.py failed: see ci.log"
    else:
        log("mac: no extracted disc; built and tested, not run")
    dist = os.path.join(out, "dist")
    p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "package_macos.py"), "--build", out,
             "--out", dist])
    if p.returncode:
        return "package_macos.py failed: see ci.log"
    # The updater on that app against the mock feed, headless.
    p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "update_e2e_mac.py"), "--app",
             os.path.join(dist, "Legacy Unbound.app"), "--work", os.path.join(out, "update-e2e")])
    shutil.rmtree(os.path.join(out, "update-e2e"), ignore_errors=True)
    if p.returncode:
        return "update_e2e_mac.py failed: see ci.log"
    shutil.rmtree(dist, ignore_errors=True)
    return None


# The game build each machine's state checks run on: pc64's, and on the
# Mac the arm64 game build (docs/macos.md), where STEP_HOSTS puts them.
STATE_EXE = {"pc": os.path.join(ROOT, "build", "ci-pc64", CONFIG, "gdl.exe"),
             "mac": os.path.join(ROOT, "build", "ci-mac", "gdl")}


def step_state():
    """Rollback's snapshots, waits on the sound side and rollback itself
    (netstate_sync, waits_free_check, rollback_checks, rollback_load_check,
    mesh_check, chat_check, rollback_jitter_check, migration_check, relay_rate_check,
    rollback_leave_check, best_host_check, rollback_queue_check), and first
    the game's real rules with damage on (gamecheck_check), on this
    machine's game build, with the disc. None of them is about the platform,
    so they run where STEP_HOSTS puts them."""
    exe = STATE_EXE.get(HOST)
    if not exe or not os.path.isfile(exe):
        return "no game build for the state checks (%s)" % (exe and os.path.relpath(exe, ROOT))
    disc = find_disc()
    if not disc:
        return "skipped (no extracted disc)"
    work = os.path.join(ROOT, "build", "ci-state")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    env = dict(os.environ, GDL_DISC_DIR=disc, GDL_FIXED_CLOCK="1", GDL_WATCHDOG="30")
    if HOST == "mac":
        env["SDL_VIDEODRIVER"] = "offscreen"  # no window, as the mac step's runs
    return (gamecheck_check(exe, work, env) or fight_check(exe, disc, os.path.join(work, "fighthash")) or netstate_sync(exe, work, env) or waits_free_check(exe, work, env)
            or rollback_checks(exe, work, env)
            or rollback_load_check(exe, work, env) or mesh_check(exe, work, env) or chat_check(exe, work, env)
            or rollback_jitter_check(exe, work, env) or migration_check(exe, work, env)
            or relay_rate_check(exe, work, env) or rollback_leave_check(exe, work, env)
            or rollback_drop_check(exe, work, env)
            or best_host_check(exe, work, env) or rollback_queue_check(exe, work, env))


def fight_check(exe, disc, work):
    """The same fight on every platform (tools/scripts/fighthash.py,
    docs/statehash.md "The same fight everywhere"): gamecheck's fighting
    route with damage on, a state hash every frame, 1,500 frames. Its
    digest goes in build/fight-hash.txt. About 2 s."""
    p = run([sys.executable, os.path.join(ROOT, "tools", "scripts", "fighthash.py"), "--exe", exe, "--disc", disc,
             "--work", work])
    m = re.search(r"fight-hash ([0-9a-f]{64})", p.stdout or "")
    if p.returncode or not m:
        fails = [l[5:] for l in (p.stdout or "").splitlines() if l.startswith("FAIL ")]
        return "fight hash: " + ("; ".join(fails) if fails else "fighthash.py failed: see ci.log")
    mine = m.group(1)
    with open(os.path.join(ROOT, ci_status.FIGHT_HASH), "w", encoding="ascii") as f:
        f.write(mine + "\n")
    log("fight hash: %s" % mine)
    return None


def gamecheck_check(exe, work, env):
    """The game's real rules with damage on (tools/scripts/gamecheck.py,
    docs/statehash.md, "Real rules"): every other state check sets
    GDL_NO_DAMAGE=1. Into A1, 2,400 frames each: one player standing still
    (enemies attack, hit and hurt player 1, who dies and is put back in
    play), one fighting (the player's blows land, enemies hit back), one
    walking to a gem (the pickups count and the crystals go up), whose
    save, and one in v0.9.5's format, the game reads back after a
    relaunch. Then the check's own check: with GDL_NO_DAMAGE=1, idle and
    fight must fail on player 1's damage. About 6 s on the Mac."""
    script = os.path.join(ROOT, "tools", "scripts", "gamecheck.py")
    p = run([sys.executable, script, "--exe", exe, "--disc", env["GDL_DISC_DIR"], "--work",
             os.path.join(work, "gamecheck")])
    if p.returncode:
        fails = [l[5:] for l in (p.stdout or "").splitlines() if l.startswith("FAIL ")]
        return "game rules: " + ("; ".join(fails) if fails else "gamecheck.py failed: see ci.log")
    p = run([sys.executable, script, "--exe", exe, "--disc", env["GDL_DISC_DIR"], "--no-damage", "--work",
             os.path.join(work, "gamecheck-nodamage")])
    if p.returncode:
        return "game rules: with damage off the check still passed (gamecheck.py --no-damage): see ci.log"
    return None


def step_android():
    """The Android app (docs/android.md, "CI"): the debug APK
    (android.py build), then on a headless emulator of its own
    (android_ci.py: the gdl35 AVD, its own port, shut down at the end, a
    device also on adb never touched) the game's online features through
    Android's HTTP against the mocks here (netcheck.py --android) and,
    with the disc, Home and back and the screen off and on, three times
    each (android_lifecycle.py: the game backgrounds and comes back, its
    frames go on and its picture isn't black), and gamecheck.py's fighting
    run with damage on, and back to the start screen after a netplay
    session (android_netplay_restart.py, the host build/ci-mac/gdl, joined
    through the emulator's alias for the Mac, 10.0.2.2, or
    GDL_ANDROID_EMU_HOST). About
    6 min warm. Skipped
    without the Android SDK's emulator."""
    if not MAC:
        return "skipped (macOS only)"
    sdk = next((d for d in (os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT"),
                            os.path.expanduser("~/Library/Android/sdk"), "/opt/homebrew/share/android-commandlinetools")
                if d and os.path.isfile(os.path.join(d, "emulator", "emulator"))), None)
    if not sdk:
        return "skipped (no Android SDK with the emulator; docs/android.md)"
    scripts = os.path.join(ROOT, "tools", "scripts")
    if run([sys.executable, os.path.join(scripts, "android.py"), "build"]).returncode:
        return "android.py build failed: see ci.log"
    # The emulator's own alias for the Mac (Android's emulator networking).
    emu_host = os.environ.get("GDL_ANDROID_EMU_HOST") or "10.0.2.2"
    p = run([sys.executable, os.path.join(scripts, "android_ci.py"), "--work",
             os.path.join(ROOT, "build", "android-ci"), "--host-exe", os.path.join(ROOT, "build", "ci-mac", "gdl"),
             "--emu-host", emu_host])
    if p.returncode:
        fails = [l[5:] for l in (p.stdout or "").splitlines() if l.startswith("FAIL ")]
        return "android: " + ("; ".join(dict.fromkeys(fails)) if fails else "android_ci.py failed: see ci.log")
    return None


def relay_rate_check(exe, work, env):
    """A four-player online game relayed through the server (docs/online.md,
    net.c's relay pacing): a local gdl-relay built from server/ at the live
    server's limits (its defaults: 200 packets a second from each member,
    past a burst of 400), every console GDL_NET_RELAY_ONLY=1, paced, 900
    frames. The relay must drop nothing over an address's packet rate (the
    host's 8 ms resends to three joiners used to lose thousands), and the
    four consoles' state hashes must agree. Skipped without Go. About 45 s."""
    go = find_go()
    if not go:
        log("relay rate: skipped (no Go toolchain)")
        return None
    relay = os.path.join(work, "gdl-relay" + (".exe" if WINDOWS else ""))
    if run([go, "build", "-o", relay, "."], cwd=os.path.join(ROOT, "server")).returncode:
        return "relay rate: go build of the relay failed"
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    each = "GDL_NET_RELAY_ONLY=1,GDL_NET_PACE=1"
    p = run([sys.executable, net, "ci-relay-rate", "--online", "--joiners", "3", "--frames", "900", "--no-ref",
             "--exe", exe, "--disc", env["GDL_DISC_DIR"], "--relay", relay, "--relay-log-every", "1s",
             "--timeout", "180", "--pad", os.path.join(scripts, "four_players_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt"), "--pad", os.path.join(scripts, "net_join_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt"), "--host-extra", each, "--join-extra", each,
             "--join2-extra", each, "--join3-extra", each])
    runs = os.path.join(ROOT, "scratch", "runs", "ci-relay-rate")
    try:
        with open(os.path.join(runs, "relay.log"), encoding="utf-8", errors="replace") as f:
            counts = re.findall(r"(\d+) packets relayed .*?(\d+) over an address's packet rate", f.read())
    except OSError:
        return "relay rate: the session left no relay log"
    if not counts or int(counts[-1][0]) < 1000:
        return "relay rate: the relay relayed too little (%s)" % (counts[-1][0] if counts else "no counts")
    if int(counts[-1][1]):
        return "relay rate: the relay dropped %s packets over an address's packet rate" % counts[-1][1]
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    for who in ("join1", "join2", "join3"):
        try:
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            return "relay rate: the session left no %s log" % who
        if "GDL_NET_TEST_ID" in text:
            return "relay rate: a joiner reached another test run's host (%s)" % who
        if "relayed through the server" not in text:
            return "relay rate: %s's link wasn't relayed" % who
        p = run([sys.executable, check, os.path.join(runs, "host", "statehash.txt"),
                 os.path.join(runs, who, "statehash.txt"), "--skip-last", "60"])
        if p.returncode != 0:
            return "relay rate: the host's and %s's state hashes differ" % who
    log("relay rate: %s packets relayed, none over an address's packet rate" % counts[-1][0])
    return None


def best_host_check(exe, work, env):
    """Best connection hosts (docs/netplay.md, "Host migration"): three
    consoles on a LAN started straight into a level (S3, no menu to hand
    over at), unpaced, 2,000 frames; the host counts its link to player 3
    150 ms slower (GDL_NET_BEST_TEST) and holds 3 s. It must hand its place
    to player 2 at a load (rollback's barrier), play on as player 1, and
    every console's state hashes must be the same. Twice: as is, and with
    player 3's network cut 3.3 s at frame 60, so that it thinks the host
    silent, starts a takeover and calls it off when the host is back; the
    handover must then find every player still in (none "out")."""
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    diff = os.path.join(scripts, "statehash_diff.py")
    level = "GDL_START_WAVE=0xc02,GDL_NO_DAMAGE=1"
    for name, join2 in (("ci-best", level), ("ci-best-cut", level + ",GDL_NET_CUT=60:3300")):
        what = "best host" if name == "ci-best" else "best host (a false silence first)"
        run([sys.executable, net, name, "--frames", "2000", "--no-ref", "--joiners", "2", "--exe", exe,
             "--disc", env["GDL_DISC_DIR"], "--timeout", "180",
             "--host-extra", level + ",GDL_NET_BEST_HOST=1,GDL_NET_BEST_HOLD=3,GDL_NET_BEST_TEST=3:150",
             "--join-extra", level, "--join2-extra", join2,
             "--pad", os.path.join(scripts, "four_players_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt")])
        runs = os.path.join(ROOT, "scratch", "runs", name)
        logs = {}
        for who in ("host", "join1", "join2"):
            try:
                with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                    logs[who] = f.read()
            except OSError:
                return "%s: the session left no %s log" % (what, who)
        if "GDL_NET_TEST_ID" in logs["host"]:
            return "%s: a joiner reached another test run's host" % what
        if ("handing the host's place to player 2" not in logs["host"]
                or "this console plays on as player 1" not in logs["host"]):
            return "%s: the host never handed its place to player 2" % what
        if "merged history forked" in logs["host"] + logs["join1"] + logs["join2"]:
            return "%s: a console merged frames another had final otherwise" % what
        if name == "ci-best-cut":
            if "no new host after all" not in logs["join2"]:
                return "%s: player 3 never called its takeover off" % what
            if re.search(r"player \d is out", logs["join1"] + logs["join2"]):
                return "%s: the handover left a player out" % what
        for a, b in (("host", "join1"), ("host", "join2"), ("join1", "join2")):
            p = run([sys.executable, diff, os.path.join(runs, a, "statehash.txt"),
                     os.path.join(runs, b, "statehash.txt"), "--upto", "1940"])
            if p.returncode != 0 or "MATCH" not in (p.stdout or ""):
                return "%s: %s and %s's state hashes differ" % (what, a, b)
            # All the way: a console the session ended early on matches the
            # others up to there only.
            span = re.search(r"frames in common, \d+ to (\d+)", p.stdout or "")
            if not span or int(span.group(1)) < 1900:
                return "%s: %s and %s ran together only to frame %s" % (what, a, b,
                                                                       span.group(1) if span else "?")
    return None


def migration_check(exe, work, env):
    """Host migration (docs/netplay.md): a host and two joiners on a LAN,
    unpaced, 2,000 frames; the host leaves at frame 1,000. Player 2 takes
    its place, player 3 follows it, the two play on with the same state
    hashes, and both match the host's up to its leaving."""
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    diff = os.path.join(scripts, "statehash_diff.py")
    run([sys.executable, net, "ci-migrate", "--frames", "2000", "--no-ref", "--joiners", "2", "--exe", exe,
         "--disc", env["GDL_DISC_DIR"], "--timeout", "180", "--host-extra", "GDL_NET_LEAVE_AT=1000",
         "--pad", os.path.join(scripts, "four_players_pad.txt"),
         "--pad", os.path.join(scripts, "net_join_pad.txt"),
         "--pad", os.path.join(scripts, "net_join_pad.txt")])
    runs = os.path.join(ROOT, "scratch", "runs", "ci-migrate")
    logs = {}
    for who in ("join1", "join2"):
        try:
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                logs[who] = f.read()
        except OSError:
            return "migration: the session left no %s log" % who
        if "GDL_NET_TEST_ID" in logs[who]:
            return "migration: a joiner reached another test run's host (%s)" % who
        if "came apart" in logs[who]:
            return "migration: the players left came apart (%s)" % who
    # Exactly one joiner took the host's place, and the other followed it
    # (which joiner is player 2 depends on which one the host let in first).
    took = [w for w in logs if re.search(r"this console \(player \d\) is the host now, term 1", logs[w])]
    if len(took) != 1:
        return "migration: %d joiners took the host's place (want 1)" % len(took)
    n = re.search(r"this console \(player (\d)\) is the host now, term 1", logs[took[0]]).group(1)
    other = "join2" if took[0] == "join1" else "join1"
    if n != "2" or "player %s is the host now (term 1)" % n not in logs[other]:
        return "migration: player 2 didn't take the host's place, or %s didn't follow it" % other
    for a, b, upto in (("join1", "join2", "1940"), ("host", "join1", "990"), ("host", "join2", "990")):
        p = run([sys.executable, diff, os.path.join(runs, a, "statehash.txt"), os.path.join(runs, b, "statehash.txt"),
                 "--upto", upto])
        if p.returncode != 0 or "MATCH" not in (p.stdout or ""):
            return "migration: %s and %s's state hashes differ" % (a, b)
    return None


def mesh_check(exe, work, env):
    """The mesh (docs/netplay.md): three consoles in a LAN session, unpaced,
    900 frames: each joiner hears the other's own pads before the host's
    merged pads, and every console's state hashes are the same."""
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    p = run([sys.executable, net, "ci-mesh", "--frames", "900", "--no-ref", "--joiners", "2", "--exe", exe,
             "--disc", env["GDL_DISC_DIR"], "--timeout", "120",
             "--pad", os.path.join(scripts, "four_players_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt"),
             "--pad", os.path.join(scripts, "net_join_pad.txt")])
    runs = os.path.join(ROOT, "scratch", "runs", "ci-mesh")
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    for who in ("join1", "join2"):
        try:
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            return "mesh: the three-console session left no %s log" % who
        if "GDL_NET_TEST_ID" in text:
            return "mesh: a joiner reached another test run's host (%s)" % who
        m = re.search(r"mesh: player \d: \d+ packets heard.*came before the merged pads for (\d+) frames", text)
        if not m or int(m.group(1)) < 600:
            return "mesh: %s didn't hear the other joiner's pads before the host's" % who
        p = run([sys.executable, check, os.path.join(runs, "host", "statehash.txt"),
                 os.path.join(runs, who, "statehash.txt"), "--skip-last", "60"])
        if p.returncode != 0:
            return "mesh: the host's and %s's state hashes differ" % who
    return None


def chat_check(exe, work, env):
    """Quick chat (docs/netplay.md): three consoles in a LAN session, unpaced,
    each player says one phrase (GDL_NET_CHAT_AT); every console shows all
    three once, and the game is the same on every console and as a
    one-console run of the same pads with no chat at all (the reference)."""
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    run([sys.executable, net, "ci-chat", "--frames", "900", "--joiners", "2", "--exe", exe,
         "--disc", env["GDL_DISC_DIR"], "--timeout", "180",
         "--host-extra", "GDL_NET_CHAT_AT=300:4", "--join-extra", "GDL_NET_CHAT_AT=350:0",
         "--join2-extra", "GDL_NET_CHAT_AT=400:2",
         "--pad", os.path.join(scripts, "four_players_pad.txt"),
         "--pad", os.path.join(scripts, "net_join_pad.txt"),
         "--pad", os.path.join(scripts, "net_join_pad.txt")])
    runs = os.path.join(ROOT, "scratch", "runs", "ci-chat")
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    want = ("player 1: Good game", "player 2: Need food!", "player 3: Wait for me")
    for who in ("host", "join1", "join2"):
        try:
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            return "chat: the three-console session left no %s log" % who
        if "GDL_NET_TEST_ID" in text:
            return "chat: a joiner reached another test run's host (%s)" % who
        for w in want:
            n = text.count("quick chat: " + w)
            if n != 1:
                return "chat: %s showed \"%s\" %d times (once wanted)" % (who, w, n)
    for a, b in (("host", "join1"), ("host", "join2"), ("host", "ref")):
        p = run([sys.executable, check, os.path.join(runs, a, "statehash.txt"),
                 os.path.join(runs, b, "statehash.txt"), "--skip-last", "60"])
        if p.returncode != 0:
            return "chat: the %s's and %s's state hashes differ" % (a, b)
    return None


ROLLBACK_RTT = 100   # ms, the proxy's round trip in the paced session


def rollback_checks(exe, work, env):
    """Rollback (src/game/rollback.c, docs/rollback.md), always on in a
    session:
    1. one process, the remote players' pads 3 frames late (jitter 1), 1,300
       frames into A1: every frame's final state hash as a run without
       rollback's; and 1,000 frames into the Cemetery (no jitter) with the
       remote players moving, the particle systems hashed too;
    2. two processes in a LAN session at 100 ms round trip (netrun.py,
       badnet.py), paced, into A1: rollback in the session, frames rolled
       back, the delay never raised, no desync, the host's and the
       joiner's final hashes the same, and both the one-console
       reference's;
    3. a joiner with the test setting GDL_ROLLBACK=0: refused by name, no
       lockstep session."""
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    # 1 in A1 (the remote players still once in), and in the Cemetery with
    # the remote players walking and swinging (rollbacks every few frames by
    # the torches): with the particle systems in the hash (psN=), which
    # replays must age as a drawn frame does.
    for scene, pad, wave, frames, sim in (
            ("", "four_players_a1_pad.txt", "0x100", "1300", "3:1"),
            ("-g3", "rollback_psys_g3_pad.txt", "0x702", "1000", "3:0")):
        hashes = []
        for tag, extra in (("ref", {}), ("sim", {"GDL_ROLLBACK_SIM": sim})):
            tag += scene
            sh = os.path.join(work, "rollback-%s.txt" % tag)
            user = os.path.join(work, "rollback-user-" + tag)
            os.makedirs(user, exist_ok=True)
            e = dict(env, GDL_LOG=os.path.join(work, "rollback-%s.log" % tag), GDL_FRAMES=frames,
                     GDL_PAD_SCRIPT=os.path.join(ROOT, "tools", "scripts", pad),
                     GDL_START_WAVE=wave, GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0",
                     GDL_WAITS_FREE="1", GDL_STATEHASH=sh, GDL_STATEHASH_EVERY="1", GDL_STATEHASH_PSYS="1",
                     GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", GDL_INTERPOLATE="0", GDL_USER_DIR=user, **extra)
            e.pop("GDL_DATA_VERIFY", None)
            log("$ gdl rollback %s (state)" % tag)
            try:
                p = subprocess.run([exe], cwd=work, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   timeout=300, **NOWINDOW)
            except subprocess.TimeoutExpired:
                return "gdl rollback %s (state) hung" % tag
            if p.returncode != 0:
                return "gdl rollback %s (state) exit %d" % (tag, p.returncode)
            hashes.append(sh)
        p = run([sys.executable, check, hashes[0], hashes[1], "--skip-last", "8"])
        if p.returncode != 0:
            return "rollback: the simulated session's state%s came apart from a run without rollback" % (
                " (the Cemetery, particles in the hash)" if scene else "")
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    # Paced as a real session, into A1 (a load): the delay stays at
    # rollback's (the pings' less the window, at least 2; a load's waits
    # raise nothing) and frames do roll back.
    paced = "GDL_START_WAVE=0x100,GDL_NO_DAMAGE=1,GDL_NET_PACE=1"
    disc = ["--disc", env["GDL_DISC_DIR"]]
    runs = os.path.join(ROOT, "scratch", "runs", "ci-rollback")

    # The host leaves the whole window to rollback, as before the delay
    # began to trade for fewer corrections (docs/rollback.md, "Input
    # delay"): at 100 ms the new pick's 3 frames would leave the joiner
    # almost nothing to go back for, and this session checks the go-backs.
    cover = ",GDL_NET_ROLLBACK_COVER=4"

    def session():
        p = run([sys.executable, net, "ci-rollback", "--frames", "1500", "--exe", exe] + disc + [
                 "--proxy", "--rtt %d --jitter 5" % ROLLBACK_RTT, "--host-extra", paced + cover,
                 "--join-extra", paced])
        compared = p.stdout
        raised = False
        for who in ("host", "join1"):
            try:
                with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                    text = f.read()
            except OSError:
                return "rollback: the two-console session left no %s log" % who
            if "GDL_NET_TEST_ID" in text:
                return "rollback: the joiner reached another test run's host (%s)" % who
            if "came apart" in text or re.search(r"rollback: [0-9]+ rollbacks .*, [1-9][0-9]* lost; depth", text):
                return "rollback: the two-console session came apart (%s)" % who
            raised = raised or "the delay is now" in text
        # The two consoles' games are the same in every run.
        p = run([sys.executable, check, os.path.join(runs, "host", "statehash.txt"),
                 os.path.join(runs, "join1", "statehash.txt"), "--skip-last", "60"])
        if p.returncode != 0:
            return "rollback: the two consoles' final state hashes differ"
        # The one-console reference of the same pads at the session's delay,
        # sim settings and free waits (netrun.py): the session's game, frame
        # for frame. netrun.py makes it at the delay the session started
        # with, so a session whose delay was raised mid-run (a loaded
        # machine) can't match it: that run goes to the retry below instead
        # of failing here. Every other run must match it exactly.
        if not raised:
            for pair in ("host vs ref", "join1 vs ref"):
                if not re.search(r"^%s: MATCH" % pair, compared, re.M):
                    return "rollback: the two-console session isn't the one-console reference (%s)" % pair
        for who in ("host", "join1"):
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                text = f.read()
            if "rollback in this session" not in text:
                return "rollback: the two-console session didn't run rollback (%s)" % who
            if raised:
                # A raised delay covers the round trip, so the run may not
                # have rolled back at all: the retry decides.
                continue
            m = re.search(r"rollback: ([0-9]+) rollbacks", text)
            # The joiner predicts the host's busy pad script and must have gone
            # back; the host, predicting a joiner that mostly stands, may not.
            if not m or (who == "join1" and int(m.group(1)) == 0):
                # A delay chosen from pings far over the proxy's covers the
                # round trip: a run whose timers wake late (a throttled
                # LaunchAgent, tools/scripts/ci_runner_launchd.py).
                t = re.search(r"round trip ([0-9]+) ms", text)
                return "rollback: the two-console session at %d ms never rolled back (%s; pings %s ms)" % (
                    ROLLBACK_RTT, who, t.group(1) if t else "?")
        return "raised" if raised else None

    # The delay check is the one that needs the machine to keep pace: a
    # session whose own pings measure far more than the proxy's 100 ms ran
    # on a starved machine (other builds), so its delay says nothing about
    # rollback. Such a run is run again once; a correct one never is.
    for attempt in (1, 2):
        why = session()
        if why is None:
            break
        if why != "raised":
            return why
        with open(os.path.join(runs, "host", "gdl.log"), encoding="utf-8", errors="replace") as f:
            m = re.search(r"slowest round trip, player \d+'s, (\d+) ms", f.read())
        rtt = int(m.group(1)) if m else 0
        if rtt <= 2 * ROLLBACK_RTT:
            return "rollback: the two-console session raised its delay past rollback's (host)"
        log("rollback: the session measured %d ms at %d ms (a loaded machine); %s" % (
            rtt, ROLLBACK_RTT, "running it again" if attempt == 1 else "giving up"))
    else:
        return ("rollback: the machine was too loaded for the paced session (its pings measured %d ms "
                "at %d ms, twice)" % (rtt, ROLLBACK_RTT))
    # 3. A joiner without rollback (GDL_ROLLBACK=0, a test setting): refused
    # by name; a session never falls back to lockstep. No reference: no
    # game starts, so there is no session to compare one with.
    p = run([sys.executable, net, "ci-rollback-mixed", "--frames", "300", "--no-ref", "--exe", exe] + disc
            + ["--timeout", "40", "--join-extra", "GDL_ROLLBACK=0"])
    runs = os.path.join(ROOT, "scratch", "runs", "ci-rollback-mixed")
    try:
        with open(os.path.join(runs, "join1", "gdl.log"), encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        return "rollback: the mixed session left no joiner log"
    if "GDL_ROLLBACK=1, this console GDL_ROLLBACK=0" not in text or "netplay off" not in text:
        return "rollback: a joiner without rollback wasn't refused by name"
    if "the game starts" in text:
        return "rollback: a joiner without rollback was let into a game"
    return None


# The rollback jitter check's simulator settings: late by 3 give or take 1
# (G3 came apart from frame 911 under it before the replays' slots were
# kept), by 4 give or take 2 (stalls too), and a plain LAN's 1 frame with
# no jitter (a LAN stress session lost go-backs the same way).
ROLLBACK_JITTER_SIMS = ("3:1", "4:2", "1:0")


def rollback_jitter_check(exe, work, env):
    """Rollback under jitter with remote players that never stop
    (docs/rollback.md, "Checks"): four players into the Cemetery (G3,
    whose start room's message boxes come up during it), ports 1-3 walking
    and attacking at random from frame 820 to the end, a new pad every 2 to
    8 frames (rollback_jitter_pad.txt, gen_rollback_jitter_pad.py). Under
    each of ROLLBACK_JITTER_SIMS, 1,500 frames: every frame's final state
    hash as a run without rollback's, and rollback's summary with no lost
    go-back and no saved frame passed with its slot gone (a replay's slot
    dropped by a page found written later: how 3:1 came apart, and a sign
    of it before the hashes show it)."""
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    runs = [("ref", {})] + [("sim-" + s.replace(":", "-"), {"GDL_ROLLBACK_SIM": s}) for s in ROLLBACK_JITTER_SIMS]
    ref = None
    for tag, extra in runs:
        sh = os.path.join(work, "rbjitter-%s.txt" % tag)
        lg = os.path.join(work, "rbjitter-%s.log" % tag)
        user = os.path.join(work, "rbjitter-user-" + tag)
        os.makedirs(user, exist_ok=True)
        e = dict(env, GDL_LOG=lg, GDL_FRAMES="1500",
                 GDL_PAD_SCRIPT=os.path.join(ROOT, "tools", "scripts", "rollback_jitter_pad.txt"),
                 GDL_START_WAVE="0x702", GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0",
                 GDL_WAITS_FREE="1", GDL_STATEHASH=sh, GDL_STATEHASH_EVERY="1", GDL_HEADLESS="1",
                 SDL_AUDIODRIVER="dummy", GDL_INTERPOLATE="0", GDL_USER_DIR=user, **extra)
        e.pop("GDL_DATA_VERIFY", None)
        log("$ gdl rollback jitter %s (state)" % tag)
        t0 = time.time()
        try:
            p = subprocess.run([exe], cwd=work, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=300, **NOWINDOW)
        except subprocess.TimeoutExpired:
            return "gdl rollback jitter %s (state) hung" % tag
        if p.returncode != 0:
            return "gdl rollback jitter %s (state) exit %d" % (tag, p.returncode)
        if ref is None:
            ref = sh
            continue
        try:
            with open(lg, encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            text = ""
        m = re.search(r"rollback: ([0-9]+) rollbacks .* ([0-9]+) saved frames passed with their slot gone, "
                      r"([0-9]+) lost", text)
        if not m:
            return "rollback jitter %s: no rollback summary in the log" % tag
        log("rollback jitter %s: %s rollbacks, %s saved frames passed with their slot gone, %s lost (%.0f s)"
            % (tag, m.group(1), m.group(2), m.group(3), time.time() - t0))
        if int(m.group(1)) < 100:
            return "rollback jitter %s: only %s rollbacks (the remote players stopped?)" % (tag, m.group(1))
        if int(m.group(3)):
            return "rollback jitter %s: %s go-backs lost" % (tag, m.group(3))
        if int(m.group(2)):
            return "rollback jitter %s: %s saved frames passed with their slot gone" % (tag, m.group(2))
        # The picture smoothing (rollback_smooth.c) moves the characters as
        # they are drawn, on by default: the state check below is also its
        # check that nothing the game keeps moved with them.
        sm = re.search(r"rollback smoothing: [0-9]+ go-backs, ([0-9]+) characters slid", text)
        if not (sm and int(sm.group(1))):
            return "rollback jitter %s: no character slid into place after a go-back (the smoothing's hook gone?)" % tag
        if sm:
            log("rollback jitter %s: %s characters slid into place" % (tag, sm.group(1)))
        if run([sys.executable, check, ref, sh, "--skip-last", "8"]).returncode != 0:
            return "rollback jitter %s: the simulated session's state came apart from a run without rollback" % tag
    return None


# The rollback leave check's simulated leaves: (tag, the port that leaves,
# the sim's local port). Port 0 leaves too (after a host migration the old
# host's port goes), with port 1 the local one so port 0 is remote.
ROLLBACK_LEAVES = (("p2", 2, 0), ("p0", 0, 1))
ROLLBACK_LEAVE_AT = 1100
# The leave session's round trip, about seed 2036's slowest link (145 ms):
# a build without the presence fix was off the reference from frame 1110
# in every run at 160 ms, and the fix on it.
ROLLBACK_LEAVE_RTT = 160


def rollback_drop_check(exe, work, env):
    """A joiner goes silent and the host drops it at its timeout, rollback
    on (about 25 s). The drop's presence was found wrong at a disc seek's
    barrier, the go-back's restore seeked the open disc files back, and that
    seek's barrier went back again, until the host's stack ran out (a Mac
    host, online and on a LAN). The host must play on to its frame limit."""
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    runs = os.path.join(ROOT, "scratch", "runs", "ci-drop")
    p = run([sys.executable, net, "ci-drop", "--frames", "1500", "--joiners", "1", "--no-ref",
             "--exe", exe, "--disc", env["GDL_DISC_DIR"], "--timeout", "150",
             "--host-extra", "GDL_NET_TIMEOUT=6", "--join-extra", "GDL_NET_CUT=440:30000"])
    try:
        with open(os.path.join(runs, "host", "gdl.log"), encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        return "rollback drop: the host left no log"
    if "rollback in this session" not in text:
        return "rollback drop: the session didn't run rollback"
    if not re.search(r"player 2 dropped: nothing heard", text):
        return "rollback drop: the host never dropped the silent joiner"
    if "gdl: crash:" in text or "'host': 0" not in p.stdout:
        return "rollback drop: the host didn't play on after dropping the joiner"
    if "stop: frame limit" not in text:
        return "rollback drop: the host stopped before its frame limit"
    return None


def rollback_leave_check(exe, work, env):
    """A player leaves mid-game (docs/rollback.md, "Checks"). A frame not
    final yet runs with the last final frame's players (rollback.c's
    presence hook), and a frame that ran with a player the final frames
    don't have is put right like a wrong pad. Before that, frames ahead of
    the final ones saw a player who had left as still there (net.c's start
    mask), nothing rolled them back, and the consoles came apart (netstress
    seed 2036).
    1. The simulator (GDL_ROLLBACK_SIM=3:1), the jitter check's route in G3
       with the remote players moving, 1,500 frames: port 2 unplugged at
       ROLLBACK_LEAVE_AT, then port 0 with port 1 the local one. Every
       frame's state as a run without rollback's, presence put right at
       least once, nothing lost.
    2. Three consoles in a LAN session at ROLLBACK_LEAVE_RTT (netrun.py),
       every player moving (rollback_leave_*_pad.txt), the third console
       leaving at ROLLBACK_LEAVE_AT, every pad held round it so only a
       wrong presence sends frames back: the host and the first joiner as
       the one-console reference with port 2 unplugged where the host
       dropped it (netrun.py --ref-leave), and as each other, no desync,
       nothing lost."""
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    base = os.path.join(ROOT, "tools", "scripts", "rollback_jitter_pad.txt")
    with open(base, encoding="utf-8") as f:
        lines = f.read().splitlines()
    for tag, port, local in ROLLBACK_LEAVES:
        # The route's lines, less the leaving port's from the leave on, and
        # its unplug.
        pad = os.path.join(work, "rbleave-%s-pad.txt" % tag)
        keep = [ln for ln in lines if not (ln[:1].isdigit() and int(ln.split()[1]) == port
                                           and int(ln.split()[0]) >= ROLLBACK_LEAVE_AT)]
        keep.append("%d %d UNPLUG" % (ROLLBACK_LEAVE_AT, port))
        with open(pad, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(keep) + "\n")
        hashes = []
        for run_tag, extra in (("ref", {}), ("sim", {"GDL_ROLLBACK_SIM": "3:1",
                                                      "GDL_ROLLBACK_SIM_LOCAL": str(local)})):
            name = "rbleave-%s-%s" % (tag, run_tag)
            sh = os.path.join(work, name + ".txt")
            lg = os.path.join(work, name + ".log")
            user = os.path.join(work, name + "-user")
            os.makedirs(user, exist_ok=True)
            e = dict(env, GDL_LOG=lg, GDL_FRAMES="1500", GDL_PAD_SCRIPT=pad, GDL_START_WAVE="0x702",
                     GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0", GDL_WAITS_FREE="1",
                     GDL_STATEHASH=sh, GDL_STATEHASH_EVERY="1", GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy",
                     GDL_INTERPOLATE="0", GDL_USER_DIR=user, **extra)
            e.pop("GDL_DATA_VERIFY", None)
            log("$ gdl rollback leave %s %s (state)" % (tag, run_tag))
            try:
                p = subprocess.run([exe], cwd=work, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   timeout=300, **NOWINDOW)
            except subprocess.TimeoutExpired:
                return "gdl rollback leave %s %s (state) hung" % (tag, run_tag)
            if p.returncode != 0:
                return "gdl rollback leave %s %s (state) exit %d" % (tag, run_tag, p.returncode)
            hashes.append(sh)
            if run_tag == "sim":
                try:
                    with open(lg, encoding="utf-8", errors="replace") as f:
                        text = f.read()
                except OSError:
                    text = ""
                m = re.search(r"rollback: ([0-9]+) rollbacks .* ([0-9]+) saved frames passed with their slot gone, "
                              r"([0-9]+) lost", text)
                pm = re.search(r"rollback: presence: ([0-9]+) frames", text)
                if not m or not pm:
                    return "rollback leave %s: no rollback summary in the log" % tag
                log("rollback leave %s: %s rollbacks, presence put right in %s frames, %s lost"
                    % (tag, m.group(1), pm.group(1), m.group(3)))
                if int(m.group(3)) or int(m.group(2)):
                    return "rollback leave %s: a go-back lost or a slot gone" % tag
                if int(pm.group(1)) == 0:
                    return "rollback leave %s: the leave was never predicted wrong (no presence put right)" % tag
        if run([sys.executable, check, hashes[0], hashes[1], "--skip-last", "8"]).returncode != 0:
            return "rollback leave %s: the simulated session's state came apart from a run without rollback" % tag
    # 2. A real session: the third console leaves.
    net = os.path.join(ROOT, "tools", "scripts", "netrun.py")
    scripts = os.path.join(ROOT, "tools", "scripts")
    runs = os.path.join(ROOT, "scratch", "runs", "ci-leave")
    # Every console's sim settings alike (net_sim.c refuses others), paced as
    # a real session: unpaced, three consoles keep raising the delay. The
    # host leaves the whole window to rollback (GDL_NET_ROLLBACK_COVER=4, as
    # rollback_checks' session), so the leave lands in predicted frames.
    settings = "GDL_START_WAVE=0x100,GDL_NO_DAMAGE=1,GDL_NET_PACE=1"
    for attempt in (1, 2):
        p = run([sys.executable, net, "ci-leave", "--frames", "1500", "--ref-leave", "2", "--joiners", "2",
                 "--exe", exe, "--disc", env["GDL_DISC_DIR"], "--timeout", "150",
                 "--proxy", "--rtt %d --jitter 10" % ROLLBACK_LEAVE_RTT,
                 "--host-extra", settings + ",GDL_NET_ROLLBACK_COVER=4", "--join-extra", settings,
                 "--join2-extra", settings + ",GDL_NET_LEAVE_AT=%d" % ROLLBACK_LEAVE_AT,
                 "--pad", os.path.join(scripts, "rollback_leave_host_pad.txt"),
                 "--pad", os.path.join(scripts, "rollback_leave_join1_pad.txt"),
                 "--pad", os.path.join(scripts, "rollback_leave_join2_pad.txt")])
        # The one-console reference, port 2 unplugged where the host dropped
        # it (netrun.py --ref-leave): every leave run was off it before the
        # fix, while the consoles split from each other only some of the
        # time. The reference is built from the session's first delay, so a
        # run whose delay was raised mid-way (a loaded machine) runs again
        # once, as rollback_checks' session does.
        off = [pair for pair in ("host vs ref", "join1 vs ref") if not re.search(r"^%s: MATCH" % pair, p.stdout, re.M)]
        if not off:
            break
        try:
            with open(os.path.join(runs, "host", "gdl.log"), encoding="utf-8", errors="replace") as f:
                raised = "the delay is now" in f.read()
        except OSError:
            raised = False
        if not raised or attempt == 2:
            return "rollback leave: the session isn't the one-console reference after the leave (%s)%s" % (
                off[0], ", its delay raised twice" if raised else "")
        log("rollback leave: the session's delay was raised mid-run; running it again")
    texts = {}
    for who in ("host", "join1", "join2"):
        try:
            with open(os.path.join(runs, who, "gdl.log"), encoding="utf-8", errors="replace") as f:
                texts[who] = f.read()
        except OSError:
            return "rollback leave: the three-console session left no %s log" % who
        if "GDL_NET_TEST_ID" in texts[who]:
            return "rollback leave: a joiner reached another test run's host (%s)" % who
    if not re.search(r"player 3 (left|dropped out)", texts["host"]):
        return "rollback leave: the third console never left"
    for who in ("host", "join1"):
        text = texts[who]
        if "DESYNC" in text or "came apart" in text or re.search(
                r"rollback: [0-9]+ rollbacks .*, [1-9][0-9]* lost; depth", text):
            return "rollback leave: the session came apart after the leave (%s)" % who
        if "rollback in this session" not in text:
            return "rollback leave: the session didn't run rollback (%s)" % who
    p = run([sys.executable, check, os.path.join(runs, "host", "statehash.txt"),
             os.path.join(runs, "join1", "statehash.txt"), "--skip-last", "60"])
    if p.returncode != 0:
        return "rollback leave: the host's and the first joiner's state hashes differ after the leave"
    return None


def rollback_queue_check(exe, work, env):
    """The game's sound queue goes back with a snapshot (netstate.c's
    audio_queue_state; docs/rollback.md, "Sounds"). Frame 3704 of
    rollback_s3_queue_pad.txt (a three-console session's pads as one script,
    S3 at wave 0xc02) queues a sound the level's end waits for
    (AudioStillPlaying); GDL_ROLLBACK_SIM=2:0 goes back at that frame's end.
    Left out of the snapshot, the queued entry was started by the replay at
    the restored vb_counter, three frames early, and the level ended three
    frames early (one console in a few of a LAN session's runs, frame
    3755 against 3758). 3,850 frames: every frame's state as a run without
    rollback's, and the go-back at frame 3704's end still taken."""
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    pad = os.path.join(ROOT, "tools", "scripts", "rollback_s3_queue_pad.txt")
    hashes = []
    for tag, extra in (("ref", {}), ("sim", {"GDL_ROLLBACK_SIM": "2:0", "GDL_ROLLBACK_LOG": "1"})):
        name = "rbqueue-" + tag
        sh = os.path.join(work, name + ".txt")
        lg = os.path.join(work, name + ".log")
        user = os.path.join(work, name + "-user")
        os.makedirs(user, exist_ok=True)
        e = dict(env, GDL_LOG=lg, GDL_FRAMES="3850", GDL_PAD_SCRIPT=pad, GDL_START_WAVE="0xc02",
                 GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0", GDL_WAITS_FREE="1",
                 GDL_STATEHASH=sh, GDL_STATEHASH_EVERY="1", GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy",
                 GDL_INTERPOLATE="0", GDL_USER_DIR=user, **extra)
        e.pop("GDL_DATA_VERIFY", None)
        log("$ gdl rollback sound queue %s (state)" % tag)
        try:
            p = subprocess.run([exe], cwd=work, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=300, **NOWINDOW)
        except subprocess.TimeoutExpired:
            return "gdl rollback sound queue %s (state) hung" % tag
        if p.returncode != 0:
            return "gdl rollback sound queue %s (state) exit %d" % (tag, p.returncode)
        hashes.append(sh)
        if tag == "sim":
            try:
                with open(lg, encoding="utf-8", errors="replace") as f:
                    text = f.read()
            except OSError:
                text = ""
            if "rollback: at 3704 back to" not in text:
                return ("rollback sound queue: no go-back at frame 3704's end any more, so the check tests "
                        "nothing (pick another GDL_ROLLBACK_SIM)")
    if run([sys.executable, check, hashes[0], hashes[1], "--skip-last", "8"]).returncode != 0:
        return "rollback sound queue: a go-back after a queued sound came apart from a run without rollback"
    return None


def rollback_load_check(exe, work, env):
    """A load read in the background while play goes on is a rollback
    barrier (file.c's io_barrier): four players in the secret level S2,
    the remote players' pads 1 frame late, through the level's timer, whose
    end loads the next world 32 KB a frame (serve_io) while the remote
    players keep pressing. Before the barrier a misprediction found at the
    load's end went back across reads and the file's close, and the replay
    crashed (fread_s's fail-fast, or a model of garbage in
    MBSetRomTexture). The run must end cleanly, roll back, reach the load
    and keep every frame's state hash as a run without rollback's."""
    check = os.path.join(ROOT, "tools", "scripts", "rollback_check.py")
    pad = os.path.join(ROOT, "tools", "scripts", "rollback_secret_pad.txt")
    hashes = []
    for tag, extra in (("ref", {}), ("sim", {"GDL_ROLLBACK_SIM": "1:0", "GDL_ROLLBACK_WINDOW": "4"})):
        tag = "load-" + tag
        sh = os.path.join(work, "rollback-%s.txt" % tag)
        user = os.path.join(work, "rollback-user-" + tag)
        os.makedirs(user, exist_ok=True)
        logf = os.path.join(work, "rollback-%s.log" % tag)
        e = dict(env, GDL_LOG=logf, GDL_FRAMES="2480", GDL_PAD_SCRIPT=pad, GDL_START_WAVE="0xc01",
                 GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0", GDL_WAITS_FREE="1", GDL_STATEHASH=sh,
                 GDL_STATEHASH_EVERY="1", GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", GDL_INTERPOLATE="0",
                 GDL_STUBS="continue", GDL_USER_DIR=user, **extra)
        e.pop("GDL_DATA_VERIFY", None)
        log("$ gdl rollback %s (the secret level's timer load)" % tag)
        try:
            p = subprocess.run([exe], cwd=work, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=300, **NOWINDOW)
        except subprocess.TimeoutExpired:
            return "gdl rollback %s hung" % tag
        try:
            with open(logf, encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            text = ""
        if p.returncode != 0:
            why = re.search(r"gdl: crash: pc .*", text)
            return "rollback: the secret level's timer load: %s exit 0x%X%s" % (
                tag, p.returncode & 0xFFFFFFFF, ": " + why.group(0) if why else "")
        # The level's objects file is looked for at each load of S2: the
        # level's own and the one its timer starts.
        if text.count("levelS2\\objects.ps2") < 2:
            return "rollback: the secret level's timer load: %s never reached the timer's load" % tag
        if tag == "load-sim":
            m = re.search(r"rollback: (\d+) rollbacks", text)
            if not m or int(m.group(1)) == 0 or "can't go back" in text:
                return "rollback: the secret level's timer load: no rollbacks, or one refused"
        hashes.append(sh)
    p = run([sys.executable, check, hashes[0], hashes[1], "--skip-last", "8"])
    if p.returncode != 0:
        return "rollback: the secret level's timer load came apart from a run without rollback"
    return None


def waits_free_check(exe, work, env):
    """Waits on the sound side take no game time (timer.c, GDL_WAITS_FREE,
    on in every netplay session): the same 1,300 frames into A1 with every
    such wait spun 300 times longer (GDL_WAIT_SPIN, as a slower sound side
    would) must give the same state hashes, frame for frame."""
    logs = []
    for spin in ("0", "300"):
        sh = os.path.join(work, "waits-%s.txt" % spin)
        e = dict(env, GDL_LOG=os.path.join(work, "waits-%s.log" % spin), GDL_FRAMES="1300",
                 GDL_PAD_SCRIPT=os.path.join(ROOT, "tools", "scripts", "four_players_a1_pad.txt"),
                 GDL_START_WAVE="0x100", GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0",
                 GDL_WAITS_FREE="1", GDL_WAIT_SPIN=spin, GDL_STATEHASH=sh, GDL_STATEHASH_EVERY="1",
                 # Headless and no in-between pictures, which outside a
                 # session are timed from the tick count (a session times
                 # them from its hold, net.c); settings of its own.
                 GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy", GDL_INTERPOLATE="0",
                 GDL_USER_DIR=os.path.join(work, "waits-user"))
        os.makedirs(e["GDL_USER_DIR"], exist_ok=True)
        e.pop("GDL_DATA_VERIFY", None)
        log("$ gdl GDL_WAITS_FREE=1 GDL_WAIT_SPIN=%s (state)" % spin)
        try:
            p = subprocess.run([exe], cwd=work, env=e,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180, **NOWINDOW)
        except subprocess.TimeoutExpired:
            return "gdl GDL_WAIT_SPIN=%s (state) hung" % spin
        if p.returncode != 0:
            return "gdl GDL_WAIT_SPIN=%s (state) exit %d" % (spin, p.returncode)
        try:
            with open(sh, encoding="utf-8", errors="replace") as f:
                logs.append([ln for ln in f if ln[:1].isdigit()])
        except OSError:
            return "gdl GDL_WAIT_SPIN=%s (state) wrote no state hashes" % spin
    if len(logs[0]) < 1000 or logs[0] != logs[1]:
        diff = next((a for a, b in zip(*logs) if a != b), "lengths %d and %d" % (len(logs[0]), len(logs[1])))
        return "waits on the sound side changed the game (GDL_WAIT_SPIN=300): %s" % diff.strip()[:120]
    log("waits: %d frames the same with the sound side's waits 300 times longer" % len(logs[0]))
    return None


def netstate_sync(exe, work, env):
    """Rollback's snapshots (docs/netstate.md): four players into A1, then
    every gameplay frame saved with dirty-page slots, run, restored, run
    again and compared, byte for byte and by state hash. The slots check
    every cold page (GDL_NETSTATE_CHECK=1): the only exact setting so far,
    so a sampled shortcut can't pass here."""
    env = dict(env, GDL_LOG=os.path.join(work, "netstate.log"), GDL_FRAMES="1300",
               GDL_PAD_SCRIPT=os.path.join(ROOT, "tools", "scripts", "four_players_a1_pad.txt"),
               GDL_START_WAVE="0x100", GDL_NO_DAMAGE="1", GDL_MOVIES="0", GDL_START_SCREEN="0",
               GDL_NETSTATE_TEST="sync", GDL_NETSTATE_DIRTY="1", GDL_NETSTATE_CHECK="1",
               GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy")  # no window, run from main() or not
    env.pop("GDL_DATA_VERIFY", None)
    log("$ gdl GDL_NETSTATE_TEST=sync (state)")
    try:
        p = subprocess.run([exe], cwd=work, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180, **NOWINDOW)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        return "gdl GDL_NETSTATE_TEST=sync (state) hung"
    try:
        with open(os.path.join(work, "netstate.log"), encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        text = ""
    m = re.search(r"gdl: netstate test: (\d+) passed, (\d+) failed", text)
    log(m.group(0) if m else text[-2000:])
    if rc != 0 or not m or int(m.group(2)) or int(m.group(1)) < 1000:
        fails = re.findall(r"gdl: netstate test: frame .*DIFFERS.*", text)
        return "netstate sync test failed (exit %d)%s" % (rc, ": " + fails[0][:200] if fails else "")
    return None


def find_go():
    go = shutil.which("go")
    if not go and WINDOWS:
        for base in (os.environ.get("ProgramFiles", r"C:\Program Files"), os.path.expanduser("~")):
            cand = os.path.join(base, "Go", "bin", "go.exe")
            if os.path.exists(cand):
                return cand
    return go


def step_server():
    """The online server (server/, Go): gofmt, go vet and go test, and
    the deploy script's unit tests."""
    go = find_go()
    if not go:
        return "skipped (no Go toolchain; https://go.dev/dl)"
    srv = os.path.join(ROOT, "server")
    p = run([os.path.join(os.path.dirname(go), "gofmt" + (".exe" if WINDOWS else "")), "-l", "."], cwd=srv)
    if p.returncode or p.stdout.strip():
        return "gofmt: " + (" ".join(p.stdout.split()) or "failed")
    if run([go, "vet", "./..."], cwd=srv).returncode:
        return "go vet failed"
    if run([go, "test", "-count=1", "./..."], cwd=srv).returncode:
        return "go test failed"
    # deploy_relay.py's steps against a fake VM (no network, no VM).
    if run([sys.executable, os.path.join(srv, "deploy", "test_deploy_relay.py")], cwd=srv).returncode:
        return "server/deploy/test_deploy_relay.py failed"
    return None


def step_decomp_clean():
    p = run([GIT, "-C", DECOMP, "status", "--porcelain"], env=git_env())
    return "the decomp has changes: " + p.stdout.strip() if p.stdout.strip() else None


# ---------------------------------------------------------------------------
# Which steps a change needs. ci.py diffs the branch (and any uncommitted or
# untracked files) against its merge base with origin/main and runs the
# steps every changed path asks for. PATH_STEPS is the one map: the first
# matching pattern (fnmatch, "/" separators, "*" crosses folders) decides a
# path. ALL means every step. A path no pattern matches runs every step,
# so a new folder is safe until someone adds a rule for it. ALWAYS steps run
# on every change. --full ignores the map. When in doubt, use ALL.
STEPS = ("guard", "lint", "unit", "gen", "datarun", "server", "build", "test", "bits",
         "switch", "pc64", "mac", "state", "android", "decomp")
ALL = frozenset(STEPS)
ALWAYS = frozenset({"guard", "lint", "unit", "decomp"})
PC = frozenset({"build", "test", "bits"})        # the Win32 reference build and its ctest
GAME = frozenset({"switch", "pc64", "mac", "state", "android", "gen", "datarun"})   # the decomp's C as a game

# Which machine runs a step; a step not listed runs on both. Each machine
# posts its own status, and merging needs both (tools/ci_contexts.txt), so
# a step is checked once, where it costs the PC least: the Windows builds
# and what needs the Switch's devkitPro or Go stay on the PC, the
# platform-neutral rest goes to the Mac. "state" runs on the Mac's game
# build, which the "mac" step makes first.
STEP_HOSTS = {
    "build": "pc", "test": "pc", "bits": "pc",   # the Win32 reference build
    "pc64": "pc",                                # the Switch's C for 64-bit Windows
    "state": "mac",                              # on build/ci-mac/gdl
    "switch": "pc",                              # devkitPro is on the PC
    "server": "pc",                              # Go is on the PC
    "gen": "mac", "datarun": "mac",
    "mac": "mac",                                # the arm64 game build and its app
    "android": "mac",                            # the APK on a headless emulator
}


def on_this_host(step):
    return HOST is None or STEP_HOSTS.get(step, HOST) == HOST
PATH_STEPS = [
    # The gate itself, and everything the builds or ctest read.
    ("tools/ci.py", ALL),
    ("NOTICE.md", PC),                            # staged by release.py
    ("LICENSE", PC),
    # Documentation (no build or script reads a .md).
    ("*.md", frozenset()),
    ("tools/scripts/*", ALL),                     # generators, embed_files, switch_stubs
    ("tools/release.py", PC),                     # ctest release_selftest
    ("tools/binid.py", PC),                       # read by release.py and symbolize.py
    ("tools/symbolize.py", PC),                   # ctest symbolize_selftest
    ("tools/hotfix.py", PC),                      # ctest hotfix_selftest
    ("tools/update_mock_server.py", PC),          # ctest launcher_update_e2e
    ("docs/*", frozenset()),
    # Tools no build reads: console tools (unit), hooks (guard).
    ("tools/*", frozenset()),
    ("play.bat", frozenset()),
    (".gitignore", frozenset()),
    # The online server (Go), built by nothing else.
    ("server/*", frozenset({"server"})),
    # Switch-only C. Its header is included by the shared SDL layer.
    ("src/platform/switch/*.h", ALL),
    ("src/platform/switch/*", frozenset({"switch"})),
    # src/game is built only for the Switch and pc64 (GDL_GAME_C), and its
    # patches and data overrides feed gen_game.py.
    ("src/game/win_crash.c", frozenset({"pc64"})),
    ("src/game/mac_crash.c", frozenset({"mac"})),
    ("src/game/android_crash.c", frozenset({"android"})),
    # The Android app's own Java, manifest and Gradle files.
    ("android/*", frozenset({"android"})),
    ("src/game/*", GAME),
    # Everything else (CMake, include/, src/platform, launcher/, which the
    # game's start screen also builds, src/update, the decomp
    # pin, ...) is shared: no rule, so ALL.
]


def steps_for(path):
    """The steps a change to `path` needs, from PATH_STEPS."""
    for pattern, steps in PATH_STEPS:
        if fnmatch.fnmatchcase(path, pattern):
            return steps
    return ALL


def changed_paths():
    """(paths changed against the merge base with origin/main, None) or
    (None, why every step must run)."""
    env = git_env()
    base = run([GIT, "merge-base", "origin/main", "HEAD"], env=env).stdout.strip()
    if not base:
        return None, "no merge base with origin/main"
    paths = set()
    for cmd in (["diff", "--name-only", "--no-renames", base],       # commits and the tree
                ["ls-files", "--others", "--exclude-standard"]):      # untracked files
        p = run([GIT, "-c", "core.quotepath=off"] + cmd, env=env)
        if p.returncode:
            return None, "git %s failed" % cmd[0]
        paths.update(l.strip() for l in p.stdout.splitlines() if l.strip())
    return sorted(paths), None


def decomp_moved():
    """Why the decomp being built may not be the pinned one, or None."""
    if DECOMP_ARGS:
        return "GDL_DECOMP_DIR is another decomp"
    env = git_env()
    pin = run([GIT, "rev-parse", "HEAD:decomp"], env=env).stdout.strip()
    have = run([GIT, "-C", DECOMP, "rev-parse", "HEAD"], env=env).stdout.strip()
    if not pin or pin != have:
        return "decomp/ is not at its pinned commit"
    if run([GIT, "-C", DECOMP, "status", "--porcelain"], env=env).stdout.strip():
        return "decomp/ has changes"
    return None


def select_steps(full):
    """(set of step names, one-line reason) for this change."""
    if full:
        return ALL, "--full"
    paths, why = changed_paths()
    if paths is None:
        return ALL, why + "; running everything"
    why = decomp_moved()
    if why:
        return ALL, why + "; running everything"
    want = set(ALWAYS)
    for path in paths:
        steps = steps_for(path)
        log("select: %s -> %s" % (path, "ALL" if steps == ALL else " ".join(sorted(steps)) or "-"))
        want |= steps
    if want & {"test", "bits"}:
        want.add("build")
    return want, "%d changed file%s" % (len(paths), "" if len(paths) == 1 else "s")


def main():
    global BUILD
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--skip-build", action="store_true")
    ap.add_argument("--arch", default="Win32" if WINDOWS else "host",
                    choices=sorted(ARCH_BITS) if WINDOWS else ["host"],
                    help="Visual Studio platform (default Win32, the reference build)")
    ap.add_argument("--functional-c", action="store_true",
                    help="build with GDL_FUNCTIONAL_C=ON in its own folder")
    ap.add_argument("--no-switch", action="store_true",
                    help="skip the Switch build even when devkitPro is installed")
    ap.add_argument("--no-pc64", action="store_true",
                    help="skip the 64-bit Windows game build (GDL_GAME_C) and its run")
    ap.add_argument("--no-mac", action="store_true",
                    help="skip the arm64 macOS game build (GDL_GAME_C), its run and its app")
    ap.add_argument("--no-android", action="store_true",
                    help="skip the Android APK and its emulator checks")
    ap.add_argument("--full", action="store_true",
                    help="run every step, not only those the changed paths need (PATH_STEPS)")
    args = ap.parse_args()
    if WINDOWS:
        BUILD = os.path.join(ROOT, "build", "ci-" + args.arch)
    if args.functional_c:
        BUILD += "-fc"
    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    open(LOG, "w").close()
    start = ci_status.head(ROOT) if ci_status.clean(ROOT) else None
    ci_status.forget(ROOT)
    # Game runs stay headless with dummy audio.
    os.environ.update(GDL_HEADLESS="1", SDL_AUDIODRIVER="dummy")

    b = Build(args.arch, ["-DGDL_FUNCTIONAL_C=" + ("ON" if args.functional_c else "OFF")])
    steps = [("guard", step_guard), ("lint", step_lint), ("unit", step_unit), ("gen", step_gen),
             ("datarun", step_datarun), ("server", step_server)]
    if not args.skip_build:
        steps += [("build", b.build), ("test", b.test), ("bits", b.check_bits)]
        if not args.no_switch:
            steps.append(("switch", step_switch))
        if WINDOWS and not args.no_pc64 and not args.functional_c:
            steps.append(("pc64", step_pc64))
        if MAC and not args.no_mac and not args.functional_c:
            steps.append(("mac", step_mac))
        if not (args.no_pc64 if WINDOWS else args.no_mac) and not args.functional_c:
            steps.append(("state", step_state))
        if MAC and not args.no_android and not args.functional_c:
            steps.append(("android", step_android))
    steps.append(("decomp", step_decomp_clean))
    elsewhere = [n for n, _ in steps if not on_this_host(n)]
    steps = [(n, fn) for n, fn in steps if on_this_host(n)]
    if elsewhere:
        print("host    %s: %s run on the %s" % (
            HOST, " ".join(elsewhere), "Mac" if HOST == "pc" else "PC"), flush=True)
    want, why = select_steps(args.full)
    left = [n for n, _ in steps if n not in want]
    print("select  %s: %s" % (why, "every step" if not left else
                              "skipping " + " ".join(left) + " (--full runs them)"), flush=True)
    log("select: %s; running %s" % (why, " ".join(n for n, _ in steps if n in want)))
    ok = built = True
    t0 = time.time()
    for name, fn in steps:
        if name not in want:
            print("%-7s skipped (not affected)" % name)
            continue
        if name in ("test", "bits") and not built:
            print("%-7s skipped" % name)
            continue
        t = time.time()
        err = fn()
        took = "%5.0fs" % (time.time() - t)
        if err and err.startswith("skipped"):
            print("%-7s %s %s" % (name, took, err), flush=True)
            continue
        print("%-7s %s %s" % (name, took, "ok" if err is None else "FAIL: " + err), flush=True)
        ok = ok and err is None
        if name == "build":
            built = err is None
    total = "%d min %d s" % divmod(int(time.time() - t0), 60)
    print(("PASS (%s, %s, %s)" % (args.arch, HOST or "any", total)) if ok
          else "FAIL (see build/ci.log; %s)" % total)
    # Only the reference configuration counts as a pass for merging: every
    # step its changes need (PATH_STEPS), or every step with --full.
    if ok and not args.skip_build and not args.functional_c and args.arch in ("Win32", "host"):
        print(ci_status.finish(ROOT, start))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
