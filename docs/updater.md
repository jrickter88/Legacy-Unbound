# Updates

Release builds update themselves from the project's GitHub releases: the
PC launcher replaces its own files, gdl.nro on the Switch replaces
itself from the start screen, and the Linux folder build swaps in its new
files from the start screen or the launcher. Dev builds never look and never offer an
update. Releases are prebuilt binaries with no game data.

Updates replace program files only. They never delete, overwrite or move
anything else: saves, `gdl.ini`, `env.txt`, the player's disc and HD
texture packs, wherever those live (the user folder, `%APPDATA%\gdl-port\gdl` on the PC;
`portable.txt` and `user-data/` beside a portable install (README, "Portable mode"); `sdmc:/switch/gdl/` and its `user/` on the
Switch, even when gdl.nro sits in that folder). This holds by
construction: the PC writes only the allow-listed names below in the
launcher's folder plus its own `update\`, and the Switch writes only
`gdl.nro.new` beside the running NRO and then swaps that one file.
Nothing the game or the launcher writes at run time may use one of those
names. (The game's data tables need no such file: they are filled from the
player's `default.xbe` at every start and never written out,
docs/data-at-runtime.md.)

## Versions

`-DGDL_VERSION=1.2.0` at configure time bakes the version into
gdl-launcher.exe, gdl.exe and gdl.nro (and gdl.nro's NACP). The default is
`dev`. Versions are dotted integers, compared part by part (`1.10` is
newer than `1.9`); a release tag may have a leading `v`. `gdl-launcher
--cli version` prints the version and the feed, and the game builds log
`gdl: version ...` at start.

## Apply or notify

Every update asks first. A newer release shows the banner; its button
opens the release's notes (the feed's `body`, as `gdl_release_notes`
lays them out) with **Update now**, **Release page** and **Not now** in
the launcher, and **Update** and **Back** on the start screen. Nothing is
downloaded until the player chooses to update.

`-DGDL_UPDATE_MODE=apply` (the default) is that. `notify` is for builds
whose releases ship source without prebuilt binaries: the notes, then
only the release page (the feed's `html_url`); `--cli update apply`
prints it and downloads nothing, and the Switch's start screen shows the
link. It is the build's choice, not the player's: gdl.ini's old
`[update] mode` is no longer read (and drops out of the file the next
time it is written), so a `notify` there now gets the same ask as
everyone. The `GDL_UPDATE_MODE` environment variable still overrides
the build's choice, for tests. Only `lc_update_apply` (PC) and the start
screen's update page (Switch) branch on it.

## Release notes

The feed's `body` (Markdown, as the release was written) becomes plain
lines in `GdlRelease.notes` (src/update/update_notes.c,
`gdl_release_notes`): headings, list items, paragraphs and `**bold**`
kept; links keep their text; images, comments and tags dropped; a table
becomes a list. launcher/ui_notes.c draws them in a scrolling panel for
the launcher's dialog (wheel, arrow keys, Page Up and Down) and the start
screen's update page (up and down on the pad). The notes are shown as
written, so write the release's description for players who already
have the game as well as for new ones.

## The feed

`GDL_UPDATE_REPO` (default `trailerparktycoon/Legacy-Unbound`) gives
`https://api.github.com/repos/<repo>/releases/latest`; `GDL_UPDATE_URL`
at configure time replaces it. At run time `GDL_UPDATE_URL` in the
environment or `[update] url` in gdl.ini replaces both, which is how the
tests point at a mock feed. `[update] check = 0` (`GDL_UPDATE_CHECK=0`)
stops the look at start.

A private repo needs a token: `GDL_UPDATE_TOKEN`, or the first line of
`update-token.txt` in the user folder. No build ever contains one. The
token goes only to `https://api.github.com`: redirects are followed one
hop at a time (src/update/update_http.c), and an asset is fetched through
its API URL, whose redirect to the download host carries no token.

A release is one download per platform. It holds, as assets:

| File | Installed on |
|---|---|
| legacy-unbound-windows-x64.zip: one folder, `Legacy Unbound/`, with gdl-launcher.exe, gdl.exe, SDL2.dll (when SDL2 is a DLL), FFmpeg's avformat-61.dll, avcodec-61.dll, avutil-59.dll, swresample-5.dll (if the build made them) and the licence texts (LICENSE.txt, NOTICE.md, Lato-OFL.txt, NewRocker-OFL.txt, LICENSE-bc7enc.txt, SDL2-LICENSE.txt, THIRD_PARTY.md, FFmpeg-LGPL-2.1.txt) | the PC: unpacked, and its files swapped in next to the launcher (below) |
| legacy-unbound-linux-x86_64.tar.gz | Linux and the Steam Deck: unpacked, and its program files swapped in (below) |
| legacy-unbound-macos-arm64.zip | a Mac, in place of the running Legacy Unbound.app (docs/macos.md) |
| legacy-unbound-switch.zip: `switch/gdl/` with gdl.nro, the licence texts and THIRD_PARTY-switch.txt (the notices of the libraries gdl.nro links statically) | not installed by an update: what a player unzips onto the SD card |
| gdl.nro | the Switch, in place of the running NRO |
| ffmpeg-7.1.5.tar.xz (when a build used FFmpeg) | not installed: the LGPL's source, carried with the release (THIRD_PARTY.md) |
| SHA256SUMS | checked against, never installed |

tools/release.py makes both zips. The Windows zip's entries are stored, not
deflated, with fixed times, so the same files always make the same zip;
the launcher's reader (launcher/lc_zip.c) takes nothing else.

Every downloaded file must be listed in SHA256SUMS with a matching hash,
or nothing changes.

## The PC launcher

At start a release build looks for a newer release on a thread. When
there is one, Home shows "Update available: vX" beside PLAY; Update asks
first, then downloads the release's `legacy-unbound-windows-x64.zip` into
`update\` next to the launcher and checks it against SHA256SUMS. Its files
are unpacked there (launcher/lc_zip.c): every entry must be the
`Legacy Unbound/` folder or a file in it named in `lc_update_files`, stored,
with a matching CRC-32; anything else (another name, a path out of the
folder, a compressed, encrypted or damaged entry) stops the update with
nothing changed. Only then are they swapped in: each old
file is renamed to `.old` (Windows lets a running program's file be
renamed, not removed), the new one moved in, and any failure puts the old
files back. The launcher then starts itself again, and the new one
removes the `.old` files and any leftover `update\` at start.

Headless, for scripts:

```powershell
gdl-launcher --cli update check
```

```powershell
gdl-launcher --cli update apply
```

`apply` doesn't restart; the next start cleans up. `GDL_UPDATE_CURRENT`
stands in for the build's version (tests only).

Play prefers `gdl.exe` next to the launcher (a release install's 64-bit
game build, docs/pc64.md) and otherwise finds gdlboot.exe as before.

## Linux and the Steam Deck

The folder build (docs/linux.md) updates from its start screen, as the
Switch does, and from the launcher. A release build's start screen looks
for a newer release while the menu shows, when the game's folder can be
written; the banner offers it on Y. Confirming (or the launcher's Update)
runs `gdl_update_linux_apply` (src/update/update_linux.c):

1. `legacy-unbound-linux-x86_64.tar.gz` downloads into `update/` in the
   game's folder and is checked against SHA256SUMS.
2. The system's `tar` unpacks it into `update/stage/`. Every entry is
   checked: gdl and gdl-launcher there and executable, the other names
   package_linux.py's, `lib/` only libraries and links to a library beside
   them. One wrong entry stops it with nothing changed.
3. Each of gdl, gdl-launcher, README-linux.txt, the licence texts, the
   FFmpeg source and `lib/` that the tarball has goes in: the old one to
   `.old`, the new one in its place. A running program keeps its own copy
   of a renamed file, so this works while the game or the launcher runs.
   Any failure puts every one back.
4. `update/` and the `.old` names are removed.

The start screen then says "Updated" and the game closes on a button; the
launcher starts itself again. Only those names are ever written in the
game's folder: the disc, `gdl.iso` and anything else there are never
touched, and saves and settings live in `~/.local/share/gdl-port/gdl/`.
HTTP is the system's libcurl (`libcurl.so.4`); a build without its
headers never updates (docs/linux.md, "A build for playing").

## Android

The app checks the same feed itself, in Java (UpdateCheck.java): release
builds only, at most once a day when the app starts, never with
`[update] check = 0`; `[update] url` replaces the feed. A newer release with
`legacy-unbound-android-arm64.apk` is offered (Update or Later); the APK is
downloaded to the app's cache, checked against the release's SHA256SUMS,
and handed to Android's package installer through the app's own content
provider (FileProvider.java). The player confirms the install; the first
time, Android asks them to let the app install apps ("Allow from this
source"). Android installs it only if it is signed with the installed
app's key, the release key (docs/android.md), so an APK from anywhere else
can't replace the game. Saves, settings and game files stay.

## The Switch

The start screen (src/game/net_screen.c) of a release gdl.nro looks for a
newer release while the menu shows, when it knows its own path
(`argv[0]`, `sdmc:/.../gdl.nro`). A banner offers it on X (the Xbox
pad's Y). Confirming downloads `gdl.nro.new` beside the running NRO,
checks its SHA-256, renames the running file to `.old`, the new one into
its place, and removes the `.old`. Then it releases what the update set
up (libcurl and its TLS service, the sockets) and, by default, says
"Updated. Close the Homebrew Menu (HOME, then X) and start the game
again." and quits on a button. `[update] restart = 1`
(`GDL_UPDATE_RESTART=1`) instead starts the new version at once through
`envSetNextLoad`, after shutting the platform down; it stays off until
the console run in the section below. HTTP is
libcurl from devkitPro's `switch-curl` (TLS through libnx); without that
package gdl.nro builds and never offers an update. The sockets come up on
the main thread before the check thread starts, as the LAN screens bring
them up.

On a console (2026-11-26, test builds 1.0.0 and 1.0.1 with their own data
folder): the banner, the confirm page, the download through the redirect
with no token, the SHA-256 check and the swap with nothing left beside the
NRO all worked, twice; a bad hash was refused with gdl.nro unchanged, and
nothing under `sdmc:/switch/gdl/` changed. With the default, the "Updated"
page quit cleanly, and 1.0.1 started from a fresh Homebrew Menu session
ran over 60 s and asked the feed as 1.0.1.

### A second launch in one Homebrew Menu session

A gdl.nro started after another one in the same Homebrew Menu (or
Sphaira) session used to crash in its start screen's first drawing, on
fresh heap memory. The cause was the update check: its thread was
detached, so it was never cleaned up at exit, and libcurl's TLS was
never released. Both are now cleaned up at exit, and a second launch
works (a test Switch, 2026-11-26; docs/switch.md, "Starting again from the
Homebrew Menu"). The "Updated" page still says to close the Homebrew
Menu, and restart mode stays off, until a console run of an update
followed by a second launch in the same session passes.

For a console run the mock listens on the PC's LAN address:

```powershell
python tools/update_mock_server.py --assets <folder with gdl.nro> --tag v1.0.1 --port 47480 --host <pc address> --secs 1800 --log mock.log
```

Each request's User-Agent in the log names the build that asked
(`gdl-port-updater/1.0.1` after the restart).

## Releasing

docs/release.md is the checklist for the dry run on every platform.

`tools/release.py` stages a release from fresh release builds. The pc64
build, which makes gdl.exe and gdl-launcher.exe:

```powershell
cmake -S . -B build/pc64r -A x64 -DGDL_GAME_C=ON -DGDL_DATA_AT_RUNTIME=ON "-DGDL_VERSION=1.2.0"
```

```powershell
cmake --build build/pc64r --config RelWithDebInfo --target gdl gdl_launcher
```

Quote the version argument in Windows PowerShell 5.1: unquoted, it passes
`-DGDL_VERSION=1.2.0` to CMake as `-DGDL_VERSION=1`. The Switch build takes
the same two `-D` options on its own configure line (docs/switch.md).
The Linux folder build is built and packaged in Linux or WSL with the same
two options (docs/linux.md, "A build for playing"). The Mac app is built
and packaged on the Mac (docs/macos.md), in a checkout at the same commit:

```sh
cmake -S . -B build/macr -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGDL_GAME_C=ON \
  -DGDL_DATA_AT_RUNTIME=ON -DGDL_FETCH_SDL2=ON -DGDL_VERSION=1.2.0
ninja -C build/macr gdl_gen
ninja -C build/macr
python3 tools/scripts/package_macos.py --build build/macr --out build/macr/dist
```

and `build/macr/dist/legacy-unbound-macos-arm64.zip` copied to the PC.
Then, with every platform's files:

```powershell
python tools/release.py --version 1.2.0 --pc-dir build/pc64r --switch-dir build/nxr --linux-tarball <dist>\legacy-unbound-linux-x86_64.tar.gz --linux-dir <the Linux build folder> --mac-zip <where you copied it>\legacy-unbound-macos-arm64.zip --xbe <the player's default.xbe>
```

Every release carries the Mac zip: without `--mac-zip` release.py stops,
unless `--no-mac` says to leave the Mac out. It checks the zip holds only
`Legacy Unbound.app/`, no game file type, the Info.plist at the version
and both executables carrying `GDL_VERSION=1.2.0`. Keep `build/macr/gdl`
(unstripped) to name the addresses in Mac players' crash reports.

From Windows, WSL's folders are under `\\wsl.localhost\<distribution>\`.
For the Linux tarball, release.py checks its build folder's CMakeCache.txt
as the others', and every entry in the tarball: only package_linux.py's
names under its one folder, `lib/` only libraries and links beside them,
no game file's name or folder, and gdl and gdl-launcher carrying the
version.

Both builds must be configured with `GDL_VERSION=1.2.0` and
`GDL_DATA_AT_RUNTIME=ON` (docs/data-at-runtime.md), so no binary holds the
game's data tables. It checks each build's CMakeCache.txt for both and
that each binary carries `GDL_VERSION=1.2.0`, copies
only the allow-listed files above into `build/release/<version>`, writes
SHA256SUMS, and refuses anything else in that folder (no game data, no
texture packs). `--xbe` scans every shipped executable, the Mac app's and the
Linux folder's included, for the game's data tables (`--publish` needs it),
and gdl.nro's NACP must name Legacy Unbound at the version with an empty
romfs. The default is a dry run that prints what would be
uploaded. `--publish` uploads them as a draft release through gh, for
the owner to publish by hand, and only once both machines'
`tools/rc_check.py` statuses passed these very files (docs/release.md,
"6. The release-candidate gate"); `--skip-rc-check` is for emergencies.

## Tests

- `update_core` (ctest, src/update/tests/test_update.c): versions, the
  JSON scan, SHA-256 vectors, SHA256SUMS, which URLs may get the token,
  and the file swap.
- `release_selftest` (ctest): release.py's allow-list and version checks
  on fake builds, and the Linux tarball's: one with the disc in it, a file
  not on its list, a `lib/` link out, another version, a build with the
  data tables compiled in, all refused.
- `update_e2e_linux` (ctest on Linux, tools/scripts/update_e2e_linux.py):
  an older Linux install updated from the mock feed through
  `test_update linux-apply`: a bad hash and a tarball whose `lib/` links
  out are refused with nothing changed and nothing left behind; the
  release's tarball puts in its gdl, gdl-launcher, `lib/` and licence texts,
  while `disc/Default.xbe`, `gdl.iso`, `gdl.ini`, a save and a file of the
  player's stay as they were; the same version again does nothing; no
  request carried the token. `--tarball` runs it on a real package.
- `launcher_update_e2e` (ctest on Windows,
  tools/scripts/update_e2e.py): an older install in the build folder
  updated from tools/update_mock_server.py on localhost: a dev build never
  asks, a bad hash is refused with nothing changed, notify mode downloads
  nothing and names the release page, apply swaps in only
  the release's PC files, a planted gdl.ini, saves, first-run data and
  texture pack (in the user folder and the install) stay as they were,
  the next start removes the `.old`, and a token in the environment never
  reaches the mock. It also runs gdl.nro's update steps
  (`gdl_update_self_download`, `gdl_update_replace`, through
  `test_update switch-apply`) on a copy of the SD layout with gdl.nro
  inside `switch/gdl/`: a bad hash leaves gdl.nro as it was, a good one
  replaces it, and env.txt, gdl.ini, saves, first-run data, the disc and
  the texture pack stay untouched with nothing left beside the NRO.
- The launcher's `home-update`, `home-update-notify`, `home-update-notes`,
  `home-update-notes-notify` and `home-updating` screenshots, and
  gdl_ui_shots' `update-ask`, `update-ask-notes` and
  `update-ask-notes-end` pages. `GDL_SHOT_NOTES` (a release body's
  Markdown) and `GDL_SHOT_VERSION` give them real notes.
- `test_update` turns release bodies into notes: headings, a bold line
  as a heading, lists, a table, links, images, comments and the cut at
  a whole line.
