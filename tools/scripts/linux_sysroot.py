#!/usr/bin/env python3
"""The development headers a Linux build needs for a window, sound and
updates, without sudo (docs/linux.md, "A build for playing").

    python3 tools/scripts/linux_sysroot.py [--sysroot ~/gdl-linux/sysroot]
    python3 tools/scripts/linux_sysroot.py --configure BUILD [-- -DNAME=VALUE ...]

SDL2 built from source (GDL_FETCH_SDL2=ON) finds X11, Wayland, PipeWire,
PulseAudio and ALSA only when their headers are there, and the updater needs
libcurl's (src/update). A Debian or Ubuntu system without them, and without
password-less sudo to install them (WSL), gets them here: `apt-get download`
fetches each package without installing anything, and `dpkg -x` unpacks it
into the sysroot folder. SDL loads those libraries at run time, so the
headers, the .pc files and the libraries' link names are what matter; the
player's system (SteamOS) has the libraries themselves. libcurl is linked:
SteamOS's libcurl.so.4 has the same CURL_OPENSSL_4 symbols as Ubuntu's.

--configure BUILD then runs CMake for the game from this checkout into
BUILD with the sysroot on its search paths, GDL_GAME_C, GDL_DATA_AT_RUNTIME,
GDL_FETCH_SDL2 and FFmpeg on, the OPENGL_* paths of docs/linux.md and the
capstone venv (GDL_LINUX_VENV, default ~/gdl-linux/venv) when it is there.
Anything after -- goes to CMake as well (-DGDL_VERSION=0.9.0 for a release).
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Ubuntu 24.04 (noble) names; each must exist for `apt-get download`.
PACKAGES = [
    # X11
    "libx11-dev", "libxext-dev", "libxrandr-dev", "libxcursor-dev", "libxi-dev", "libxss-dev",
    "libxfixes-dev", "libxrender-dev", "libxinerama-dev", "libxxf86vm-dev", "libxshmfence-dev",
    "x11proto-dev", "libxau-dev", "libxdmcp-dev", "libxcb1-dev",
    "libx11-6", "libxext6", "libxrandr2", "libxcursor1", "libxi6", "libxss1", "libxfixes3", "libxrender1",
    "libxau6", "libxdmcp6", "libxcb1",
    # Wayland (wayland-scanner comes from libwayland-bin; wayland-client.pc needs libffi's)
    "libwayland-dev", "libwayland-bin", "wayland-protocols", "libxkbcommon-dev", "libdecor-0-dev",
    "libwayland-client0", "libwayland-cursor0", "libwayland-egl1", "libwayland-server0", "libxkbcommon0",
    "libdecor-0-0", "libffi-dev", "libffi8", "libexpat1",
    # GL and EGL
    "libegl-dev", "libegl1", "libgl-dev", "libglx-dev", "libgles-dev", "libopengl-dev",
    "libdrm-dev", "libgbm-dev", "libdrm2", "libgbm1",
    # Sound
    "libpulse-dev", "libpipewire-0.3-dev", "libspa-0.2-dev", "libasound2-dev",
    "libpulse0", "libpipewire-0.3-0t64", "libasound2t64",
    # udev, D-Bus
    "libudev-dev", "libdbus-1-dev", "libudev1", "libdbus-1-3",
    # The updater's HTTPS
    "libcurl4-openssl-dev", "libcurl4t64",
]

GL_LIB = "/usr/lib/x86_64-linux-gnu/libGL.so.1"
GLX_LIB = "/usr/lib/x86_64-linux-gnu/libGLX.so.0"


def log(msg):
    print(msg, flush=True)


def fetch(sysroot):
    debs = os.path.join(os.path.dirname(sysroot.rstrip("/")), "debs")
    os.makedirs(debs, exist_ok=True)
    os.makedirs(sysroot, exist_ok=True)
    missing = []
    for p in PACKAGES:
        if glob.glob(os.path.join(debs, p + "_*.deb")):
            continue
        if subprocess.run(["apt-get", "download", "-q", p], cwd=debs,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
            missing.append(p)
    if missing:
        sys.exit("linux_sysroot: apt-get download failed for: %s (run apt-get update, or check the "
                 "names for this release)" % " ".join(missing))
    for deb in sorted(glob.glob(os.path.join(debs, "*.deb"))):
        subprocess.run(["dpkg", "-x", deb, sysroot], check=True)
    for need in ("usr/bin/wayland-scanner", "usr/include/X11/Xlib.h", "usr/include/wayland-client.h",
                 "usr/include/pipewire-0.3/pipewire/pipewire.h",
                 "usr/include/x86_64-linux-gnu/curl/curl.h"):
        if not os.path.exists(os.path.join(sysroot, need)):
            sys.exit("linux_sysroot: %s is missing after unpacking" % need)
    log("linux_sysroot: %d packages in %s" % (len(PACKAGES), sysroot))


def env_for(sysroot):
    env = dict(os.environ)
    env["PATH"] = os.path.join(sysroot, "usr", "bin") + os.pathsep + env["PATH"]
    env["PKG_CONFIG_SYSROOT_DIR"] = sysroot
    env["PKG_CONFIG_LIBDIR"] = os.pathsep.join([os.path.join(sysroot, "usr", "lib", "x86_64-linux-gnu", "pkgconfig"),
                                                os.path.join(sysroot, "usr", "share", "pkgconfig")])
    return env


def build_id():
    """<port rev>/<decomp rev> as src/platform/xdk/xapi/CMakeLists.txt makes
    it (netplay lets in only the same build). WSL's git can't read a Windows
    worktree (its .git names a C:/ path), so Windows' git.exe is asked then."""
    def rev(path):
        for git in ("git", "git.exe"):
            if not shutil.which(git):
                continue
            p = subprocess.run([git, "rev-parse", "--short=10", "HEAD"], cwd=path,
                               capture_output=True, text=True)
            if p.returncode == 0 and p.stdout.strip():
                return p.stdout.strip()
        return None
    port, decomp = rev(ROOT), rev(os.path.join(ROOT, "decomp"))
    return "%s/%s" % (port, decomp) if port and decomp else None


def configure(sysroot, build, extra):
    usr = os.path.join(sysroot, "usr")
    args = ["cmake", "-S", ROOT, "-B", build,
            "-G", "Ninja" if shutil.which("ninja") else "Unix Makefiles",
            "-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DGDL_GAME_C=ON", "-DGDL_DATA_AT_RUNTIME=ON",
            "-DGDL_FETCH_SDL2=ON", "-DGDL_FFMPEG=ON", "-DGDL_REQUIRE_HTTP=ON", "-DOpenGL_GL_PREFERENCE=LEGACY",
            "-DOPENGL_gl_LIBRARY=" + GL_LIB, "-DOPENGL_glx_LIBRARY=" + GLX_LIB, "-DOPENGL_INCLUDE_DIR=/usr/include",
            "-DCMAKE_PREFIX_PATH=" + usr,
            "-DCMAKE_LIBRARY_PATH=" + os.path.join(usr, "lib", "x86_64-linux-gnu"),
            "-DCMAKE_INCLUDE_PATH=" + os.path.join(usr, "include") + ";" +
            os.path.join(usr, "include", "x86_64-linux-gnu"),
            "-DCMAKE_C_FLAGS=-I" + os.path.join(usr, "include"),
            "-DSDL_X11_SHARED=ON", "-DSDL_WAYLAND_SHARED=ON", "-DSDL_PULSEAUDIO_SHARED=ON",
            "-DSDL_PIPEWIRE_SHARED=ON", "-DSDL_ALSA_SHARED=ON"]
    bid = build_id()
    if not bid:
        sys.exit("linux_sysroot: neither git nor git.exe can read %s: the build would be \"unknown\" and "
                 "couldn't play with other builds" % ROOT)
    args.append("-DGDL_NET_BUILD=" + bid)
    log("linux_sysroot: build id %s" % bid)
    venv = os.environ.get("GDL_LINUX_VENV", os.path.expanduser("~/gdl-linux/venv"))
    if os.path.isfile(os.path.join(venv, "bin", "python3")):
        args.append("-DPython3_EXECUTABLE=" + os.path.join(venv, "bin", "python3"))
    args += extra
    log("$ " + " ".join(args))
    if subprocess.run(args, env=env_for(sysroot)).returncode:
        sys.exit("linux_sysroot: CMake failed")
    cfg = glob.glob(os.path.join(build, "_deps", "sdl2-build", "include-config-*", "SDL2", "SDL_config.h"))
    text = open(cfg[0], encoding="utf-8").read() if cfg else ""
    for drv in ("SDL_VIDEO_DRIVER_X11", "SDL_VIDEO_DRIVER_WAYLAND", "SDL_AUDIO_DRIVER_PIPEWIRE",
                "SDL_AUDIO_DRIVER_PULSEAUDIO"):
        if "#define %s 1" % drv not in text:
            sys.exit("linux_sysroot: SDL was configured without %s" % drv)
    log("linux_sysroot: %s configured with X11, Wayland, PipeWire and PulseAudio; build it with "
        "PATH=%s/usr/bin:$PATH cmake --build %s" % (build, sysroot, build))


def main():
    argv = sys.argv[1:]
    extra = []
    if "--" in argv:
        i = argv.index("--")
        argv, extra = argv[:i], argv[i + 1:]
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--sysroot", default=os.path.expanduser("~/gdl-linux/sysroot"))
    ap.add_argument("--configure", metavar="BUILD")
    a = ap.parse_args(argv)
    if not sys.platform.startswith("linux") or not shutil.which("apt-get") or not shutil.which("dpkg"):
        sys.exit("linux_sysroot: needs a Debian or Ubuntu system (apt-get, dpkg)")
    sysroot = os.path.abspath(a.sysroot)
    fetch(sysroot)
    if a.configure:
        configure(sysroot, os.path.abspath(a.configure), extra)
    return 0


if __name__ == "__main__":
    sys.exit(main())
