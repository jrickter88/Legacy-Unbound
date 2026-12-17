#!/usr/bin/env python3
"""Stage a release's files for the updater (docs/updater.md), and only with
--publish upload them as a draft GitHub release.

    python tools/release.py --version 1.2.0 [--pc-dir build/pc64]
                            [--switch-dir build/ci-switch] [--out DIR]
                            [--linux-tarball FILE --linux-dir BUILD]
                            [--mac-zip build/dist/legacy-unbound-macos-arm64.zip | --no-mac]
                            [--android-apk legacy-unbound-android-arm64.apk | --no-android]
                            [--no-pc | --no-switch] [--publish --repo OWNER/NAME]
                            [--symbols-dir DIR | --no-symbols] [--mac-dsym BUNDLE]
                            [--symbols-upload] [--xbe default.xbe [--gen DIR]]
    python tools/release.py --self-test

docs/release.md is the checklist for a release's dry run on every platform.

The builds must be fresh release builds configured with -DGDL_VERSION=<the
same version> (each CMakeCache.txt says so, and each binary carries the
version's mark) and -DGDL_DATA_AT_RUNTIME=ON, so no binary holds the game's
data tables (docs/data-at-runtime.md). A release is one download per
platform. Only these are ever staged: the Windows zip (legacy-unbound-
windows-x64.zip: gdl-launcher.exe, gdl.exe (the 64-bit game build,
GDL_GAME_C), SDL2.dll and FFmpeg's DLLs when the build made them, and the
licence texts, in one "Legacy Unbound" folder, which the PC launcher's
update unpacks), the Switch zip (legacy-unbound-switch.zip: gdl.nro and its
licence texts and notices under switch/gdl/) with gdl.nro beside it for
gdl.nro's own update, the FFmpeg source tarball when a build used FFmpeg
(THIRD_PARTY.md), the Linux folder build's tarball when given
(tools/scripts/package_linux.py: every entry checked against its list,
its gdl and gdl-launcher carrying the version, its build folder's
CMakeCache.txt checked as the others), the Mac app's zip
(tools/scripts/package_macos.py, docs/macos.md; every release has one
unless --no-mac), the Android APK (tools/scripts/android.py build --release,
signed with the release key, docs/android.md; every release has one unless
--no-android), and a SHA256SUMS of them. Anything else in the staging folder (game data,
texture packs, logs) stops it. gdl.nro's NACP must name Legacy Unbound at
the version with an empty romfs, and the Mac app and the Linux folder,
which reach players on their own, must carry the licence texts (and
FFmpeg's source beside FFmpeg's libraries).

--xbe (the player's default.xbe, read only) runs tools/scripts/datascan.py
--want none over every shipped executable: the Windows zip's gdl.exe and
gdl-launcher.exe, gdl.nro, and the Mac app's and the Linux folder's gdl
and gdl-launcher, unpacked from their packages, so artifacts built on the Mac or in
Linux/WSL are scanned on the PC that combines them. --publish needs it.

The default is a dry run: the files are staged in --out (default
build/release/<version>) and what would be uploaded is printed; nothing
leaves the PC. --publish is the only way anything is uploaded, as a draft
release through gh, which the owner then publishes by hand.

Each run also keeps the release's debug symbols, apart from what ships
(docs/symbols.md): gdl.exe's and gdl-launcher.exe's PDBs (with the
images), the Switch's gdl.elf beside gdl.nro, the Linux build folder's
unstripped gdl and gdl-launcher, and any --mac-dsym bundles, in
--symbols-dir (default build/symbols/<version>) with a SYMBOLS.txt: each
file's sha256, the binary it matches, that binary's sha256 and its PDB
GUID or GNU build id, each checked against the shipped binary. They never
go in the staging folder. --symbols-upload zips them onto a draft release
symbols-v<version> on the private SYMBOLS_REPO, never the public one.
tools/symbolize.py reads them.
"""

import argparse
import hashlib
import io
import json
import plistlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import binid  # noqa: E402

DEFAULT_REPO = "trailerparktycoon/Legacy-Unbound"
# Debug symbols go only to this private repository's draft releases.
SYMBOLS_REPO = "trailerparktycoon/gdl-port"
SYMBOLS_LIST = "SYMBOLS.txt"
CONFIGS = ("RelWithDebInfo", "Release", "MinSizeRel", "")
DATASCAN = os.path.join(ROOT, "tools", "scripts", "datascan.py")
# gdl.nro's NACP title, as the Homebrew Menu lists it.
NRO_TITLE = "Legacy Unbound"

# Binaries carry GDL_VERSION=<version> (src/update/update_version.c).
BINARIES = {"gdl-launcher.exe": "pc", "gdl.exe": "pc", "gdl.nro": "switch"}
OPTIONAL = {"SDL2.dll": "pc"}
# FFmpeg's DLLs, next to a gdl.exe built with movies (docs/movies.md): all
# four or none.
FFMPEG_DLLS = ("avformat-61.dll", "avcodec-61.dll", "avutil-59.dll", "swresample-5.dll")
# The unmodified FFmpeg source those builds used, carried with the release
# for its LGPL (THIRD_PARTY.md); never installed.
FFMPEG_SOURCE = "ffmpeg-7.1.5.tar.xz"
# Licence texts: published name -> repo path (SDL2's comes from the build).
LICENCES = {"LICENSE.txt": "LICENSE",
            "NOTICE.md": "NOTICE.md",
            "Lato-OFL.txt": "launcher/fonts/Lato-OFL.txt",
            "NewRocker-OFL.txt": "launcher/fonts/NewRocker-OFL.txt",
            "LICENSE-bc7enc.txt": "src/texpack/third_party/LICENSE-bc7enc.txt",
            "THIRD_PARTY.md": "THIRD_PARTY.md",
            "FFmpeg-LGPL-2.1.txt": "src/platform/movie/LICENSE-LGPL-2.1.txt"}
SDL_LICENCE = "SDL2-LICENSE.txt"
# The notices of what gdl.nro links statically (libnx, libcurl, Mesa,
# libdrm_nouveau, zlib, newlib; THIRD_PARTY.md), staged beside gdl.nro.
# Not a PC file: the PC launcher never installs it.
SWITCH_NOTICES = {"THIRD_PARTY-switch.txt": "src/platform/switch/THIRD_PARTY-switch.txt"}
# The Mac app, zipped by package_macos.py (launcher/lc_update.h's
# LC_MAC_ASSET): the one .zip a release may carry, after its own checks.
MAC_ZIP = "legacy-unbound-macos-arm64.zip"
MAC_APP = "Legacy Unbound.app"
# The Android APK (tools/scripts/android.py build --release, docs/android.md),
# release-signed, which the Android app's updater installs
# (UpdateActivity.java's ASSET).
ANDROID_APK = "legacy-unbound-android-arm64.apk"
ANDROID_LIB = "lib/arm64-v8a/"
ANDROID_LICENCES = "assets/licences/"
# The Linux folder build (tools/scripts/package_linux.py, docs/linux.md):
# one tarball, which the Linux updater unpacks (src/update/update_linux.c).
LINUX_ASSET = "legacy-unbound-linux-x86_64.tar.gz"
LINUX_TOP = "legacy-unbound-linux-x86_64"
LINUX_EXECUTABLES = ("gdl", "gdl-launcher")
LINUX_FILES = set(LINUX_EXECUTABLES) | set(LICENCES) | {SDL_LICENCE, FFMPEG_SOURCE, "README-linux.txt"}
LINUX_LIB_RE = re.compile(r"^lib[A-Za-z0-9_+-]+\.so(\.[0-9]+)*$")
# The PC's files in one zip (launcher/lc_update.h's LC_WIN_ASSET), all in one
# folder: what a player unzips, and what the PC launcher's update unpacks.
# Stored, not deflated (the launcher's reader, lc_zip.c, takes stored entries
# only), with fixed times, so the same files make the same zip.
WIN_ZIP = "legacy-unbound-windows-x64.zip"
WIN_TOP = "Legacy Unbound"
# The Switch's gdl.nro with its licence texts, laid out as the SD card's
# switch/gdl/ folder. The loose gdl.nro beside it is what gdl.nro's own
# update downloads (src/game/net_screen.c).
SWITCH_ZIP = "legacy-unbound-switch.zip"
SWITCH_TOP = "switch/gdl"
ZIP_TIME = (2026, 1, 1, 0, 0, 0)
# What a release carries: one download per platform, gdl.nro for the Switch's
# updater, FFmpeg's source (LGPL) and the hashes.
ALLOWED = {WIN_ZIP, SWITCH_ZIP, "gdl.nro", LINUX_ASSET, MAC_ZIP, ANDROID_APK, FFMPEG_SOURCE, "SHA256SUMS"}
PACKAGES = (WIN_ZIP, SWITCH_ZIP, MAC_ZIP)
# Never shipped, whatever the name: game files and HD texture packs.
FORBIDDEN_EXT = (".xbe", ".iso", ".xiso", ".pdb", ".gtp", ".bin", ".img", ".dol", ".elf", ".rvz", ".zip")


def forbidden(name):
    return name.lower().endswith(FORBIDDEN_EXT) and name not in PACKAGES


class ReleaseError(Exception):
    pass


def version_ok(v):
    return re.fullmatch(r"\d+(\.\d+){0,3}", v) is not None


def cache_version(build):
    path = os.path.join(build, "CMakeCache.txt")
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("GDL_VERSION:"):
                    return re.sub(r"^[vV]", "", line.split("=", 1)[1].strip())
    except OSError:
        pass
    return None


def cache_on(build, name):
    """A BOOL in the build's CMakeCache.txt is set (ON, TRUE, 1, YES, Y)."""
    try:
        with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith(name + ":"):
                    return line.split("=", 1)[1].strip().upper() in ("ON", "TRUE", "1", "YES", "Y")
    except OSError:
        pass
    return False


def find_in(build, name):
    for c in CONFIGS:
        p = os.path.join(build, c, name) if c else os.path.join(build, name)
        if os.path.isfile(p):
            return p
    return None


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def has_mark(path, version):
    mark = b"GDL_VERSION=" + version.encode() + b"\0"
    with open(path, "rb") as f:
        return mark in f.read()


def ffmpeg_built(build):
    """The build linked FFmpeg (src/platform/movie: GDL_FF_avcodec found)."""
    try:
        with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            return any(line.startswith("GDL_FF_avcodec:") and not line.rstrip().endswith("NOTFOUND")
                       for line in f)
    except OSError:
        return False


def nro_info(path):
    """gdl.nro's NACP title and display version, and its romfs size, from
    the NRO's asset section (ASET after the NRO image)."""
    with open(path, "rb") as f:
        d = f.read()
    if d[0x10:0x14] != b"NRO0":
        raise ReleaseError("%s isn't an NRO" % path)
    a = d[struct.unpack_from("<I", d, 0x18)[0]:]
    if a[:4] != b"ASET":
        raise ReleaseError("%s has no asset section (icon, NACP): build it with the NACP again" % path)
    _, _, nacp_off, nacp_size, _, romfs_size = struct.unpack_from("<6Q", a, 8)
    nacp = a[nacp_off:nacp_off + nacp_size]
    text = lambda b: b.split(b"\0")[0].decode("utf-8", "replace")
    return text(nacp[0:0x200]), text(nacp[0x3060:0x3070]), romfs_size


def check_nro(path, version):
    """The Homebrew Menu shows the NACP's title and version; the release's
    romfs is empty (the port's own files only, never game files)."""
    name, ver, romfs = nro_info(path)
    if name != NRO_TITLE:
        raise ReleaseError("%s's NACP title is %r, not %r" % (path, name, NRO_TITLE))
    if ver != version:
        raise ReleaseError("%s's NACP version is %r, not %s: rebuild it with -DGDL_VERSION=%s" % (
            path, ver, version, version))
    if romfs:
        raise ReleaseError("%s carries a %d-byte romfs; a release's is empty" % (path, romfs))


def appledouble_entries(names):
    """The zip entries a Mac adds for resource forks and attributes ("._"
    files, __MACOSX/): a plain unzip drops them into the app and breaks its
    signature."""
    return [n for n in names if n.startswith("__MACOSX/") or
            os.path.basename(n.rstrip("/")).startswith("._")]


def check_mac_zip(path, version):
    """The Mac app's zip holds only Legacy Unbound.app, at this version (its
    Info.plist and both executables' marks), and no game file."""
    if os.path.basename(path) != MAC_ZIP:
        raise ReleaseError("the Mac zip must be named %s, not %s" % (MAC_ZIP, os.path.basename(path)))
    try:
        z = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as e:
        raise ReleaseError("%s isn't a zip: %s" % (path, e))
    with z:
        names = z.namelist()
        ad = appledouble_entries(names)
        if ad:
            raise ReleaseError("%s holds AppleDouble entries (\"._\" files or __MACOSX/), which a plain unzip "
                               "puts in the app and so breaks its signature: %s. Package it again with "
                               "tools/scripts/package_macos.py (ditto --norsrc)" % (path, ", ".join(ad[:5])))
        bad = [n for n in names if not n.startswith(MAC_APP + "/") or
               os.path.basename(n.rstrip("/")).lower().endswith(FORBIDDEN_EXT)]
        if bad:
            raise ReleaseError("%s holds more than %s, or a game file: %s" % (path, MAC_APP, ", ".join(bad[:5])))
        try:
            info = plistlib.load(io.BytesIO(z.read(MAC_APP + "/Contents/Info.plist")))
        except (KeyError, plistlib.InvalidFileException):
            raise ReleaseError("%s has no readable %s/Contents/Info.plist" % (path, MAC_APP))
        if info.get("CFBundleShortVersionString") != version:
            raise ReleaseError("%s is version %s, not %s: package a %s build again" % (
                path, info.get("CFBundleShortVersionString"), version, version))
        mark = b"GDL_VERSION=" + version.encode() + b"\0"
        for exe in ("gdl-launcher", "gdl"):
            try:
                data = z.read(MAC_APP + "/Contents/MacOS/" + exe)
            except KeyError:
                raise ReleaseError("%s has no %s" % (path, exe))
            if mark not in data:
                raise ReleaseError("%s's %s isn't a %s build (no GDL_VERSION=%s in it)" % (path, exe, version, version))
        # The app goes to players on its own, so it carries the licence
        # texts, and FFmpeg's source beside FFmpeg's libraries (LGPL).
        res = MAC_APP + "/Contents/Resources/"
        need = set(LICENCES)
        if any(n.startswith(MAC_APP + "/Contents/Frameworks/libav") for n in names):
            need.add(FFMPEG_SOURCE)
        missing = sorted(n for n in need if res + n not in names)
        if missing:
            raise ReleaseError("%s's app has no %s in Contents/Resources: package it again with "
                               "tools/scripts/package_macos.py" % (path, ", ".join(missing)))


def check_android_apk(path, version):
    """The release APK: this name, the app's manifest, libmain.so of this
    version for arm64 only, the licence texts in assets/licences/, and no
    game file. Its signature is android.py's to check (apksigner, the
    release key's certificate), on the machine with the SDK."""
    if os.path.basename(path) != ANDROID_APK:
        raise ReleaseError("the Android APK must be named %s, not %s" % (ANDROID_APK, os.path.basename(path)))
    try:
        z = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as e:
        raise ReleaseError("%s isn't an APK: %s" % (path, e))
    with z:
        names = z.namelist()
        bad = [n for n in names if os.path.basename(n.rstrip("/")).lower().endswith(FORBIDDEN_EXT)]
        if bad:
            raise ReleaseError("%s holds a game file: %s" % (path, ", ".join(bad[:5])))
        if "AndroidManifest.xml" not in names:
            raise ReleaseError("%s has no AndroidManifest.xml" % path)
        other = sorted({n.split("/")[1] for n in names if n.startswith("lib/") and n.count("/") >= 2} -
                       {"arm64-v8a"})
        if other:
            raise ReleaseError("%s has libraries for %s: arm64-v8a only" % (path, ", ".join(other)))
        try:
            lib = z.read(ANDROID_LIB + "libmain.so")
        except KeyError:
            raise ReleaseError("%s has no %slibmain.so" % (path, ANDROID_LIB))
        if b"GDL_VERSION=" + version.encode() + b"\0" not in lib:
            raise ReleaseError("%s's libmain.so isn't a %s build (no GDL_VERSION=%s in it): build it with "
                               "android.py build --release --version %s" % (path, version, version, version))
        missing = sorted(n for n in LICENCES if ANDROID_LICENCES + n not in names)
        if missing:
            raise ReleaseError("%s has no %s in %s: build it again with android.py" % (
                path, ", ".join(missing), ANDROID_LICENCES))


def android_has_ffmpeg(path):
    with zipfile.ZipFile(path) as z:
        return any(n.startswith(ANDROID_LIB + "libavcodec") for n in z.namelist())


def check_linux_tarball(path, version):
    """package_linux.py's tarball: only its own names under its one folder,
    lib/ only libraries and links beside them, no game file, and gdl and
    gdl-launcher from this version."""
    import tarfile
    try:
        t = tarfile.open(path, "r:gz")
    except (OSError, tarfile.TarError) as e:
        raise ReleaseError("%s isn't a .tar.gz: %s" % (path, e))
    marks, top, libav = set(), set(), False
    with t:
        for m in t.getmembers():
            name = m.name.rstrip("/")
            parts = name.split("/")
            if len(parts) == 2:
                top.add(parts[1])
            if len(parts) == 3 and parts[1] == "lib" and parts[2].startswith("libav"):
                libav = True
            bad = None
            if parts[0] != LINUX_TOP or ".." in parts or name.startswith("/"):
                bad = "outside %s/" % LINUX_TOP
            elif name.lower().endswith(FORBIDDEN_EXT) or any(p.lower() in ("disc", "assets", "orig") for p in parts):
                bad = "a game file's name or folder"
            elif len(parts) == 1 or (len(parts) == 2 and parts[1] == "lib"):
                bad = None if m.isdir() else "not a folder"
            elif len(parts) == 2:
                bad = None if m.isfile() and parts[1] in LINUX_FILES else "not on the Linux list"
            elif len(parts) == 3 and parts[1] == "lib" and LINUX_LIB_RE.match(parts[2]):
                if m.issym():
                    bad = None if "/" not in m.linkname and LINUX_LIB_RE.match(m.linkname) else "a link out of lib/"
                else:
                    bad = None if m.isfile() else "not a file"
            else:
                bad = "not on the Linux list"
            if bad:
                raise ReleaseError("%s: %s is %s, refusing" % (path, m.name, bad))
            if len(parts) == 2 and parts[1] in LINUX_EXECUTABLES:
                data = t.extractfile(m).read()
                if (b"GDL_VERSION=" + version.encode() + b"\0") in data:
                    marks.add(parts[1])
    for n in LINUX_EXECUTABLES:
        if n not in marks:
            raise ReleaseError("%s: its %s isn't a %s build (no GDL_VERSION=%s in it): rebuild and package it "
                               "again" % (path, n, version, version))
    # The folder goes to players on its own: the licence texts, and FFmpeg's
    # source beside FFmpeg's libraries (LGPL).
    need = set(LICENCES) | ({FFMPEG_SOURCE} if libav else set())
    missing = sorted(need - top)
    if missing:
        raise ReleaseError("%s has no %s: package it again with tools/scripts/package_linux.py" % (
            path, ", ".join(missing)))


def scan_targets(files, tmp):
    """Every executable a release ships, as files on disk: [(label, path)].
    files is what is staged (package()): the PC's are unpacked from the
    Windows zip, the Mac app's and the Linux folder's from their packages,
    into tmp."""
    out = []
    if WIN_ZIP in files:
        with zipfile.ZipFile(files[WIN_ZIP]) as z:
            for exe in ("gdl.exe", "gdl-launcher.exe"):
                p = os.path.join(tmp, "win-" + exe)
                with open(p, "wb") as f:
                    f.write(z.read(WIN_TOP + "/" + exe))
                out.append((exe, p))
    if "gdl.nro" in files:
        out.append(("gdl.nro", files["gdl.nro"]))
    if ANDROID_APK in files:
        with zipfile.ZipFile(files[ANDROID_APK]) as z:
            p = os.path.join(tmp, "android-libmain.so")
            with open(p, "wb") as f:
                f.write(z.read(ANDROID_LIB + "libmain.so"))
            out.append(("android/libmain.so", p))
    if MAC_ZIP in files:
        with zipfile.ZipFile(files[MAC_ZIP]) as z:
            for exe in ("gdl", "gdl-launcher"):
                p = os.path.join(tmp, "mac-" + exe)
                with open(p, "wb") as f:
                    f.write(z.read(MAC_APP + "/Contents/MacOS/" + exe))
                out.append(("mac/" + exe, p))
    if LINUX_ASSET in files:
        import tarfile
        with tarfile.open(files[LINUX_ASSET], "r:gz") as t:
            for exe in LINUX_EXECUTABLES:
                p = os.path.join(tmp, "linux-" + exe)
                with open(p, "wb") as f:
                    f.write(t.extractfile(LINUX_TOP + "/" + exe).read())
                out.append(("linux/" + exe, p))
    return out


def data_scan(files, xbe, gen, scanner=DATASCAN):
    """tools/scripts/datascan.py --want none over every shipped executable:
    no runs of the player's XBE from inside the data tables may be in any of
    them (docs/data-at-runtime.md). Returns the scanner's summary lines."""
    if not os.path.isfile(xbe):
        raise ReleaseError("no XBE at %s (the player's default.xbe, read only)" % xbe)
    if not gen or not os.path.isdir(gen):
        raise ReleaseError("no gen folder for the data scan: give --gen <a build's gen folder>")
    tmp = tempfile.mkdtemp(prefix="gdl-release-scan-")
    try:
        targets = scan_targets(files, tmp)
        if not targets:
            raise ReleaseError("nothing to scan")
        p = subprocess.run([sys.executable, scanner, "--gen", gen, "--xbe", xbe, "--want", "none"] +
                           [t[1] for t in targets], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        label = {t[1]: t[0] for t in targets}
        lines = []
        for ln in p.stdout.splitlines():
            if ln.startswith("datascan:"):
                for path, name in label.items():
                    ln = ln.replace(path, name)
                lines.append(ln)
        if p.returncode != 0:
            raise ReleaseError("the data scan found game data or failed:\n  " + "\n  ".join(lines or
                               p.stdout.splitlines()[-5:]))
        return lines
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def collect(version, pc_dir, switch_dir, linux_tarball=None, linux_dir=None, mac_zip=None, android_apk=None):
    """published name -> source path, every check done."""
    files = {}
    if bool(linux_tarball) != bool(linux_dir):
        raise ReleaseError("--linux-tarball and --linux-dir go together (the tarball and the build folder it "
                           "was packaged from)")
    if linux_tarball:
        got = cache_version(linux_dir)
        if got != version:
            raise ReleaseError("%s was configured with GDL_VERSION=%s, not %s: reconfigure it with "
                               "-DGDL_VERSION=%s and rebuild" % (linux_dir, got, version, version))
        if not cache_on(linux_dir, "GDL_DATA_AT_RUNTIME"):
            raise ReleaseError("%s wasn't configured with GDL_DATA_AT_RUNTIME=ON, so its gdl holds the game's "
                               "data tables (docs/data-at-runtime.md)" % linux_dir)
        if os.path.basename(linux_tarball) != LINUX_ASSET:
            raise ReleaseError("the Linux tarball must be %s, not %s" % (LINUX_ASSET, os.path.basename(linux_tarball)))
        check_linux_tarball(linux_tarball, version)
        files[LINUX_ASSET] = linux_tarball
    if mac_zip:
        check_mac_zip(mac_zip, version)
        files[MAC_ZIP] = mac_zip
    if android_apk:
        check_android_apk(android_apk, version)
        files[ANDROID_APK] = android_apk
        if android_has_ffmpeg(android_apk):
            # FFmpeg's libraries reach players in the APK: its source beside
            # them in the release (LGPL), as for the PC's DLLs.
            src = os.path.join(ROOT, "build", "ffmpeg", "dl", FFMPEG_SOURCE)
            if not os.path.isfile(src):
                raise ReleaseError("%s holds FFmpeg's libraries, but its source %s is missing: run "
                                   "tools/scripts/build_ffmpeg.py" % (android_apk, src))
            files[FFMPEG_SOURCE] = src
    for kind, build in (("pc", pc_dir), ("switch", switch_dir)):
        if not build:
            continue
        got = cache_version(build)
        if got is None:
            raise ReleaseError("%s has no CMakeCache.txt with GDL_VERSION" % build)
        if got != version:
            raise ReleaseError("%s was configured with GDL_VERSION=%s, not %s: reconfigure it with "
                               "-DGDL_VERSION=%s and rebuild" % (build, got, version, version))
        if not cache_on(build, "GDL_DATA_AT_RUNTIME"):
            raise ReleaseError("%s wasn't configured with GDL_DATA_AT_RUNTIME=ON, so its binaries hold the "
                               "game's data tables: reconfigure it with -DGDL_DATA_AT_RUNTIME=ON and rebuild "
                               "(docs/data-at-runtime.md)" % build)
        for name, k in BINARIES.items():
            if k != kind:
                continue
            p = find_in(build, name)
            if not p:
                raise ReleaseError("no %s in %s" % (name, build))
            if not has_mark(p, version):
                raise ReleaseError("%s isn't a %s build (no GDL_VERSION=%s in it): rebuild it" % (p, version, version))
            if name == "gdl.nro":
                check_nro(p, version)
            files[name] = p
        for name, k in OPTIONAL.items():
            p = find_in(build, name) if k == kind else None
            if p:
                files[name] = p
        if kind == "switch":
            for name, rel in SWITCH_NOTICES.items():
                p = os.path.join(ROOT, rel)
                if not os.path.isfile(p):
                    raise ReleaseError("the Switch's notices %s are missing" % rel)
                files[name] = p
        if kind == "pc":
            sdl = os.path.join(build, "_deps", "sdl2-src", "LICENSE.txt")
            if os.path.isfile(sdl):
                files[SDL_LICENCE] = sdl
            dlls = {n: find_in(build, n) for n in FFMPEG_DLLS}
            if any(dlls.values()):
                if not all(dlls.values()):
                    raise ReleaseError("%s has only some of FFmpeg's DLLs (%s): rebuild it" % (
                        build, ", ".join(n for n, p in dlls.items() if p)))
                files.update(dlls)
        if ffmpeg_built(build):
            src = os.path.join(ROOT, "build", "ffmpeg", "dl", FFMPEG_SOURCE)
            if not os.path.isfile(src):
                raise ReleaseError("%s was built with FFmpeg, but its source %s is missing: run "
                                   "tools/scripts/build_ffmpeg.py" % (build, src))
            files[FFMPEG_SOURCE] = src
    if not files:
        raise ReleaseError("nothing to release: give --pc-dir, --switch-dir, --linux-tarball, --mac-zip "
                           "and/or --android-apk")
    for name, rel in LICENCES.items():
        p = os.path.join(ROOT, rel)
        if not os.path.isfile(p):
            raise ReleaseError("licence text %s is missing" % rel)
        files[name] = p
    return files


def write_zip(path, top, members, deflate):
    """members: name in top/ -> source file. Sorted entries, fixed times and
    modes, so the same files always make the same bytes."""
    method = zipfile.ZIP_DEFLATED if deflate else zipfile.ZIP_STORED
    with zipfile.ZipFile(path, "w", method) as z:
        parts = top.split("/")
        for i in range(len(parts)):
            d = zipfile.ZipInfo("/".join(parts[:i + 1]) + "/", ZIP_TIME)
            d.create_system = 3
            d.external_attr = (0o40755 << 16) | 0x10
            z.writestr(d, b"")
        for name in sorted(members):
            zi = zipfile.ZipInfo(top + "/" + name, ZIP_TIME)
            zi.create_system = 3
            zi.external_attr = 0o100644 << 16
            zi.compress_type = method
            with open(members[name], "rb") as f:
                z.writestr(zi, f.read())


def check_zip(path, top, members):
    """The zip holds top/ and exactly members, byte for byte."""
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        files = sorted(n[len(top) + 1:] for n in names if not n.endswith("/"))
        if files != sorted(members) or any(not n.startswith(top.split("/")[0] + "/") for n in names):
            raise ReleaseError("%s holds %s, not %s" % (path, ", ".join(names), ", ".join(sorted(members))))
        for n, src in members.items():
            with open(src, "rb") as f:
                if z.read(top + "/" + n) != f.read():
                    raise ReleaseError("%s's %s isn't %s" % (path, n, src))


def package(files, tmp):
    """collect()'s files -> what is staged: the PC's files in the Windows zip,
    gdl.nro and its notices in the Switch zip (and gdl.nro alone for its
    updater), the Linux tarball, the Mac zip and FFmpeg's source as they are.
    The zips are made in tmp."""
    notices = {n: files[n] for n in list(LICENCES) + [SDL_LICENCE] if n in files}
    pub = {}
    if "gdl-launcher.exe" in files:
        pc = {n: p for n, p in files.items()
              if BINARIES.get(n) == "pc" or OPTIONAL.get(n) == "pc" or n in FFMPEG_DLLS}
        pc.update(notices)
        pub[WIN_ZIP] = os.path.join(tmp, WIN_ZIP)
        write_zip(pub[WIN_ZIP], WIN_TOP, pc, deflate=False)
        check_zip(pub[WIN_ZIP], WIN_TOP, pc)
    if "gdl.nro" in files:
        nx = dict(notices, **{n: files[n] for n in ["gdl.nro"] + list(SWITCH_NOTICES)})
        pub[SWITCH_ZIP] = os.path.join(tmp, SWITCH_ZIP)
        write_zip(pub[SWITCH_ZIP], SWITCH_TOP, nx, deflate=True)
        check_zip(pub[SWITCH_ZIP], SWITCH_TOP, nx)
        pub["gdl.nro"] = files["gdl.nro"]
    for n in (LINUX_ASSET, MAC_ZIP, ANDROID_APK, FFMPEG_SOURCE):
        if n in files:
            pub[n] = files[n]
    return pub


def tar_member(tarball, name):
    import tarfile
    with tarfile.open(tarball, "r:gz") as t:
        return t.extractfile(t.getmember(LINUX_TOP + "/" + name)).read()


def collect_symbols(version, files, switch_dir=None, linux_dir=None, mac_dsyms=()):
    """[(symbols path, published name in the symbols folder, binary, its
    sha256, id)], each matched to the binary that ships."""
    out = []
    for name in ("gdl.exe", "gdl-launcher.exe"):
        if name not in files:
            continue
        exe = files[name]
        try:
            info = binid.pe_info(exe)
        except binid.BinError as e:
            raise ReleaseError("%s (a RelWithDebInfo build has one; --no-symbols to stage without)" % e)
        pdb = info["pdb"] if os.path.isabs(info["pdb"]) and os.path.isfile(info["pdb"]) else None
        if not pdb:
            beside = os.path.join(os.path.dirname(exe), os.path.basename(info["pdb"].replace("\\", "/")))
            pdb = beside if os.path.isfile(beside) else None
        if not pdb:
            raise ReleaseError("no PDB for %s (it names %s): build RelWithDebInfo, or --no-symbols"
                               % (exe, info["pdb"]))
        if not binid.pdb_matches(pdb, info):
            raise ReleaseError("%s isn't %s's PDB (another build's GUID): rebuild" % (pdb, exe))
        ident = "pdb:%s%X" % (info["guid"], info["age"])
        h = sha256(exe)
        stem = os.path.splitext(name)[0]
        out.append((pdb, "pc/%s.pdb" % stem, name, h, ident))
        out.append((exe, "pc/%s" % name, name, h, ident))
    if "gdl.nro" in files:
        elf = find_in(switch_dir, "gdl.elf") if switch_dir else None
        if not elf:
            raise ReleaseError("no gdl.elf beside %s (--no-symbols to stage without)" % files["gdl.nro"])
        e = binid.elf_info(elf)
        nro = binid.nro_build_id(files["gdl.nro"])
        if not binid.nro_matches(nro, e["build_id"]):
            raise ReleaseError("%s (build id %s) isn't %s's (%s): rebuild" % (elf, e["build_id"],
                                                                               files["gdl.nro"], nro))
        if not e["debug"]:
            print("release: warning: %s has no DWARF; addresses resolve to functions only" % elf)
        out.append((elf, "switch/gdl.elf", "gdl.nro", sha256(files["gdl.nro"]), "build-id:" + e["build_id"]))
    if LINUX_ASSET in files:
        for name in LINUX_EXECUTABLES:
            full = find_in(linux_dir, name)
            if not full:
                raise ReleaseError("no unstripped %s in %s (--no-symbols to stage without)" % (name, linux_dir))
            e = binid.elf_info(full)
            shipped = tar_member(files[LINUX_ASSET], name)
            sid = binid.elf_build_id_bytes(shipped)
            if not e["build_id"] or e["build_id"] != sid:
                raise ReleaseError("%s (build id %s) isn't the tarball's %s (%s): package it again from this "
                                   "build" % (full, e["build_id"], name, sid))
            if not e["debug"]:
                raise ReleaseError("%s has no DWARF (.debug_info): configure RelWithDebInfo "
                                   "(linux_sysroot.py --configure does)" % full)
            out.append((full, "linux/%s" % name, name, hashlib.sha256(shipped).hexdigest(),
                        "build-id:" + e["build_id"]))
    # The Mac app (--mac-zip): a gdl.dSYM / gdl-launcher.dSYM bundle each,
    # matched by LC_UUID against the binary of that name inside the zip.
    if mac_dsyms and MAC_ZIP not in files:
        raise ReleaseError("--mac-dsym needs the release's --mac-zip, to match each dSYM to its binary")
    for bundle in mac_dsyms:
        bundle = os.path.abspath(bundle)
        if not (bundle.endswith(".dSYM") and os.path.isdir(bundle)):
            raise ReleaseError("--mac-dsym takes a .dSYM bundle, not %s" % bundle)
        name = os.path.basename(bundle)[:-5]
        if name not in ("gdl", "gdl-launcher"):
            raise ReleaseError("%s: a dSYM is gdl.dSYM or gdl-launcher.dSYM" % bundle)
        dwarf = os.path.join(bundle, "Contents", "Resources", "DWARF")
        inner = sorted(os.listdir(dwarf)) if os.path.isdir(dwarf) else []
        if len(inner) != 1:
            raise ReleaseError("%s has no single DWARF file in Contents/Resources/DWARF" % bundle)
        with zipfile.ZipFile(files[MAC_ZIP]) as z:
            shipped = z.read(MAC_APP + "/Contents/MacOS/" + name)
        with open(os.path.join(dwarf, inner[0]), "rb") as f:
            dsym_data = f.read()
        try:
            have, want = binid.macho_uuids(dsym_data), binid.macho_uuids(shipped)
        except binid.BinError as e:
            raise ReleaseError("%s or the zip's %s: %s" % (bundle, name, e))
        if have != want:
            raise ReleaseError("%s (UUID %s) isn't the zip's %s (%s): use the dSYM from the same build"
                               % (bundle, ", ".join(sorted(have)), name, ", ".join(sorted(want))))
        out.append((os.path.join(dwarf, inner[0]), "mac/%s.dSYM/Contents/Resources/DWARF/%s" % (name, inner[0]),
                    name, hashlib.sha256(shipped).hexdigest(), "uuid:" + ",".join(sorted(want))))
    return out


def inside(a, b):
    a, b = os.path.normcase(os.path.abspath(a)), os.path.normcase(os.path.abspath(b))
    return a == b or a.startswith(b.rstrip(os.sep) + os.sep)


def write_symbols(version, entries, sym_dir, out):
    """Copy them into sym_dir with SYMBOLS.txt; never in the staging folder."""
    if inside(sym_dir, out) or inside(out, sym_dir):
        raise ReleaseError("the symbols folder %s and the staging folder %s must be apart" % (sym_dir, out))
    if os.path.isdir(sym_dir):
        if os.listdir(sym_dir) and not os.path.isfile(os.path.join(sym_dir, SYMBOLS_LIST)):
            raise ReleaseError("%s holds files that aren't a symbols folder; refusing to clear it" % sym_dir)
        shutil.rmtree(sym_dir)
    os.makedirs(sym_dir)
    lines = ["# Legacy Unbound %s debug symbols: private, never shipped (docs/symbols.md)" % version,
             "# sha256  file  binary  binary-sha256  id"]
    for src, rel, binary, bsha, ident in entries:
        dst = os.path.join(sym_dir, *rel.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
        lines.append("%s  %s  %s  %s  %s" % (sha256(dst), rel, binary, bsha, ident))
    with open(os.path.join(sym_dir, SYMBOLS_LIST), "w", encoding="ascii", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return lines[2:]


def upload_symbols(version, sym_dir, repo=SYMBOLS_REPO, gh=None):
    """A zip of the folder on a draft release symbols-v<version> of the
    private repository. Refuses the public one, a repository gh doesn't
    report private, and a release that is already there."""
    if repo == DEFAULT_REPO or repo != SYMBOLS_REPO:
        raise ReleaseError("symbols go only to %s, not %s" % (SYMBOLS_REPO, repo))
    gh = gh or shutil.which("gh")
    if not gh:
        raise ReleaseError("gh isn't installed")
    p = subprocess.run([gh, "repo", "view", repo, "--json", "visibility"], capture_output=True, text=True)
    try:
        vis = json.loads(p.stdout).get("visibility", "")
    except ValueError:
        vis = ""
    if p.returncode or vis.upper() != "PRIVATE":
        raise ReleaseError("%s isn't reported private (%s); not uploading symbols" % (repo, vis or p.stderr.strip()))
    tag = "symbols-v" + version
    if subprocess.run([gh, "release", "view", tag, "--repo", repo], capture_output=True).returncode == 0:
        raise ReleaseError("%s already has a release %s; delete the draft by hand to replace it" % (repo, tag))
    zpath = os.path.join(os.path.dirname(os.path.abspath(sym_dir)), "symbols-%s.zip" % version)
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for dirpath, _, names in os.walk(sym_dir):
            for n in sorted(names):
                full = os.path.join(dirpath, n)
                z.write(full, os.path.join(version, os.path.relpath(full, sym_dir)))
    cmd = [gh, "release", "create", tag, "--repo", repo, "--draft", "--title", tag,
           "--notes", "Debug symbols for %s (tools/symbolize.py). Private: never attach to a public release."
           % version, zpath]
    print("$ " + " ".join(cmd))
    if subprocess.run(cmd).returncode:
        raise ReleaseError("gh release create %s failed" % tag)
    return zpath


def check_staging(out):
    bad = []
    for dirpath, dirs, names in os.walk(out):
        for d in dirs:
            bad.append(os.path.relpath(os.path.join(dirpath, d), out) + os.sep)
        for n in names:
            rel = os.path.relpath(os.path.join(dirpath, n), out)
            if dirpath != out or n not in ALLOWED or forbidden(n):
                bad.append(rel)
    if bad:
        raise ReleaseError("not on the release allow-list, refusing: " + ", ".join(sorted(bad)))


def stage(version, files, out):
    if os.path.isdir(out):
        check_staging(out)                      # stop before touching a folder with anything else in it
        for n in os.listdir(out):
            os.remove(os.path.join(out, n))
    os.makedirs(out, exist_ok=True)
    for name in sorted(files):
        if name not in ALLOWED or forbidden(name):
            raise ReleaseError("%s is not on the release allow-list" % name)
        shutil.copyfile(files[name], os.path.join(out, name))
    sums = "".join("%s  %s\n" % (sha256(os.path.join(out, n)), n) for n in sorted(files))
    with open(os.path.join(out, "SHA256SUMS"), "w", encoding="ascii", newline="\n") as f:
        f.write(sums)
    check_staging(out)
    return sorted(files) + ["SHA256SUMS"]


def print_replies(version):
    """The public issues and pull requests this release closes, with a
    draft reply for each (tools/release_issues.py; read-only). Never stops
    the release: a failure is a warning."""
    try:
        import release_issues
        out = os.path.join(ROOT, "build", "release-replies", version)
        for ln in release_issues.summary(version, release_issues.previous_tag(version), out):
            print(ln)
    except Exception as e:  # the network, git: the drafts can be made later by hand
        print("replies: not drafted (%s); run tools/release_issues.py --version %s" % (e, version))


def rc_gate(out, statuses=None):
    """None when the release commit (HEAD) has both machines' rc-check
    statuses as successes for this staging's SHA256SUMS, else why not.
    statuses stands in for GitHub's in the self-test."""
    import ci_status
    import rc_check
    sums = rc_check.digest(out)
    if statuses is None:
        name, tok = ci_status.repo(ROOT), ci_status.token()
        if not name or not tok:
            return "no %s repo or token to read the statuses with" % ci_status.ACCOUNT
        statuses = ci_status.newest(name, ci_status.head(ROOT), tok)
    return rc_check.gate(statuses, sums)


def publish(version, out, names, repo):
    gh = shutil.which("gh")
    if not gh:
        raise ReleaseError("gh isn't installed")
    tag = "v" + version
    cmd = [gh, "release", "create", tag, "--repo", repo, "--draft", "--title", tag,
           "--notes", "Legacy Unbound %s. Bring your own disc." % tag]
    cmd += [os.path.join(out, n) for n in names]
    print("$ " + " ".join(cmd))
    if subprocess.run(cmd).returncode:
        raise ReleaseError("gh release create failed")


def run(args):
    version = re.sub(r"^[vV]", "", args.version or "")
    if not version_ok(version):
        raise ReleaseError("--version must be dotted integers (1.2.0), not %r" % args.version)
    pc = None if args.no_pc else os.path.abspath(args.pc_dir)
    nx = None if args.no_switch else os.path.abspath(args.switch_dir)
    out = os.path.abspath(args.out or os.path.join(ROOT, "build", "release", version))
    mac = None if getattr(args, "no_mac", False) else getattr(args, "mac_zip", None)
    if not mac and not getattr(args, "no_mac", False):
        raise ReleaseError("--mac-zip is required: the Mac app's %s from tools/scripts/package_macos.py on a "
                           "Mac (docs/macos.md), or --no-mac to release without it" % MAC_ZIP)
    apk = None if getattr(args, "no_android", False) else getattr(args, "android_apk", None)
    if not apk and not getattr(args, "no_android", False):
        raise ReleaseError("--android-apk is required: the release-signed %s from tools/scripts/android.py "
                           "build --release (docs/android.md), or --no-android to release without it"
                           % ANDROID_APK)
    xbe = getattr(args, "xbe", None)
    if args.publish and not xbe:
        raise ReleaseError("--publish needs --xbe (the player's default.xbe): every shipped executable is "
                           "scanned for the game's data tables first")
    files = collect(version, pc, nx, args.linux_tarball and os.path.abspath(args.linux_tarball),
                    args.linux_dir and os.path.abspath(args.linux_dir), mac and os.path.abspath(mac),
                    apk and os.path.abspath(apk))
    ztmp = tempfile.mkdtemp(prefix="gdl-release-zip-")
    try:
        return run_packaged(args, version, pc, nx, out, xbe, files, package(files, ztmp))
    finally:
        shutil.rmtree(ztmp, ignore_errors=True)


def run_packaged(args, version, pc, nx, out, xbe, files, pub):
    if xbe:
        # Any build's gen folder will do: the tables are the same source.
        gen = getattr(args, "gen", None) or next(
            (os.path.join(b, "gen") for b in (pc, nx, args.linux_dir and os.path.abspath(args.linux_dir))
             if b and os.path.isdir(os.path.join(b, "gen"))), None)
        for ln in data_scan(pub, os.path.abspath(xbe), gen and os.path.abspath(gen),
                            getattr(args, "scanner", DATASCAN)):
            print(ln)
    sym_dir = None
    if not args.no_symbols:
        entries = collect_symbols(version, files, nx, args.linux_dir and os.path.abspath(args.linux_dir),
                                  args.mac_dsym or ())
        sym_dir = os.path.abspath(args.symbols_dir or os.path.join(ROOT, "build", "symbols", version))
    elif args.symbols_upload:
        raise ReleaseError("--symbols-upload needs the symbols (drop --no-symbols)")
    names = stage(version, pub, out)
    print("staged v%s in %s:" % (version, out))
    for n in names:
        p = os.path.join(out, n)
        print("  %-34s %10d  %s" % (n, os.path.getsize(p), sha256(p)[:16]))
    if sym_dir:
        kept = write_symbols(version, entries, sym_dir, out)
        print("symbols for v%s in %s (private, not staged):" % (version, sym_dir))
        for ln in kept:
            f = ln.split("  ")
            print("  %-34s for %-17s %s" % (f[1], f[2], f[4]))
        if args.symbols_upload:
            z = upload_symbols(version, sym_dir, gh=getattr(args, "gh", None))
            print("symbols %s on a draft release symbols-v%s of %s" % (z, version, SYMBOLS_REPO))
    if not args.publish:
        print("dry run: would create draft release v%s on %s with the %d files above "
              "(--publish to upload)" % (version, args.repo, len(names)))
        print("next: tools/rc_check.py --staged %s --version %s --disc <disc> --post on the PC and on the "
              "Mac (a copy of this folder), then the device checks in %s" % (
                  out, version, os.path.join("docs", "release-checklist.md")))
        if getattr(args, "replies", False):
            print_replies(version)
        return 0
    if getattr(args, "skip_rc_check", False):
        print("release: WARNING: --skip-rc-check: publishing without the release-candidate gate "
              "(tools/rc_check.py); for emergencies only", file=sys.stderr)
    else:
        why = rc_gate(out)
        if why:
            raise ReleaseError("the release-candidate gate: %s (docs/release.md, \"6. The release-candidate "
                               "gate\"; --skip-rc-check only in an emergency)" % why)
    publish(version, out, names, args.repo)
    print("draft release v%s created on %s; publish it on GitHub when it has been tried" % (version, args.repo))
    if getattr(args, "replies", False):
        print_replies(version)
    return 0


def self_test():
    """Fake builds in a temporary folder: a good stage, then each refusal."""
    tmp = tempfile.mkdtemp(prefix="gdl-release-test-")
    try:
        def build(name, version, files, runtime="ON"):
            d = os.path.join(tmp, name)
            os.makedirs(os.path.join(d, "RelWithDebInfo"))
            with open(os.path.join(d, "CMakeCache.txt"), "w") as f:
                f.write("GDL_VERSION:STRING=%s\n" % version)
                if runtime is not None:
                    f.write("GDL_DATA_AT_RUNTIME:BOOL=%s\n" % runtime)
            for rel, data in files.items():
                with open(os.path.join(d, rel), "wb") as f:
                    f.write(data)
            return d

        raw_mark = lambda v: b"...GDL_VERSION=" + v.encode() + b"\0..."
        guids = {}

        def pe(v, pdb_name):
            g = hashlib.md5(pdb_name.encode() + v.encode()).digest()
            guids[pdb_name] = g
            return binid.fake_pe(g, 1, pdb_name, raw_mark(v))

        mark = lambda v: b"MZ" + raw_mark(v)
        pc = build("pc", "v1.2.0", {"gdl-launcher.exe": pe("1.2.0", "gdl-launcher.pdb"),
                                    os.path.join("RelWithDebInfo", "gdl.exe"): pe("1.2.0", "gdl.pdb"),
                                    "default.xbe": b"game file, never shipped"})
        with open(os.path.join(pc, "gdl-launcher.pdb"), "wb") as f:
            f.write(binid.fake_pdb(guids["gdl-launcher.pdb"]))
        with open(os.path.join(pc, "RelWithDebInfo", "gdl.pdb"), "wb") as f:
            f.write(binid.fake_pdb(guids["gdl.pdb"]))
        nx_id = b"\x11" * 20

        def nro(build_id, version, title=NRO_TITLE, nacp_version=None, romfs=b""):
            """binid's fake NRO with an asset section: icon, NACP, romfs."""
            body = bytearray(binid.fake_nro(build_id, raw_mark(version)))
            struct.pack_into("<I", body, 0x18, len(body))
            nacp = bytearray(0x4000)
            t = title.encode()
            nacp[0:len(t)] = t
            v = (nacp_version or version).encode()
            nacp[0x3060:0x3060 + len(v)] = v
            icon = b"\xff\xd8icon"
            hdr = 0x38
            aset = (b"ASET" + struct.pack("<I", 0) +
                    struct.pack("<6Q", hdr, len(icon), hdr + len(icon), len(nacp),
                                hdr + len(icon) + len(nacp), len(romfs)))
            return bytes(body) + aset + icon + bytes(nacp) + romfs

        nx = build("nx", "1.2.0", {"gdl.nro": nro(nx_id, "1.2.0"),
                                   "gdl.elf": binid.fake_elf(nx_id, machine=0xB7),
                                   "hd-textures.gtp": b"pack, never shipped"})

        import io
        import tarfile

        def tarball(name, version, extra=(), link=None, skip=(), gdl_body=b""):
            """package_linux.py's shape; extra adds (path, data) members,
            skip leaves top-level names out, gdl_body goes into gdl."""
            d = os.path.join(tmp, name)
            os.makedirs(d)
            path = os.path.join(d, LINUX_ASSET)
            with tarfile.open(path, "w:gz") as t:
                def add(rel, data=b"", kind=None, target=None):
                    info = tarfile.TarInfo(LINUX_TOP + ("/" + rel if rel else ""))
                    if kind == "dir":
                        info.type = tarfile.DIRTYPE
                        t.addfile(info)
                    elif kind == "link":
                        info.type = tarfile.SYMTYPE
                        info.linkname = target
                        t.addfile(info)
                    else:
                        info.size = len(data)
                        t.addfile(info, io.BytesIO(data))
                add("", kind="dir")
                add("gdl", binid.fake_elf(b"\x22" * 20, False, raw_mark(version) + gdl_body))
                add("gdl-launcher", binid.fake_elf(b"\x33" * 20, False, raw_mark(version)))
                add("README-linux.txt", b"readme")
                for n in list(LICENCES) + [FFMPEG_SOURCE]:
                    if n not in skip:
                        add(n, b"licence or source")
                add("lib", kind="dir")
                add("lib/libavutil.so.59.39.100", b"\x7fELF")
                add("lib/libavutil.so.59", kind="link", target=link or "libavutil.so.59.39.100")
                for rel, data in extra:
                    add(rel, data)
            return path

        lx_dir = build("lx", "1.2.0", {"gdl": binid.fake_elf(b"\x22" * 20, True, raw_mark("1.2.0")),
                                       "gdl-launcher": binid.fake_elf(b"\x33" * 20, True, raw_mark("1.2.0"))})
        lx = tarball("lx-tar", "1.2.0")
        sym = os.path.join(tmp, "symbols", "1.2.0")
        ns = argparse.Namespace(version="v1.2.0", pc_dir=pc, switch_dir=nx, out=os.path.join(tmp, "out"),
                                no_pc=False, no_switch=False, publish=False, repo=DEFAULT_REPO,
                                linux_tarball=lx, linux_dir=lx_dir, no_mac=True, mac_zip=None,
                                no_android=True, android_apk=None, symbols_dir=sym,
                                no_symbols=False, symbols_upload=False, mac_dsym=[])
        assert run(ns) == 0
        got = sorted(os.listdir(ns.out))
        want = sorted([WIN_ZIP, SWITCH_ZIP, "gdl.nro", LINUX_ASSET, "SHA256SUMS"])
        assert got == want, got
        # The Windows zip: the PC's files and the licence texts in one
        # folder, stored, and the same bytes from the same files.
        with zipfile.ZipFile(os.path.join(ns.out, WIN_ZIP)) as z:
            infos = z.infolist()
            win = {i.filename: z.read(i) for i in infos}
        assert sorted(win) == sorted([WIN_TOP + "/"] + [WIN_TOP + "/" + n for n in
                                     ["gdl-launcher.exe", "gdl.exe"] + list(LICENCES)]), sorted(win)
        assert all(i.compress_type == zipfile.ZIP_STORED and i.date_time == ZIP_TIME for i in infos)
        with open(os.path.join(pc, "gdl-launcher.exe"), "rb") as f:
            assert win[WIN_TOP + "/gdl-launcher.exe"] == f.read()
        first = sha256(os.path.join(ns.out, WIN_ZIP))
        assert run(ns) == 0 and sha256(os.path.join(ns.out, WIN_ZIP)) == first, "the Windows zip isn't reproducible"
        # The Switch zip: gdl.nro and its notices under switch/gdl/; the loose
        # gdl.nro is the same file.
        with zipfile.ZipFile(os.path.join(ns.out, SWITCH_ZIP)) as z:
            sw = sorted(n for n in z.namelist() if not n.endswith("/"))
            assert z.read(SWITCH_TOP + "/gdl.nro") == open(os.path.join(ns.out, "gdl.nro"), "rb").read()
        assert sw == sorted(SWITCH_TOP + "/" + n for n in ["gdl.nro"] + list(LICENCES) + list(SWITCH_NOTICES)), sw
        # The symbols: beside, never in, the staging folder; each matched.
        with open(os.path.join(sym, SYMBOLS_LIST)) as f:
            rows = [ln.split("  ") for ln in f.read().splitlines() if not ln.startswith("#")]
        kept = sorted(r[1] for r in rows)
        assert kept == ["linux/gdl", "linux/gdl-launcher", "pc/gdl-launcher.exe", "pc/gdl-launcher.pdb",
                        "pc/gdl.exe", "pc/gdl.pdb", "switch/gdl.elf"], kept
        for r in rows:
            assert r[0] == sha256(os.path.join(sym, *r[1].split("/"))), r
        by = {r[1]: r for r in rows}
        assert by["switch/gdl.elf"][4] == "build-id:" + "11" * 20
        assert by["switch/gdl.elf"][3] == sha256(os.path.join(ns.out, "gdl.nro"))
        assert by["pc/gdl.pdb"][3] == hashlib.sha256(win[WIN_TOP + "/gdl.exe"]).hexdigest()
        assert by["linux/gdl"][4] == "build-id:" + "22" * 20
        assert not any(n.lower().endswith((".pdb", ".elf")) for n in os.listdir(ns.out))
        with open(os.path.join(ns.out, "SHA256SUMS")) as f:
            lines = f.read().splitlines()
        assert len(lines) == len(want) - 1 and all(re.fullmatch(r"[0-9a-f]{64}  \S+", ln) for ln in lines)

        def refused(why, **kw):
            n = argparse.Namespace(**dict(vars(ns), **kw))
            try:
                run(n)
            except ReleaseError as e:
                print("refused as it should: %s" % e)
                return
            raise AssertionError("not refused: " + why)

        with open(os.path.join(ns.out, "hd-textures.gtp"), "wb") as f:
            f.write(b"x")
        refused("a texture pack in the staging folder")
        os.remove(os.path.join(ns.out, "hd-textures.gtp"))
        refused("a dev version", version="dev")
        refused("another version than the builds'", version="1.3.0")
        stale = build("stale", "1.2.0", {"gdl-launcher.exe": mark("1.1.0"),
                                         os.path.join("RelWithDebInfo", "gdl.exe"): mark("1.2.0")})
        refused("a binary from another version", pc_dir=stale)
        refused("a missing gdl.nro", switch_dir=pc)
        tables = {"gdl.nro": mark("1.2.0")}
        refused("a Switch build with the data tables compiled in",
                switch_dir=build("nx-off", "1.2.0", tables, "OFF"))
        refused("a build that never set GDL_DATA_AT_RUNTIME",
                switch_dir=build("nx-unset", "1.2.0", tables, None))
        refused("a PC build with the data tables compiled in",
                pc_dir=build("pc-off", "1.2.0", {"gdl-launcher.exe": mark("1.2.0"),
                                                 os.path.join("RelWithDebInfo", "gdl.exe"): mark("1.2.0")}, "OFF"))
        refused("a Linux tarball with the disc in it",
                linux_tarball=tarball("lx-disc", "1.2.0", [("disc/default.xbe", b"game file, never shipped")]))
        refused("a Linux tarball with a file not on its list",
                linux_tarball=tarball("lx-extra", "1.2.0", [("notes.txt", b"x")]))
        refused("a Linux tarball whose lib/ links out of the folder",
                linux_tarball=tarball("lx-link", "1.2.0", link="../../../etc/passwd"))
        refused("a Linux tarball from another version", linux_tarball=tarball("lx-old", "1.1.0"))
        refused("a Linux build with the data tables compiled in",
                linux_dir=build("lx-off", "1.2.0", {"gdl": mark("1.2.0")}, "OFF"))
        refused("a Linux tarball without its build folder", linux_dir=None)
        refused("a Linux tarball without a licence text",
                linux_tarball=tarball("lx-nolic", "1.2.0", skip=("LICENSE.txt",)))
        refused("a Linux tarball with FFmpeg's libraries but not its source",
                linux_tarball=tarball("lx-nosrc", "1.2.0", extra=[("lib/libavcodec.so.61", b"\x7fELF")],
                                      skip=(FFMPEG_SOURCE,)))
        refused("--publish without the data scan", publish=True)
        # The data scan, through a stand-in for datascan.py: any executable
        # holding "GAMEVALUES" is a hit. The Linux folder's gdl and
        # gdl-launcher are unpacked and scanned beside gdl.exe and gdl.nro.
        fake_scan = os.path.join(tmp, "fake_datascan.py")
        with open(fake_scan, "w") as f:
            f.write("import sys\nbins = sys.argv[sys.argv.index('none') + 1:]\nhit = 0\n"
                    "for b in bins:\n    n = int(b'GAMEVALUES' in open(b, 'rb').read())\n    hit += n\n"
                    "    print('datascan: %s: %d of 1 runs found' % (b, n))\n"
                    "print('datascan: ' + ('FAIL' if hit else 'PASS') + ' (want none)')\nsys.exit(1 if hit else 0)\n")
        xbe = os.path.join(tmp, "default.xbe")
        with open(xbe, "wb") as f:
            f.write(b"stand-in")
        os.makedirs(os.path.join(pc, "gen"))
        scan = dict(xbe=xbe, gen=None, scanner=fake_scan)
        files = collect("1.2.0", pc, nx, lx, lx_dir)
        stmp = tempfile.mkdtemp(dir=tmp)
        labels = [t[0] for t in scan_targets(package(files, stmp), stmp)]
        assert labels == ["gdl.exe", "gdl-launcher.exe", "gdl.nro", "linux/gdl", "linux/gdl-launcher"], labels
        assert run(argparse.Namespace(**dict(vars(ns), **scan))) == 0
        refused("a Linux gdl holding the game's data",
                linux_tarball=tarball("lx-tables", "1.2.0", gdl_body=b"GAMEVALUES"), **scan)
        refused("a scan with no XBE", **dict(scan, xbe=os.path.join(tmp, "none.xbe")))
        # Symbols that aren't the shipped binaries', or would land in staging.
        other = build("pc-pdb", "1.2.0", {"gdl-launcher.exe": pe("1.2.0", "gdl-launcher.pdb"),
                                          os.path.join("RelWithDebInfo", "gdl.exe"): pe("1.2.0", "gdl.pdb")})
        with open(os.path.join(other, "gdl-launcher.pdb"), "wb") as f:
            f.write(binid.fake_pdb(b"\x99" * 16))
        with open(os.path.join(other, "RelWithDebInfo", "gdl.pdb"), "wb") as f:
            f.write(binid.fake_pdb(guids["gdl.pdb"]))
        refused("another build's PDB", pc_dir=other)
        os.remove(os.path.join(other, "gdl-launcher.pdb"))
        refused("a PC build without its PDB", pc_dir=other)
        refused("another build's gdl.elf", switch_dir=build("nx-elf", "1.2.0", {
            "gdl.nro": nro(nx_id, "1.2.0"), "gdl.elf": binid.fake_elf(b"\x44" * 20)}))
        nx_elf = binid.fake_elf(nx_id, machine=0xB7)
        refused("a gdl.nro whose NACP names another version", switch_dir=build("nx-nacp", "1.2.0", {
            "gdl.nro": nro(nx_id, "1.2.0", nacp_version="1.1.0"), "gdl.elf": nx_elf}))
        refused("a gdl.nro under another title", switch_dir=build("nx-title", "1.2.0", {
            "gdl.nro": nro(nx_id, "1.2.0", title="gdl-port"), "gdl.elf": nx_elf}))
        refused("a gdl.nro with files in its romfs", switch_dir=build("nx-romfs", "1.2.0", {
            "gdl.nro": nro(nx_id, "1.2.0", romfs=b"RomFS"), "gdl.elf": nx_elf}))
        refused("a gdl.nro without its NACP", switch_dir=build("nx-bare", "1.2.0", {
            "gdl.nro": binid.fake_nro(nx_id, raw_mark("1.2.0")), "gdl.elf": nx_elf}))
        refused("a Linux build folder that isn't the tarball's", linux_dir=build("lx-other", "1.2.0", {
            "gdl": binid.fake_elf(b"\x55" * 20), "gdl-launcher": binid.fake_elf(b"\x33" * 20)}))
        refused("a stripped Linux build folder", linux_dir=build("lx-strip", "1.2.0", {
            "gdl": binid.fake_elf(b"\x22" * 20, False), "gdl-launcher": binid.fake_elf(b"\x33" * 20, False)}))
        refused("symbols inside the staging folder", symbols_dir=os.path.join(ns.out, "sym"))
        try:
            upload_symbols("1.2.0", sym, repo=DEFAULT_REPO)
            raise AssertionError("not refused: symbols to the public repository")
        except ReleaseError as e:
            print("refused as it should: %s" % e)
        # A stand-in gh that reports the repository public: nothing uploaded.
        fake_gh = os.path.join(tmp, "gh.py")
        with open(fake_gh, "w") as f:
            f.write("import sys\nif sys.argv[1:3] == ['repo', 'view']: print('{\"visibility\":\"PUBLIC\"}')\n"
                    "else: open(sys.argv[0] + '.called', 'w').write(' '.join(sys.argv))\n")
        gh_cmd = os.path.join(tmp, "gh.cmd" if os.name == "nt" else "gh.sh")
        with open(gh_cmd, "w") as f:
            f.write('@"%s" "%s" %%*\n' % (sys.executable, fake_gh) if os.name == "nt"
                    else '#!/bin/sh\nexec "%s" "%s" "$@"\n' % (sys.executable, fake_gh))
        os.chmod(gh_cmd, 0o755)
        try:
            upload_symbols("1.2.0", sym, gh=gh_cmd)
            raise AssertionError("not refused: symbols to a repository gh reports public")
        except ReleaseError as e:
            print("refused as it should: %s" % e)
        assert not os.path.exists(fake_gh + ".called"), "gh release create ran"

        # The Mac zip: staged with its SHA256SUMS line beside the rest.
        def mac(name, version, extra=None, dirname=MAC_ZIP, uuids=None, skip=(), gdl_body=b""):
            d = os.path.join(tmp, name)
            os.makedirs(d)
            p = os.path.join(d, dirname)
            with zipfile.ZipFile(p, "w") as z:
                z.writestr(MAC_APP + "/Contents/Info.plist",
                           plistlib.dumps({"CFBundleShortVersionString": version}))
                z.writestr(MAC_APP + "/Contents/Frameworks/libavcodec.61.dylib", b"\xcf\xfa\xed\xfe")
                for n in list(LICENCES) + [FFMPEG_SOURCE]:
                    if n not in skip:
                        z.writestr(MAC_APP + "/Contents/Resources/" + n, b"licence or source")
                for exe in ("gdl-launcher", "gdl"):
                    body = (binid.fake_macho(uuids[exe], raw_mark(version)) if uuids else mark(version))
                    z.writestr(MAC_APP + "/Contents/MacOS/" + exe, body + (gdl_body if exe == "gdl" else b""))
                for rel, data in (extra or {}).items():
                    z.writestr(rel, data)
            return p

        def dsym(name, exe, uuid16):
            d = os.path.join(tmp, name, exe + ".dSYM", "Contents", "Resources", "DWARF")
            os.makedirs(d)
            with open(os.path.join(d, exe), "wb") as f:
                f.write(binid.fake_macho(uuid16, b"dwarf"))
            return os.path.join(tmp, name, exe + ".dSYM")

        refused("no Mac zip and no --no-mac", no_mac=False)
        ns = argparse.Namespace(**dict(vars(ns), mac_zip=mac("mac", "1.2.0"), no_mac=False))
        assert run(ns) == 0
        got = sorted(os.listdir(ns.out))
        assert got == sorted(want + [MAC_ZIP]), got
        with open(os.path.join(ns.out, "SHA256SUMS")) as f:
            assert any(ln.endswith("  " + MAC_ZIP) for ln in f.read().splitlines())
        refused("a Mac zip of another version", mac_zip=mac("mac-old", "1.1.0"))
        refused("a Mac zip with the disc in it",
                mac_zip=mac("mac-disc", "1.2.0", {MAC_APP + "/Contents/MacOS/disc/default.xbe": b"x"}))
        refused("a Mac zip with more than the app", mac_zip=mac("mac-more", "1.2.0", {"notes.txt": b"x"}))
        refused("a Mac zip with an AppleDouble file in the app",
                mac_zip=mac("mac-ad", "1.2.0", {MAC_APP + "/Contents/MacOS/._gdl": b"x"}))
        refused("a Mac zip with a __MACOSX folder",
                mac_zip=mac("mac-osx", "1.2.0", {"__MACOSX/" + MAC_APP + "/._Contents": b"x"}))
        refused("a Mac zip under another name", mac_zip=mac("mac-name", "1.2.0", dirname="other.zip"))
        refused("a Mac app without a licence text", mac_zip=mac("mac-nolic", "1.2.0", skip=("NOTICE.md",)))
        refused("a Mac app with FFmpeg's libraries but not its source",
                mac_zip=mac("mac-nosrc", "1.2.0", skip=(FFMPEG_SOURCE,)))
        # The Android APK: staged as is, with FFmpeg's source beside its
        # libraries, and its libmain.so scanned.
        def apk(name, version, extra=None, filename=ANDROID_APK, skip=(), lib_body=b"", ffmpeg=True):
            d = os.path.join(tmp, name)
            os.makedirs(d)
            p = os.path.join(d, filename)
            with zipfile.ZipFile(p, "w") as z:
                z.writestr("AndroidManifest.xml", b"\x03\x00\x08\x00")
                z.writestr(ANDROID_LIB + "libmain.so", b"\x7fELF" + raw_mark(version) + lib_body)
                if ffmpeg:
                    z.writestr(ANDROID_LIB + "libavcodec.so", b"\x7fELF")
                for n in LICENCES:
                    if n not in skip:
                        z.writestr(ANDROID_LICENCES + n, b"licence")
                for rel, data in (extra or {}).items():
                    z.writestr(rel, data)
            return p

        refused("no Android APK and no --no-android", no_android=False, android_apk=None)
        src_dl = os.path.join(ROOT, "build", "ffmpeg", "dl", FFMPEG_SOURCE)
        have_src = os.path.isfile(src_dl)
        a_ns = argparse.Namespace(**dict(vars(ns), android_apk=apk("apk", "1.2.0", ffmpeg=have_src),
                                         no_android=False))
        assert run(a_ns) == 0
        got = sorted(os.listdir(a_ns.out))
        assert ANDROID_APK in got and (FFMPEG_SOURCE in got) == have_src, got
        refused("an APK of another version", android_apk=apk("apk-old", "1.1.0"), no_android=False)
        refused("an APK with the disc in it", no_android=False,
                android_apk=apk("apk-disc", "1.2.0", {"assets/disc/default.xbe": b"x"}))
        refused("an APK with 32-bit libraries", no_android=False,
                android_apk=apk("apk-arm32", "1.2.0", {"lib/armeabi-v7a/libmain.so": b"\x7fELF"}))
        refused("an APK without a licence text", no_android=False,
                android_apk=apk("apk-nolic", "1.2.0", skip=("NOTICE.md",)))
        refused("an APK under another name", no_android=False,
                android_apk=apk("apk-name", "1.2.0", filename="app-release.apk"))
        refused("an Android libmain.so holding the game's data", no_android=False,
                android_apk=apk("apk-tables", "1.2.0", lib_body=b"GAMEVALUES", ffmpeg=have_src), **scan)
        # The Mac app's executables are scanned too.
        mtmp = tempfile.mkdtemp(dir=tmp)
        labels = [t[0] for t in scan_targets(package(collect("1.2.0", pc, nx, lx, lx_dir, ns.mac_zip), mtmp),
                                             mtmp)]
        assert labels[-2:] == ["linux/gdl", "linux/gdl-launcher"] and "mac/gdl" in labels, labels
        refused("a Mac gdl holding the game's data", mac_zip=mac("mac-tables", "1.2.0", gdl_body=b"GAMEVALUES"),
                **scan)
        refused("a PC gdl.exe holding the game's data (scanned inside the Windows zip)",
                pc_dir=build("pc-tables", "1.2.0", {"gdl-launcher.exe": pe("1.2.0", "gdl-launcher.pdb"),
                                                    os.path.join("RelWithDebInfo", "gdl.exe"):
                                                    pe("1.2.0", "gdl.pdb") + b"GAMEVALUES"}), **scan)
        # The Mac's dSYMs: each matched by LC_UUID to the zip's binary.
        uu = {"gdl": b"\x66" * 16, "gdl-launcher": b"\x77" * 16}
        mzip = mac("mac-uuid", "1.2.0", uuids=uu)
        good = [dsym("dsym-good", "gdl", uu["gdl"]), dsym("dsym-good", "gdl-launcher", uu["gdl-launcher"])]
        assert run(argparse.Namespace(**dict(vars(ns), mac_zip=mzip, mac_dsym=good))) == 0
        with open(os.path.join(sym, SYMBOLS_LIST)) as f:
            text = f.read()
        assert "mac/gdl.dSYM/Contents/Resources/DWARF/gdl  gdl  " in text, text
        assert "uuid:" + "66666666-6666-6666-6666-666666666666" in text, text
        assert not any(n.lower().endswith(".dsym") for n in os.listdir(ns.out))
        refused("a dSYM from another build", mac_zip=mzip, mac_dsym=[dsym("dsym-other", "gdl", b"\x88" * 16)])
        refused("a dSYM without the Mac zip", mac_zip=None, no_mac=True, mac_dsym=good[:1])
        refused("a dSYM of another name", mac_zip=mzip, mac_dsym=[dsym("dsym-name", "other", uu["gdl"])])
        # The asset names here are the ones the updaters look for.
        def define(rel, name):
            with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
                m = re.search(r'#define\s+%s\s+"([^"]+)"' % name, f.read())
            assert m, "%s defines no %s" % (rel, name)
            return m.group(1)
        assert define("launcher/lc_update.h", "LC_MAC_ASSET") == MAC_ZIP
        # The public tree has no android/.
        gradle = os.path.join(ROOT, "android", "app", "build.gradle")
        if os.path.exists(gradle):
            with open(gradle, encoding="utf-8") as f:
                gradle = f.read()
            for n, rel in LICENCES.items():
                assert '"%s": "%s"' % (n, rel) in gradle, "android/app/build.gradle's licences lack %s" % n
        assert define("launcher/lc_update.h", "LC_MAC_APP") == MAC_APP
        assert define("launcher/lc_update.h", "LC_WIN_ASSET") == WIN_ZIP
        assert define("launcher/lc_update.h", "LC_WIN_TOP") == WIN_TOP
        assert define("include/gdl_update.h", "GDL_UPDATE_LINUX_ASSET") == LINUX_ASSET
        assert define("src/update/update_linux.c", "TOP_DIR") == LINUX_TOP
        with open(os.path.join(ROOT, "launcher", "lc_update.c"), encoding="utf-8") as f:
            m = re.search(r"lc_update_files\[\]\s*=\s*\{(.*?)NULL\}", f.read(), re.S)
        assert m, "launcher/lc_update.c has no lc_update_files"
        pc_names = set(re.findall(r'"([^"]+)"', m.group(1)))
        pc_want = ({n for n, k in BINARIES.items() if k == "pc"} | set(OPTIONAL) | set(FFMPEG_DLLS) |
                   set(LICENCES) | {SDL_LICENCE})
        assert pc_names == pc_want, "the PC launcher's file list differs: %s" % sorted(pc_names ^ pc_want)
        assert not (pc_names & set(SWITCH_NOTICES)), "the PC launcher would install the Switch's notices"
        # The Switch's zip and gdl.nro ship only with a Switch build.
        pc_only = argparse.Namespace(**dict(vars(ns), no_switch=True, mac_zip=None, no_mac=True,
                                            linux_tarball=None, linux_dir=None, mac_dsym=[],
                                            out=os.path.join(tmp, "out-pc")))
        assert run(pc_only) == 0
        assert sorted(os.listdir(pc_only.out)) == sorted([WIN_ZIP, "SHA256SUMS"]), os.listdir(pc_only.out)
        # --publish's gate: both machines' rc-check for these very files.
        sums = sha256(os.path.join(pc_only.out, "SHA256SUMS"))
        ok = {c: {"state": "success", "description": "v1.2.0 PASS SHA256SUMS " + sums}
              for c in ("rc-check", "rc-check-mac")}
        assert rc_gate(pc_only.out, ok) is None
        assert "rc-check-mac" in rc_gate(pc_only.out, {"rc-check": ok["rc-check"]})
        stale = dict(ok, **{"rc-check-mac": {"state": "success", "description": "v1.2.0 PASS SHA256SUMS 00"}})
        assert "other files" in rc_gate(pc_only.out, stale)
        print("release.py self-test: PASS")
        return 0
    except AssertionError as e:
        print("release.py self-test: FAIL %s" % e)
        return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--version")
    ap.add_argument("--pc-dir", default=os.path.join(ROOT, "build", "pc64"))
    ap.add_argument("--switch-dir", default=os.path.join(ROOT, "build", "ci-switch"))
    ap.add_argument("--out")
    ap.add_argument("--linux-tarball", help="tools/scripts/package_linux.py's " + LINUX_ASSET)
    ap.add_argument("--linux-dir", help="the Linux build folder it was packaged from (its CMakeCache.txt)")
    ap.add_argument("--no-pc", action="store_true")
    ap.add_argument("--no-switch", action="store_true")
    ap.add_argument("--mac-zip", help="the Mac app's zip (tools/scripts/package_macos.py), staged as is")
    ap.add_argument("--no-mac", action="store_true", help="release without the Mac app")
    ap.add_argument("--android-apk", help="the release-signed %s (tools/scripts/android.py build --release)"
                    % ANDROID_APK)
    ap.add_argument("--no-android", action="store_true", help="release without the Android APK")
    ap.add_argument("--repo", default=DEFAULT_REPO)
    ap.add_argument("--publish", action="store_true",
                    help="upload as a draft GitHub release (the default is a dry run)")
    ap.add_argument("--no-replies", dest="replies", action="store_false",
                    help="don't draft the replies to the public issues and pull requests this release closes")
    ap.add_argument("--skip-rc-check", action="store_true",
                    help="publish without the release-candidate gate's statuses (tools/rc_check.py); "
                         "an emergency only, the owner's call")
    ap.add_argument("--symbols-dir", help="where the debug symbols go (default build/symbols/<version>)")
    ap.add_argument("--no-symbols", action="store_true", help="stage without keeping the debug symbols")
    ap.add_argument("--mac-dsym", action="append", default=[], metavar="BUNDLE",
                    help="a Mac build's gdl.dSYM or gdl-launcher.dSYM to keep with the symbols")
    ap.add_argument("--symbols-upload", action="store_true",
                    help="zip the symbols onto a draft release symbols-v<version> of %s (private)" % SYMBOLS_REPO)
    ap.add_argument("--xbe", help="the player's default.xbe: scan every shipped executable (the Mac app's and "
                                  "the Linux folder's too) for the game's data tables; --publish needs it")
    ap.add_argument("--gen", help="a build's gen folder for the scan (default: the first of --pc-dir, "
                                  "--switch-dir, --linux-dir that has one)")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    if not args.version:
        ap.error("--version is required")
    try:
        return run(args)
    except ReleaseError as e:
        print("release: " + str(e), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
