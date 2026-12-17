# Release checklist

The dry run before a release, on every platform: build, stage, install
fresh from the README, first run, update to the next version, and the
binary checks. Nothing here publishes anything; `tools/release.py
--publish` (docs/updater.md, "Releasing") comes after, by the owner.

`X` is the release's version (dotted integers, e.g. `0.9.0`) and `Y` the
next one, used only for the update test (`0.9.1`). Every build below is
configured with `-DGDL_DATA_AT_RUNTIME=ON` and `-DGDL_VERSION=X`
(docs/data-at-runtime.md), from the same commit.

[release-checklist.md](release-checklist.md) has what comes around this, for
every release: the docs review before the export, the release notes' format,
the device checks, and the replies after publishing.

## Where each platform is built

| Platform | Built on | Packaged as | Taken to the PC |
| --- | --- | --- | --- |
| Windows (gdl.exe, gdl-launcher.exe) | the PC (Visual Studio, pc64) | `legacy-unbound-windows-x64.zip` (release.py makes it) | (built there) |
| Switch (gdl.nro) | the PC (devkitPro's MSYS shell) | `legacy-unbound-switch.zip` and `gdl.nro` (release.py makes the zip) | (built there) |
| Linux and the Steam Deck | WSL on the PC, or a Linux box | `legacy-unbound-linux-x86_64.tar.gz` (`package_linux.py`) | the tarball and its build folder (`--linux-dir`: CMakeCache.txt and the unstripped `gdl`, `gdl-launcher` for the symbols) |
| macOS (Apple Silicon) | the Mac only (Apple clang, codesign) | `legacy-unbound-macos-arm64.zip` (`package_macos.py`) | the zip, and `gdl.dSYM`, `gdl-launcher.dSYM` for the symbols |
| Android (arm64) | the Mac (Android SDK and NDK, the release key) | `legacy-unbound-android-arm64.apk` (`android.py build --release`) | the APK |

The Mac app can only be built and signed on a Mac. The Linux folder needs
Linux; WSL on the PC works (docs/linux.md, "A build for playing"), and its
folders are under `\\wsl.localhost\<distribution>\` from Windows. A Deck
can build it too, but SteamOS has no compiler by default.

`tools/release.py` combines them on the PC. Each package is checked as it
is, wherever it was built: names, versions, contents, licence texts, and
(with `--xbe`) a scan of every executable for the game's data tables.

## 1. Build

**Windows** (PowerShell; quote the version, docs/updater.md):

```powershell
cmake -S . -B build/pc64r -A x64 -DGDL_GAME_C=ON -DGDL_DATA_AT_RUNTIME=ON "-DGDL_VERSION=X"
cmake --build build/pc64r --config RelWithDebInfo --target gdl gdl_launcher
```

**Switch** (devkitPro's MSYS shell, docs/switch.md, "Build"): the usual
configure line plus `-DGDL_DATA_AT_RUNTIME=ON -DGDL_VERSION=X`, into
`build/nxr`.

**Linux** (WSL or Linux, docs/linux.md):

```sh
python3 tools/scripts/linux_sysroot.py --configure ~/gdl-linux/build-rel -- -DGDL_VERSION=X
PATH=~/gdl-linux/sysroot/usr/bin:$PATH cmake --build ~/gdl-linux/build-rel --target gdl_gen
PATH=~/gdl-linux/sysroot/usr/bin:$PATH cmake --build ~/gdl-linux/build-rel -j8
python3 tools/scripts/package_linux.py --build ~/gdl-linux/build-rel --out ~/gdl-linux/dist
```

**Mac** (docs/macos.md, "The app"):

```sh
cmake -S . -B build/macr -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGDL_GAME_C=ON \
  -DGDL_DATA_AT_RUNTIME=ON -DGDL_FETCH_SDL2=ON -DGDL_VERSION=X \
  -DPython3_EXECUTABLE=<venv>/bin/python3
ninja -C build/macr gdl_gen
ninja -C build/macr
python3 tools/scripts/package_macos.py --build build/macr --out build/macr/dist
```

`<venv>` is the venv with `cmake` and `capstone` (docs/macos.md); the
build's generators need capstone, which Homebrew's python lacks.

The symbols: the packager strips the app's copies, so make the dSYMs
from the unstripped executables in the build folder, before anything
rebuilds it, and check each one's UUID against the app's:

```sh
dsymutil build/macr/gdl -o build/macr/dist/gdl.dSYM
dsymutil build/macr/gdl-launcher -o build/macr/dist/gdl-launcher.dSYM
dwarfdump --uuid build/macr/dist/gdl.dSYM "<app>/Contents/MacOS/gdl"
dwarfdump --uuid build/macr/dist/gdl-launcher.dSYM "<app>/Contents/MacOS/gdl-launcher"
(cd build/macr/dist && zip -qry gdl.dSYM.zip gdl.dSYM && zip -qry gdl-launcher.dSYM.zip gdl-launcher.dSYM)
```

Each pair of UUIDs must match. The dSYMs stay private, like the PDBs:
never attach them to a release or ship them in the zip.

The Ninja builds (Mac, Linux) run the generator (`gdl_gen`) on its own
first: in the same build, a unit it rewrote after a `src/game/patches.txt`
change kept its old object (docs/build.md, "One build after a patch"), and a
folder rebuilt between release candidates would ship it. So a Mac or Linux
release build either starts from a clean build folder or runs
`cmake --build <dir> --target gdl_gen` first, every time. MSBuild (the PC)
and Make (the Switch) check each target's sources when it builds, after the
generator, so they need no such step.

Both packagers refuse a build without `GDL_DATA_AT_RUNTIME`. Copy the Mac
zip and the two dSYM zips to the PC, and unzip the dSYMs there for
`--mac-dsym`.

**Android** (the Mac, docs/android.md, "Release builds"): signed with the
release key, which lives outside every repository and is never copied
anywhere else:

```sh
GDL_ANDROID_KEYSTORE=~/legacy-unbound-keys/android-release.jks \
GDL_ANDROID_KEYSTORE_PASSWORD_FILE=~/legacy-unbound-keys/android-release.password \
python3 tools/scripts/android.py build --release --version X --python <venv>/bin/python3
cp android/app/build/outputs/apk/release/app-release.apk build/dist/legacy-unbound-android-arm64.apk
```

android.py refuses an APK not signed with the release key. Copy the APK to
the PC for `--android-apk`; release.py requires it unless `--no-android`.

**Playing with the last release.** Netplay lets in only the same build
id, `<port rev>/<decomp rev>`, which each build takes from git at
configure. When nothing that a session's consoles must agree on has
changed since the last release (the game's C and patches, the save
format, `net.c`'s protocol and pads), every platform can take the last
release's id instead, so the two versions play together: add
`-DGDL_NET_BUILD=<its id>` to each configure line (after `--` for
`linux_sysroot.py`) and `--net-build <its id>` to `android.py build`.
The id is in the last release's build folder
(`src/platform/xdk/xapi/*.vcxproj` or `CMakeCache.txt`'s configure line)
or in its `gdl.exe` (`grep -a -o '[0-9a-f]\{10\}/[0-9a-f]\{10\}'`). Then
check a session with one console on each version, both ways round.
0.9.5 kept 0.9.4's `b4c284d878/7a1af0940e`; 0.9.6 takes its own, so it doesn't
play with 0.9.5 or older.

## 2. Stage and check (the PC)

```powershell
python tools/release.py --version X --pc-dir build/pc64r --switch-dir build/nxr --linux-tarball <dist>\legacy-unbound-linux-x86_64.tar.gz --linux-dir <the Linux build folder> --mac-zip <copied>\legacy-unbound-macos-arm64.zip --mac-dsym <copied>\gdl.dSYM --mac-dsym <copied>\gdl-launcher.dSYM --xbe <the player's default.xbe>
```

It stages into `build/release/X` and prints what `--publish` would
upload. Expect:

- `datascan: ...: 0 of 20 runs found` for gdl.exe, gdl-launcher.exe
  (unpacked from the Windows zip), gdl.nro, mac/gdl, mac/gdl-launcher,
  linux/gdl and linux/gdl-launcher,
  then `datascan: PASS (want none)`. A normal build would show most runs
  found and stop the release.
- The release's files, one download per platform, each with its hash:
  `legacy-unbound-windows-x64.zip`, `legacy-unbound-linux-x86_64.tar.gz`,
  `legacy-unbound-macos-arm64.zip`, `legacy-unbound-switch.zip`, `gdl.nro`
  (the Switch's update), `ffmpeg-7.1.5.tar.xz` and `SHA256SUMS`, which every
  updater checks every download against.
- The symbols in `build/symbols/X`, outside the staging folder.

Kept by release.py, never staged: game files, texture packs, logs, PDBs,
ELFs, dSYMs.

## 3. Binary checks

**Windows.** `dumpbin /headers` on gdl.exe and gdl-launcher.exe:
`2 subsystem (Windows GUI)`. `dumpbin /dependents`: no `VCRUNTIME*`,
`MSVCP*`, `api-ms-win-crt-*` or `ucrtbase`. The four FFmpeg DLLs import
only `KERNEL32` (and `bcrypt` for avutil).

**Switch.** release.py checks the NACP (title `Legacy Unbound`, version
`X`) and that the romfs is empty.

**Mac.** `codesign --verify --deep --strict "Legacy Unbound.app"` passes
(ad hoc signature, package_macos.py), on the app and on a plain
`/usr/bin/unzip` of the zip, which holds no `._` or `__MACOSX/` entries
(ditto `--norsrc`; release.py refuses them). It isn't notarized, so the first
open after a browser download is refused once: README, "Play on a Mac",
step 4. Open it from a folder the Finder moved it into; a quarantined app
left in Downloads runs translocated and can't find the disc or update
(docs/macos.md, "The first open"). `otool -L Contents/MacOS/gdl`: the
app's own libraries from `Contents/Frameworks` and the system's, no build
machine's path.

**Linux.** The tarball has one folder, `legacy-unbound-linux-x86_64/`:
`gdl`, `gdl-launcher`, `README-linux.txt`, the licence texts, FFmpeg's
source, and `lib/` with FFmpeg's libraries (release.py checks the list).
`ldd gdl` in the unpacked folder: FFmpeg's libraries resolve to its
`lib/`, and everything else is the system's own (the C runtime and
`libcurl.so.4`; SDL loads X11, Wayland and the sound servers at run time,
docs/linux.md). No library names a build machine's path. No AppImage yet
(docs/linux.md, "Plan").

## 4. Fresh install and first run

On each platform, install the staged files the way the README says, into
a new folder, with a new user folder so no save or setting of the owner's
is read or written: `GDL_USER_DIR=<new folder>`, and on Windows new
`APPDATA` and `LOCALAPPDATA` too.

| Platform | Install (README) | Disc |
| --- | --- | --- |
| Windows | unzip the Windows zip | `disc\` (or `gdl.iso`) beside gdl.exe, in `Legacy Unbound\` |
| Linux, Deck | unpack the tarball | `disc/` (or `gdl.iso`) inside the folder |
| Mac | unzip, move the app into a folder with the Finder | `disc/` (or `gdl.iso`) beside the app, never inside |
| Switch | `/switch/gdl/gdl.nro` | `/switch/gdl/disc/` (or `gdl.iso` on exFAT) |

Then a headless run that does the data fill and reaches A1, from a
scratch working folder:

```sh
GDL_HEADLESS=1 SDL_AUDIODRIVER=dummy GDL_USER_DIR=<new folder> GDL_DISC_DIR=<disc> \
GDL_FIXED_CLOCK=1 GDL_FRAMES=1800 GDL_START_WAVE=0x100 GDL_BOT=0 \
GDL_PAD_SCRIPT=tools/scripts/lockstep_pad.txt GDL_LOG=gdl.log <gdl, gdl.exe or the app's Contents/MacOS/gdl>
```

`GDL_DISC_DIR` can be left out to test the README's layout (the disc
found beside the game; for the Mac app, beside `Legacy Unbound.app`).
Players never set it: the launcher sets it for the game. A headless run
of the app's `Contents/MacOS/gdl` used to need it, because SDL's base
path in a bundle is `Contents/Resources`; the game now looks beside the
app from there too, so it is optional on the Mac as well. The log must
show:

- `gdl: version X`
- `gdl: data: 7214 values from D:\default.xbe into 202 data units`
- `gdl: GDL_START_WAVE=0x100: the Tower skipped` (A1 is built in frame 800)
- `gdl: stop: frame limit (1800 frames, GDL_FRAMES)` and exit 0

Also check that a fresh start with every default setting doesn't touch
the network: the default online server is used only once online play is
chosen.

**Switch.** gdl.nro's folder is fixed at `sdmc:/switch/gdl` (nx_init.c):
it reads `env.txt` there and writes `exit-state.txt` and `user/` there,
wherever the NRO sits. A dry run on a console with a player's install
therefore renames that folder aside first (with the owner's OK), makes a
fresh `/switch/gdl`, and renames the player's `disc/` in for the run and
back after; renames are instant, while uploading a disc over sys-ftpd
takes 30 minutes or more. Note the top level and `user/` of the folder
before, and compare them after the rename back. The test settings go in
the fresh folder's `env.txt` (`GDL_UPDATE_URL=...`, `GDL_FRAMES=...`).
On a test console (2026-11-28) the data fill and the update passed, but
`GDL_START_WAVE` with the pad script never reached A1 there, even with
`GDL_FIXED_CLOCK=1`; reaching A1 on a console still needs a working recipe.

## 5. Update from X to Y

Stage a Y release the same way into its own folder (reconfigure each build
with `-DGDL_VERSION=Y`; the rebuild is incremental), then serve it with
the mock feed:

```sh
python tools/update_mock_server.py --assets build/release/Y --tag vY --port 47491 --secs 1800 --log mock.log
```

(`--host <the PC's LAN address> --port 47480` for a console or a Deck.)
Point the install at it with `GDL_UPDATE_URL=http://<host>:<port>/good/releases/latest`
and stop the mock by its own PID afterwards.

| Platform | Update | Then check |
| --- | --- | --- |
| Windows | `gdl-launcher --cli update check` (finds Y), `--cli update apply` | `--cli version` says Y and removes `gdl-launcher.exe.old`; gdl.exe logs `version Y` |
| Linux, Deck | the start screen's banner (Y on the pad); ctest `update_e2e_linux` runs the same steps headless | start again: `version Y`; `disc/` untouched |
| Mac | `tools/scripts/update_e2e_mac.py --app "<the installed app>" --work <scratch>` (`--gui` for the window) | the new app starts and removes `Legacy Unbound.app.old`; signature valid |
| Switch | the start screen's banner: X, then B (Update) | the "Updated to vY" page; start it again: `version Y` |

`update_e2e_mac.py` makes its own 1.0.0 to 1.1.0 release from the
`--app` it is given and serves it itself; the staged X and Y Mac builds
aren't used by it, so give it the installed X app.

The mock log must show no request with an `Authorization` header, and each
request's User-Agent names the version that asked (`gdl-port-updater/X`).

Known: on Windows a localhost update takes about 30 s, about 2 s a file,
because the mock's redirect names `localhost`, which WinHTTP tries over
IPv6 first while the mock listens on 127.0.0.1. GitHub's downloads don't
have this.

## 6. The release-candidate gate

`tools/rc_check.py` checks the staged files themselves, what `--publish`
would upload, on the PC and on the Mac (a copy of `build/release/X`), at
the release commit:

```sh
python3 tools/rc_check.py --staged build/release/X --version X --disc <disc> --post
```

- **a, the asset set**: SHA256SUMS lists and matches every file, only
  allow-listed names, every name an updater fetches is there (read from the
  updaters' sources), and none the previous release had is missing.
- **b, versions**: every game binary in every asset carries `GDL_VERSION=X`
  and the same net id. Keeping the previous release's id fails when what
  the consoles must agree on changed since that release's tag: the
  decomp's code, the game code in src/game (not the start screen, crash
  reports or entry.c), netplay's protocol (net.c, net_wire, net_sim,
  net_chat, gdl_net*.h) or the character records that cross the network
  (savestore, charrec); comment-only changes don't count (`SIM` in
  rc_check.py). Other shared files that changed are listed. A new id when
  none of it changed is a warning ("Playing with the last release",
  above). `--net-id-reviewed` turns the failure into a warning once the
  owner has decided.
- **c, a clean first run** of this machine's asset (the Mac app; gdl.exe on
  the PC) in an empty folder with an empty user folder: A1 to frame 1800
  as version X, the fighting run's rules (tools/scripts/gamecheck.py, once
  it's on main), the online features against the mock service as version
  X (netcheck.py), and with no disc or a VIDEO_TS-only one, exit 71 with
  the reason in the log.
- **e, on the Mac**: the APK's signer is the previous release's
  (apksigner), or installs over it fail.
- **d, the update**: the previous release's own launcher (the Mac app's,
  or the Windows zip's) updates itself to the staged files through a mock
  feed (`update_mock_server.py`), with a save and settings planted: the
  new game is in place, the planted files untouched, and it starts. On
  the Mac, Android as well on an emulator of its own (port 5586): the
  previous release's APK installed and started, a save planted with `adb
  root`, then the staged APK installed over it as Android's installer
  does after the in-app download (a higher versionCode, the data and save
  kept, the new version starts). It needs the staged APK to be
  release-signed, so it first runs on a real release's staging; until it
  has passed once there, and for the in-app download and prompts it
  can't drive (a release APK fetches its feed over HTTPS only, from its
  private gdl.ini), the device checklist keeps the in-app update.
- **f, online**: the RC hosts a LAN game and the previous release joins
  (`netrun.py --join-exe`): the same net id plays the same game, another
  gets the clean "another build" refusal.
- **g, the live report service**: `GET /v1/info` on the clients' default
  service lists the platforms and version rule it takes; this release's
  must pass. Until the route is deployed (server/report, the owner's
  step), a loud WARN says what to check by hand.

The previous release is the public repository's latest, downloaded
read-only into `build/rc-check/<tag>`. `--post` sets `rc-check` (the PC)
or `rc-check-mac` (the Mac) on the commit, success or failure, with the
SHA256SUMS digest. `release.py --publish` refuses unless both are
successes for this staging's digest; `--skip-rc-check` publishes anyway
with a warning, an emergency only and the owner's call. Then the device
checks in [release-checklist.md](release-checklist.md), which no machine
can do.

## Issues and pull requests

A commit that fixes a public Legacy-Unbound issue says so on a line of its
message: `Legacy-Unbound issue #N` (one line each). A pull request brought
in with `tools/publish/import_pr.py` already ends with
`Legacy-Unbound PR #N`. The older forms, `(issue #N)` in a subject and
`Legacy-Unbound issue N`, are read too. release.py's staging (unless
`--no-replies`) runs `tools/release_issues.py`, which lists every issue
and pull request named since the previous release's tag and drafts a reply
for each in `build/release-replies/<version>/`; posting the replies and
closing the issues is the checklist's "After publishing"
(release-checklist.md).

## 7. After the dry run

- Remove the scratch installs, user folders and mock logs; keep
  `build/release/X` and `build/symbols/X`.
- Restore any console folder renamed for the run, and check it against
  the listing taken before.
- Then `--publish` (docs/updater.md, "Releasing"), which needs `--xbe`.
