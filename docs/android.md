# Android

The game build that `gdl.nro`, pc64's `gdl.exe`, Linux's and the Mac's
`gdl` are (docs/pc64.md, docs/linux.md, docs/macos.md), for arm64 Android:
the same decomp C units, stubs, data fill and forwarders, over the SDL2
platform layer with OpenGL ES 3.2, as `libmain.so` in an APK. Controller
first; touch controls aren't there yet.

| | |
| --- | --- |
| Package | `org.legacyunbound.game` |
| ABI | arm64-v8a only |
| Android | 7.0 (API 24) or newer, OpenGL ES 3.2 (`glEsVersion 0x00030002`) |
| APK | about 6.4 MB (debug, `libmain.so` 4.8 MB, `libSDL2.so` 1.4 MB) |
| SDL2 | release-2.32.10, `libSDL2.so`, its own `SDLActivity` Java |
| Pages | linked for 16 KB pages (`-z max-page-size=16384`), loads on 4 KB ones |
| Signing | the release key for releases (below), Gradle's debug key otherwise |

Every Android path is behind `GDL_ANDROID` in CMake (set when the NDK's
toolchain file sets `ANDROID`), `--toolchain android` in
`switch_stubs.py`, or `__ANDROID__` and `GDL_GLES` in C; the Windows,
Switch, Linux and Mac builds are unchanged.

## Not yet on Android

- Touch controls.
- Getting exported saves (`.lus`) off the device: they stay in the app's
  internal folder ([cross-save.md](cross-save.md)). Upload saves and Sync work.

## Release builds

`android.py build --release --version 1.2.3` builds the players' APK,
`app-release.apk`: `versionName` 1.2.3, `versionCode` 10203 (each release
installs over the one before), `GDL_VERSION` in `libmain.so`, and signed
with the release key, or refused. The key is outside every repository:
`GDL_ANDROID_KEYSTORE` names the keystore and
`GDL_ANDROID_KEYSTORE_PASSWORD_FILE` a file holding only its password (alias
`legacy-unbound`, RSA 4096, PKCS12). On the Mac they are
`~/legacy-unbound-keys/android-release.jks` and `.password` beside it, both
mode 600. Losing the key means a new app that can't update the old one:
keep a backup of both files offline. Debug builds use Gradle's debug key.

The APK carries the licence texts in `assets/licences/` (release.py's list,
and SDL2's); FFmpeg's source goes in the release beside it. release.py
checks the APK: its name, `libmain.so` of the version, arm64 only, the
licence texts, no game file, and the data scan of `libmain.so`.

## Updates and changing the disc

The app updates itself from the releases (docs/updater.md, "Android"). Checked
on the RG552 against `tools/update_mock_server.py` (debug builds 1.2.3 and
1.2.4, the feed through `adb reverse`; debug builds allow plain HTTP to
127.0.0.1 only, `src/debug`): the offer, the download through the feed's
redirect, the SHA256SUMS check and Android's "allow installs from this app"
prompt. The install itself waits on that setting, which is the player's to
turn on.

The game's own requests (Report a problem, sync codes: src/report) go
through `NativeHttp.java`, Java's HttpURLConnection called from
`update_http.c` over JNI, since the NDK has no HTTP client of its own. One
call there is one request; the C follows a get's redirects and reads the
body in pieces, so progress and cancel work as on the other builds.

A long press on the app's icon has **Change game files** (shortcuts.xml),
which asks again. A picked image then wins over a copied folder; a newly
copied folder replaces the old one and forgets the image. The same menu has
**Import HD textures** ([hd-textures.md](hd-textures.md), "Android").

## Movies

`build_ffmpeg.py --target android --ndk <NDK>` (CMake runs it the first
time, with the NDK it builds with): the pinned LGPL release with the same
decoders-only configure as the other targets, as shared libraries for API
24 linked for 16 KB pages. configure's android target names them
`libavcodec.so` and so on, unversioned, as Android loads them; they go
beside `libmain.so` and into the APK's `lib/arm64-v8a` (about 1.9 MB). On
the RG552 the Midway logo played with one picture dropped, 0.8 ms decoding
and 1.3 ms converting a picture, sound and picture within 32 ms. A build
tree configured before this has `GDL_FFMPEG=OFF` in its cache: delete
`android/app/.cxx` once.

## Run files and crashes

In the app's internal files folder, with `gdl.ini` (`adb shell run-as
org.legacyunbound.game ls files`): `gdl.log` (or `GDL_LOG`),
`exit-state.txt` ("clean" at a normal exit), `missing.txt`, `fatal.txt`,
and `crash-<UTC time>.txt` for a fatal signal on any thread
(android_crash.c): the signal, the address, the registers, the frame
records and the unwinder's call chain, each address as `gdl+0x<offset>` in
`libmain.so`. `llvm-addr2line -f -C -e` the unstripped `libmain.so` in
`android/app/build/intermediates/cxx/` names them (GDL_CRASH_TEST=N
checked on the RG552: `gdl_platform_end_frame`, `GauntletMain`,
`gdl_game_main`, `SDL_main`). Android's own handler runs after it, so
the tombstone and the logcat backtrace are there as for any app.

At exit, libc ran every library's static destructors while Android's own
UI threads still ran, and one aborted on a mutex they had destroyed
(`FORTIFY: pthread_mutex_lock called on a destroyed mutex`, SIGABRT in
`hwuiTask0`), logged as a crash on every Quit. main.c's first exit handler
now ends the process with `_exit` once the game's own handlers have run
(its files written); the exit status isn't kept. That still lost about one
exit in three when starting again after netplay: the destructors of
libraries loaded after main started ran before it, while the pausing
activity kept hwui's task threads busy. So every `exit` in libmain.so goes
to main.c's `__wrap_exit` (`-Wl,--wrap=exit`), which runs only the exit
handlers libmain.so registered (`__cxa_finalize` on its own DSO), the
last of them that `_exit`.

## Back to the start screen after netplay

The game can't go back to its first frame in place, so after a netplay
session it starts again (net_title.c, docs/netplay.md "Leaving"), as the
PC starts a new gdl.exe. An app's process can't exec itself, so
`GameActivity.startAgain` (called over JNI with every `GDL_` setting of
the next run) starts `StartAgain`, an activity in a process of its own
(`:again`), and the game exits as at a Quit. StartAgain waits for the
game's process to end (5 s at most, then ends it), starts `DiscActivity`
with the settings (the `envv` extra, a string array, since the values hold
`;`), and ends its own process. DiscActivity opens the disc again, skips
the update check, and starts the game in a new task (`CLEAR_TASK`), which
sets them before SDL starts: `GDL_NET=off` (or the host's lobby again),
`GDL_RESTARTED=1` (gdl.log goes on), the player's own user folder. The
disc image's descriptor (`GDL_DISC_IMAGE=fd:N`) is the old process's, so
it isn't passed on.

## Build

The Android SDK with platform-tools, NDK r27 or newer and
`platforms;android-35`; JDK 17; CMake and Ninja on PATH (the host's, not
the SDK's); Python with `capstone` for the generators.

```sh
brew install --cask temurin@17 android-commandlinetools
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
yes | sdkmanager --licenses
sdkmanager "platform-tools" "platforms;android-35" "build-tools;35.0.0" \
  "ndk;27.2.12479018" "emulator" "system-images;android-35;google_apis;arm64-v8a"
avdmanager create avd -n gdl35 -k "system-images;android-35;google_apis;arm64-v8a" -d pixel_6

python3 tools/scripts/android.py build --python <venv>/bin/python3
```

`android.py build` writes `android/local.properties`, fetches Gradle
(pinned, SHA-256 checked) into `build/gradle` unless `gradle` is on PATH,
and runs `assembleDebug` in `android/`. Gradle clones SDL2's pinned tag
into `android/build/` once; CMake builds `libSDL2.so` from that checkout
and Gradle compiles its Java, so the two always match. The APK is
`android/app/build/outputs/apk/debug/app-debug.apk`.

## Renderer: OpenGL ES 3.2 (3.0 and 3.1 where that's all there is)

`GDL_GLES` (Android only) switches the desktop GL 3.3 core renderer to
ES 3.2 at compile time. Every function and constant in `gdl_gl.h` exists
in ES 3.2 with the same number, so the differences are few:

- The context: ES 3.2 and 8-bit color (platform.c).
- `glDepthRange` and `glClearDepth` take floats in ES (`glDepthRangef`,
  `glClearDepthf`): the loader puts shims taking doubles in the table
  (glload.c).
- Shaders: `#version 320 es` and `highp` defaults for floats, ints and
  samplers (d3d_shader.c); the generated GLSL is otherwise the same.
- `glReadPixels`: ES only promises RGBA bytes, so the window read and
  `GDL_SHOT` read RGBA and pack to RGB (gl.c, entry.c).
- Below ES 3.2 (the emulator: ES 3.0 on a Mac's GPU, 3.1 with SwiftShader)
  the context falls back to 3.0 and the shaders say `#version 300 es` or
  `310 es`. `glDrawElementsBaseVertex` comes only from
  `GL_OES/EXT_draw_elements_base_vertex` there, else the indices are
  rebased on the CPU: EGL returns a pointer for any name, so the core
  name "loaded" on ES 3.0 and drew nothing at all (a black screen with no
  GL error). `GL_CLAMP_TO_BORDER` without the extension clamps to the edge.
  The manifest still asks for ES 3.2; the fallback is for the emulator.
- GL errors are logged at frame end, the first 20 (`gdl: GL error`).
- Already handled at run time: no `GL_ARB_buffer_storage` (ES's is the EXT
  one), so vertices stream through `glMapBufferRange` as on the Mac; BC7
  falls back to the CPU decode where `GL_COMPRESSED_RGBA_BPTC_UNORM` is
  refused; anisotropic filtering only with the extension.

## The disc and the files

| Where | What |
| --- | --- |
| `Android/data/org.legacyunbound.game/files/disc` (external) | the player's extracted disc, or `gdl.iso` beside it; adb can write here |
| the app's internal files folder | `gdl.ini`, saves, generated data (SDL's pref path), the run files (`gdl.log`, `exit-state.txt`, ...): the game's working folder |

The app starts in DiscActivity, which looks for the game files there and
otherwise asks for them with Android's own picker (a pad drives both: the
D-pad moves, A picks):

- **Disc image**: an `.iso` anywhere on the device, used where it is. The
  app keeps Android's permission to it (`takePersistableUriPermission`)
  and opens it at each start; it must be a file on the device (a cloud
  folder's stream can't be read at random places) and an Xbox image (the
  XDVDFS magic, checked before the game starts). The game reads it through
  the descriptor: `GDL_DISC_IMAGE=fd:N`, each handle a `funopen` FILE of
  its own reading with `pread` (xiso.c).
- **Folder**: the extracted disc's folder, copied once into `disc/`
  (through `disc.part`, so a copy cut short is never taken for the disc);
  it must hold `default.xbe`.

Files read out of an image go through temporary files (file.c's
`temp_file`): in `TMPDIR`, the app's cache folder, since Android 9's
`tmpfile()` only tries `/data/local/tmp`. That also fixed the button-word
copies of the game's text files, which had silently failed.

Checked on the RG552 with a test image and folder holding only
`default.xbe`: both picked with the D-pad and A, the data filled from the
image through its descriptor, the folder copied and found.

For development, adb is quicker:

```sh
python3 tools/scripts/android.py install
python3 tools/scripts/android.py push-disc          # assets/disc, or --disc <folder>
adb shell run-as org.legacyunbound.game cat files/gdl.log
```

## Test runs

The intent's `env` extra sets the game's settings before it starts, as
environment variables do on the PC (GameActivity.java):

```sh
adb shell am start -n org.legacyunbound.game/.GameActivity \
  --es env "GDL_FIXED_CLOCK=1;GDL_FRAMES=600"
```

`android.py run` does that, waits for the game to stop and copies its run
files back. The statehash check of docs/statehash.md:

```sh
python3 tools/scripts/android.py run --out build/android-run --push tools/scripts/lockstep_pad.txt \
  --env GDL_HEADLESS=1 --env SDL_AUDIODRIVER=dummy --env GDL_FIXED_CLOCK=1 \
  --env 'GDL_PAD_SCRIPT=$EXT/lockstep_pad.txt' --env GDL_STUBS=continue \
  --env GDL_START_WAVE=0x100 --env GDL_STATEHASH=statehash.txt --env GDL_FRAMES=11300
python3 tools/scripts/statehash_diff.py build/android-run/statehash.txt <pc64 run>/statehash.txt
```

## Phones and handhelds

Android handhelds (Anbernic, Retroid, AYN, Ayaneo) are first-class
targets, not just phones.

- Landscape only, fixed to the device's normal way up (the manifest's
  `landscape`, `SDL_HINT_ORIENTATIONS` and `GameActivity.setOrientationBis`),
  and the whole screen, immersive. Phones no longer flip when turned over,
  on purpose: sensor landscape ignored rotation lock and turned the Ayn
  Thor upside down.
- Back is trapped (`SDL_HINT_ANDROID_TRAP_BACK_BUTTON`): many handhelds
  send it for a pad's B too, and it would close the activity.
- No touchscreen required (`android.hardware.touchscreen`
  `required=false`); the start screen and the game are driven by a pad.
- Built-in pads reach the game through SDL's GameController, as on the
  other builds; each one opened is logged (`gdl: pad: player N's
  controller is ...`). Anbernic's `joy2touch` (its pad-to-touchscreen
  mapper) shows up as a second pad that repeats the built-in one and was
  listed first, taking player 1: it is skipped (pad.c).
- Face buttons go by position, as on every platform: the bottom one is
  the Xbox's A, the right B, the left X, the top Y, whatever the letters.
  Pads that report by letter are put right, and the button pictures follow
  the letters on the pad: see "Controllers" below.
- Screen shapes: `[video] aspect = auto` draws at the screen's own shape
  (up to 32:9) and letterboxes the rest, as in a window on the PC. On the
  emulator with `adb shell wm size`:

| Screen | Shape | Drawn | Internal |
| --- | --- | --- | --- |
| 640x480 | 4:3 | 640x480 | 1x |
| 1024x768 | 4:3 | 640x480 | 2x |
| 2160x1440 | 3:2 | 720x480 | 3x |
| 1920x1152 (RG552) | 5:3 | 800x480 | 3x |
| 1920x1080 | 16:9 | 852x480 | 3x |
| 2400x1080 (phone) | 20:9 | 1064x480 | 3x |

The game's own 2D screens (title, menus) stay 4:3 and are pillarboxed;
3D scenes widen.

## Controllers

Most Android pads report their face buttons by position: Android's own
key layouts for Xbox, PlayStation and Switch Pro pads give the bottom
button `BUTTON_A`, whatever is printed on it. Handhelds with Nintendo-style
letters (A on the right, B at the bottom) often report by letter instead,
so the printed A came in as the Xbox's A, and the game's confirm sat on
the right. Two things put that right (`src/platform/pad_layout.c`,
`include/gdl_pad_layout.h`):

- `SDL_GAMECONTROLLER_USE_BUTTON_LABELS=0`, as on the Switch
  (`platform.c`): SDL 2.32's own Android mappings for 8BitDo pads, iBuffalo
  pads and old-Android Switch Pro Controllers go by position only then.
- A table of the pads SDL doesn't know. For one that reports by letter,
  pad.c swaps A and B (and X and Y where needed) in SDL's mapping for the
  device when it opens (`SDL_GameControllerAddMapping`), so the game, the
  menus and the button pictures agree. Only a pair still at SDL's Android
  default (`a:b0,b:b1`, `x:b2,y:b3`) is swapped: a pad SDL's list already
  maps by position, or one opened a second time, isn't swapped back. The
  log says what it did (`gdl: pad: <name>: A and B swapped to go by
  position`).

SDL_GameControllerDB's Android rows can't simply be loaded: SDL 2.32 makes
an Android pad's GUID from its vendor and product ids plus the buttons and
axes it reports, and most of the database's rows for handhelds date from
SDL builds that used the name instead, so they never match. The table
matches by ids and by name.

The button pictures: `[controller] glyphs` is `auto` on Android (a new
gdl.ini, and an older one's `xbox`, written out when there was no other
choice, once: settings version 8). Auto shows the Switch's buttons, by
position as the Switch build does (B, A, Y, X on the bottom, right, left
and top), when the first pad SDL lists at start (the built-in one on a
handheld) has Nintendo-style letters, and the Xbox's otherwise. The log
says which (`gdl: glyphs: auto: ...`). Options > Controls > Buttons >
Pictures steps it (Auto, Xbox, Switch), saves it to gdl.ini and changes
the pictures at once (docs/pc-settings.md). A pad connected after start
doesn't change what Auto picked.

Devices with a layout setting of their own: AYN's controller style (Odin
or Xbox) and Retroid's (Nintendo or Xbox) change the pad's product id, so
the table tells the two apart and only the by-letter style is swapped; the
printed letters stay Nintendo-style either way, so the pictures do too.
Anbernic's NS / Xbox mode tile isn't known to change the ids; on those, if
the buttons come out wrong, Options > Controls > Buttons sets them per
player.

| Device | Android name, ids | Letters | Reports by | Here | Source |
|---|---|---|---|---|---|
| Anbernic RG552 | `retrogame_joypad`, 484b:1101 | Nintendo | A/B by letter, X/Y by position | A/B swapped | checked on the device |
| AYN Odin | `Odin Controller`, 2020:0111 | Nintendo | letter (both pairs) | both swapped | RetroArch autoconfig `Odin_Controller.cfg`, SDL_GameControllerDB |
| AYN Odin, Xbox style | `Odin Controller`, 2020:0112 | Nintendo | position | letters only | RetroArch autoconfig |
| AYN Odin 2, 2 Portal, 2 Mini | `Odin Controller` (unchecked) | Nintendo (unchecked) | unchecked | as the Odin, by name | unchecked |
| AYN Thor | `Thor Controller` (unchecked) | unchecked | unchecked | not in the table | a community app's source |
| Retroid Pocket 2S, 4, 4 Pro, 5, Mini, Flip 2 | `Retroid Pocket Controller` (2022:3001 on the 5) | Nintendo | letter (both pairs) | both swapped | RetroArch `Retroid_Pocket_5.cfg` (the 5); the others unchecked, same name |
| Retroid Pocket, Xbox style | `Xbox Wireless Controller`, 2022:3002 | Nintendo | position | letters only | RetroArch `Retroid_Pocket_5_Xbox.cfg` |
| Retroid Pocket 2+ | `Retroid Pocket 2 Plus Controller`, 2022:0111 | Nintendo | letter | both swapped | RetroArch autoconfig |
| Retroid Pocket 3, 3+ | `Retro Station Controller`, 2022:0112 (the 3) | Nintendo | letter | both swapped | RetroArch autoconfig (the 3; the 3+ unchecked) |
| Anbernic RG556, RG557, RG406H, RG406V, RG Cube, RG477M | unchecked | Nintendo | unchecked (a database row "Anbernic Handheld" reports A/B by letter, X/Y by position, as the RG552) | not in the table | SDL_GameControllerDB, reviews |
| Ayaneo Pocket Air, S, Micro, DMG, EVO | unchecked | Xbox (unchecked) | unchecked | not in the table | Ayaneo's site |
| Logitech G Cloud | unchecked | Xbox | position | nothing needed | SDL_GameControllerDB |
| Razer Kishi (V1, V2) | `Razer Kishi`, 27f8:0bbf | Xbox | position | nothing needed | SDL's controller list, RetroArch |
| Razer Edge | unchecked | Xbox (unchecked) | unchecked | not in the table | none |
| Backbone One | 358a:0103, 358a:0104 | Xbox (PlayStation edition: symbols) | position | nothing needed | SDL's controller list |
| GameSir X2, X3 | unchecked | Xbox (unchecked) | position (unchecked; the X5 Lite does) | nothing needed | RetroArch autoconfig for the X5 Lite |
| 8BitDo, D-input mode | `8BitDo Pro 2` 2dc8:6006, `8BitDo Lite 2` 2dc8:5111, others 2dc8 | Nintendo | letter; the SN30 Pro's 2dc8:6101 by position (AOSP key layout) | Pro 2 and Lite 2 swapped; the rest by SDL's list | RetroArch autoconfig, SDL's list, AOSP `Vendor_2dc8_Product_6101.kl` |
| 8BitDo Ultimate | `8BitDo Ultimate wireless`, 2dc8:3012 | Xbox | position | nothing needed | RetroArch autoconfig |
| 8BitDo, X-input or Switch mode | as an Xbox 360 or Switch Pro pad | Nintendo | position | X-input: Xbox pictures (it reports as an Xbox pad) | RetroArch autoconfig |
| Xbox Wireless Controller (Bluetooth) | 045e:0b13, 02e0, 02fd | Xbox | position | nothing needed | AOSP key layouts |
| DualShock 4, DualSense (Bluetooth) | `Wireless Controller` 054c:05c4/09cc, `DualSense Wireless Controller` 054c:0ce6 | PlayStation | position (Cross is A) | Xbox pictures | AOSP key layouts |
| Switch Pro Controller (Bluetooth) | `Pro Controller`, 057e:2009 | Nintendo | position (Android 10 on); by letter on 9 and older, which SDL's list fixes | letters only | AOSP `Vendor_057e_Product_2009.kl`, SDL's list |

"Unchecked" rows need a device log (`adb shell getevent -lp`, or the
game's `gdl: pad: player 1's controller is ...` line) before they get a
swap; until then a wrong one is fixed in Options > Controls > Buttons.

## On an Anbernic RG552

Android 9 (API 28), RK3399 (2 big Cortex-A72 cores, 4 A53), Mali-T860 with
OpenGL ES 3.2 (driver r18p0, no `GL_EXT_buffer_storage`, no anisotropic
filtering), 1920x1152 (5:3), 4 GB. Reached over adb on Wi-Fi (`adb tcpip
5555` once over USB, then `adb connect <ip>:5555`). Copying the disc over
its Wi-Fi ran at about 130 KB/s; over USB, 16 MB/s.

- Vertex streaming: Mali drivers copy a whole buffer when one the GPU
  still reads is written ("ghosting"). Through the 16 MB ring with
  `BufferSubData` GPU memory grew by about 1.8 GB in ten seconds of A1's
  loading and Android's low-memory killer stopped the game; mapped with
  an invalidate bit (`GDL_GFX_STREAM=map`) a driver thread spent all its
  time copying, 3 pictures a second. Android's default is
  `GDL_GFX_STREAM=append` (gl_d3d.c): unsynchronized maps, with no
  invalidate bit, of ring ranges nothing has used since the ring was last
  orphaned, and the whole ring orphaned (`BufferData`) when it wraps.
  Nothing is copied and memory stays flat. `orphan` (each draw's bytes in a
  buffer of their own) also works, at about 32 us a GL submit against 23.
- Defaults on Android (config.c): 1x, no MSAA, no anisotropy, vsync on,
  the render thread on. Caps (docs/pc-settings.md, "Caps per device"):
  Resolution up to the largest scale whose 480 x N lines are at most twice
  the screen's height, and always at least 3x: 3x on a 720p handheld, 4x
  at 1080p, 8x on a 4K TV over USB-C. The cap follows the screen as the
  game runs (plugging into a TV, or out), and a scale saved on the TV is
  only lowered for the run on the handheld's own screen, never written
  back over (unless the GPU can't draw it at all). MSAA at most 4x, a
  higher `gdl.ini` value lowered and written back at start. Measured in A1 (lockstep pad, SurfaceFlinger's
  present times):

| Settings | Game frames | Pictures a second |
| --- | --- | --- |
| 3x, 4x MSAA (the desktop's) | about 10 a second | under 10 |
| 2x, no MSAA, no render thread | 28 a second | 28 |
| 2x, no MSAA, render thread | 28 a second, 128 of 300 late | 40 |
| 1x, no MSAA, render thread, `orphan` | 29.4 a second, steady | 57 (worst 33 ms) |
| 1x, no MSAA, render thread, `append` (the default) | 30.0 a second | 59.2 (95% within 16.8 ms) |

  At 2x the GPU's fill rate is the limit; at 1x the render thread
  (29 ms a game frame for the game's picture and the one in between;
  about 220 GL submits each after batching). The game thread spins on
  the clock between frames, and on the RK3399 every `clock_gettime` enters
  the kernel: about half its samples in simpleperf, but on a core of its
  own.
- Buttons, sound and leaving with Home then coming back all work.
- **Report a problem** goes by the pad: A or a tap on the page brings up
  Android's keyboard, which types into the box, and the report is sent over
  the game's own HTTP ([report.md](report.md)).

## The emulator

`-gpu host` on a Mac gives ES 3.0 over Metal; `-gpu swiftshader_indirect`
gives ES 3.1 in software (slower, closer to a real driver). Both draw the
game with the fallback above. A test AVD: `avdmanager create avd -n gdl35
-k "system-images;android-35;google_apis;arm64-v8a" -d pixel_6`; other
shapes with `adb shell wm size WxH` (and `wm size reset`).

## CI

ci.py's `android` step runs on the Mac (`STEP_HOSTS`), when a change
touches shared code, `src/platform`, `src/game`, `android/` or the tools
(`PATH_STEPS`). It builds the debug APK (`android.py build`), then
`tools/scripts/android_ci.py` boots its own headless emulator: the
`gdl35` AVD (made from the image above when missing) on console port 5584,
`-no-window -no-audio -no-snapshot-save -gpu host`. Every adb call is
pinned to it with `ANDROID_SERIAL`, so a handheld also on adb is never
touched, and it is shut down at the end, pass or fail. About 3 minutes
warm (the boot about 15 to 50 s, the APK about a minute when little
changed). On it:

- **Online features** (`netcheck.py --android`, docs/report.md "Tests"):
  the installed APK with `GDL_NETCHECK` sends a report, makes and redeems
  a one-off code, pushes, pulls, pairs and forgets a sync key, and checks
  the release feed, through the Java HTTP backend, against the mocks on
  the Mac, reached with `adb reverse` (the debug APK allows plain HTTP to
  its loopback: `android/app/src/debug`).
- **Leaving and coming back** (`android_lifecycle.py`, with the disc): the
  game on the real clock, `GDL_STATEHASH`'s file read live as a frame
  counter; three times each, Home then back through the launcher icon's
  intent, and the screen off then on with the keyguard dismissed. After
  each: gdl.log has one more "app in the background" and "app in the
  foreground", the frames go on, and a screencap isn't black; at the end no
  GL error and the game still running. On the APK from before #342 it
  fails as that bug did: the frames go on with a black picture (0% lit).

- **The game's rules** (`gamecheck.py --android --only fight`, docs/statehash.md
  "Real rules"): the fighting run into A1 with damage on, about a minute
  on the emulator; enemies must attack and hurt the player.
- **Back to the start screen after netplay** (`android_netplay_restart.py`,
  with the disc and `--host-exe`, which ci.py sets to `build/ci-mac/gdl`):
  a headless host on the Mac, the game on the emulator joining it through
  10.0.2.2 (the emulator's alias for the Mac; `GDL_ANDROID_EMU_HOST`
  overrides it, the one private address the PII hooks allow) and leaving at `GDL_NET_LEAVE_AT`; then gdl.log says it starts
  again and shows the start screen, in a new process that goes on running,
  its picture isn't black, and logcat has no crash.

`python3 tools/scripts/android_ci.py` runs the same by hand after
`android.py build`; `--gpu swiftshader_indirect` for software GL.

## Rollback's write tracking

`GDL_WT_PROTECT=1` (netstate_wp.c) works as on 64-bit Linux, with the
fault's ESR read from the signal frame's `esr_context` record (arm64 has
no page-fault error code), and the kernel's page size read with
`sysconf(_SC_PAGESIZE)`: 4 KB or 16 KB on Android.
