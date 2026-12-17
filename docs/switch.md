# Nintendo Switch build

A homebrew target (devkitPro, libnx) inside this repo: the same CMake
project, the same platform layer and XDK modules, built for arm64 Horizon
and packed as NROs. Testing on a real console follows
[switch.md](switch.md).

## What builds

| NRO | From | What it does today |
| --- | --- | --- |
| `build/switch/src/platform/smoke/gdl_smoke.nro` | `src/platform/smoke/smoke.c` | The platform smoke test, below. Boot this one. |
| `build/switch/gdl.nro` | `src/platform/sdl/main.c`, `src/game/` | The game: the platform layer, then the decomp's `GauntletMain`. Functions without C are stubs that log and stop it (below). |
| `build/pc64/RelWithDebInfo/gdl.exe` | The same as `gdl.nro`, with `-DGDL_GAME_C=ON` on 64-bit Windows | Not an NRO: `gdl.nro`'s game build on the PC, to reproduce a console run headless (docs/pc64.md). |

Both are about 6 MB and use libnx's default icon (no game art). The test
executables of the XDK modules build too, as ELFs only, so CI proves all of
the platform code compiles for arm64; they don't run on the Switch.

## Packages

devkitPro with the Switch group, plus these (all from `dkp-pacman`):

```sh
dkp-pacman -S switch-dev switch-cmake switch-sdl2 switch-mesa switch-pkg-config
```

`switch-dev` is libnx, devkitA64 and switch-tools (elf2nro, nacptool,
nxlink); `switch-cmake` is `Switch.cmake`. `switch-sdl2` needs
`switch-mesa`, which needs `switch-libdrm_nouveau`. The PC has libnx
4.12.0, devkitA64 r30 (gcc 16.1.0), switch-sdl2 2.28.5, switch-mesa 20.1.0
and switch-tools 1.13.1; nothing had to be installed for this.
`switch-glad` is installed on the PC but not used: the port loads GL
through its own table (`src/platform/gl/gdl_gl.h`) and
`SDL_GL_GetProcAddress`.

## Build

On Windows, from devkitPro's MSYS shell (`C:\devkitPro\msys2\usr\bin\bash.exe -l`),
with the native Python for the generator:

```sh
cmake -S ~/repos/gdl-port -B ~/repos/gdl-port/build/switch -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_DEPENDS_USE_COMPILER=OFF -DPython3_EXECUTABLE=/c/path/to/python.exe
cmake --build ~/repos/gdl-port/build/switch --parallel 4
```

- `CMAKE_DEPENDS_USE_COMPILER=OFF`: devkitA64's gcc writes `C:/` paths
  into its depfiles and MSYS make reads the colon as a second target.
- On Linux or macOS drop that flag and the Python path; Ninja works too.
- `python tools/ci.py` runs the same build (step `switch`, in
  `build/ci-switch`) whenever it finds devkitPro, and checks both NROs
  have an NRO header and an AArch64 ELF. Without devkitPro the step says
  `skipped`; `--no-switch` skips it on purpose.

## How it fits the platform layer

Nothing above `src/platform/` knows it is on a Switch.

| Part | Switch side |
| --- | --- |
| Window and GL | switch-sdl2's video driver gives an EGL window; the same GL 3.3 core context the PC asks for comes from Mesa's nouveau driver (switch-mesa), so `src/platform/gl/` and the D3D8 layer are unchanged. The D3D back buffer (640x480) is scaled into the 1280x720 (handheld) or 1920x1080 (docked) screen by the existing present blit. |
| Pads | SDL's Switch joystick driver and its built-in game controller mapping feed `src/platform/xdk/xapi/pad.c`: the Joy-Con pair or Pro Controller is an Xbox pad. Face buttons map by position (below). switch-sdl2 opens all eight Npad slots as controllers at start-up whether or not anything is attached (joystick 0 is No1 plus the handheld Joy-Con, joystick i is No(i+1)), and sends no hot-plug events. So on the Switch `pad.c` counts ports 1 to 3 as plugged in only while libnx reports a controller style on that slot (`src/platform/switch/nx_pad.c`), checked each time the game asks. Port 0 is always present, as on the PC. The first sitting saw `pads seen 0xF` with only the handheld Joy-Con before this. Up to four players: switch-sdl2 sets single Joy-Con to sideways (horizontal hold) with their own button mapping, and opens the system controller screen by itself when the Joy-Con leave the console. Minus and plus held together on any pad open that screen on demand (`gdl_nx_pad_setup`, for four players, each box in that player's panel colour), to pair a third and fourth controller or split a Joy-Con pair mid-game. |
| Audio | SDL's Switch audio driver at 48 kHz S16 stereo, the format `src/platform/xdk/audio` already mixes. |
| Start-up | `src/platform/switch/nx_init.c`, through libnx's `userAppInit`/`userAppExit` hooks, so `main()` is the PC's. Every executable links it. |
| Floats | `-ffp-contract=off -fwrapv` on the port and game code (no FMA contraction on arm64). |
| Screen | `src/platform/sdl/platform.c` opens the window at 1280x720 handheld or 1920x1080 docked (`appletGetOperationMode`), and on the `OnOperationMode` hook resizes it; switch-sdl2 remakes the EGL surface at the new size, and the present blit already reads the drawable size each frame. |
| HOME and sleep | `src/platform/switch/nx_applet.c` sets focus handling to `SuspendHomeSleepNotify` (the system still suspends the process, and the `OnFocusState` hook still fires) and hooks `OnFocusState`, `OnResume` and `OnOperationMode`. Out of focus, `gdl_platform_poll` pauses the SDL audio device, stops rumble, pauses the real clock (so no long frame after) and waits without presenting until focus is back. Started from a launcher by title takeover, though, HOME freezes the process with no focus message before or after (check S3), so `platform.c` also treats a gap of over a second between polls as a freeze: the clock skips it, leaving one frame, and held rumble is sent again. After a wake from sleep, a log that went to nxlink (whose socket the sleep's Wi-Fi drop kills) goes on in `gdl.log` on the SD card, appended (`gdl_nx_log_after_wake`). |
| Rumble | `src/platform/switch/nx_rumble.c`: `XInputSetState` goes to HD rumble on every actuator of the pad (both Joy-Cons of a pair, attached or not, or both sides of a Pro Controller): the left (heavy) motor is the low band at 160 Hz, the right (light) motor the high band at 320 Hz, 0-65535 as 0-1 amplitude. switch-sdl2's own `SDL_GameControllerRumble` reaches one actuator only, so it is only the fallback off the Switch. One actuator plays both bands and saturates when their amplitudes add up past 1, which lost the high band under the low one with both motors at full (S5); the pair is scaled down together to a sum of 1, keeping their ratio (`gdl_nx_rumble_mix`). |
| Crashes | `src/platform/switch/nx_crash.c`, libnx's `__libnx_exception_handler`: a text report (reason, ESR, FAR, PC, LR, SP, FP, x0-x28, a frame-pointer backtrace with module offsets, the module base and the NRO's build id) in `crash-<UTC time>.txt` and the log. Then the fault goes on to Atmosphère, which writes its own report. Port code builds with `-fno-omit-frame-pointer` on the Switch for the backtrace. |
| Touch, motion | Not used, stubbed: the Xbox had neither. |

### Face buttons: by position

Decided 2026-11-16: the game sees the button in the Xbox button's place,
not the one with the Xbox button's letter.

| Xbox | Switch button | Where |
| --- | --- | --- |
| A | B | bottom |
| B | A | right |
| X | Y | left |
| Y | X | top |

switch-sdl2's built-in mapping for the Switch's own controllers is
already positional (`a:b1,b:b0,x:b3,y:b2`, with libnx's A, B, X, Y as
buttons 0 to 3), and `pad.c` passes SDL's A, B, X, Y straight to the Xbox
ones. `nx_init.c` also sets `SDL_GAMECONTROLLER_USE_BUTTON_LABELS=0`, so
SDL never swaps to labels (`env.txt` can override it for experiments).
Hardware check 3 confirms it from the log.

The game's prompts ("Back", "Select", "Accept", "Cancel", "Press  Button
when done") draw round A and B pictures from its own data. The Switch build
swaps each one at texture upload for a Switch button drawn in code, dark
grey with a light letter, naming the Switch button in that place: the green
A shows as B, the red B as A (and the blue X as Y, the yellow Y as X, though
no screen seen so far draws those two). `src/platform/xdk/gfx/button_glyphs.c`
finds the pictures by a hash of their texels and tells them apart by the
colour the game's palette gives them.
`glyphs = xbox` under `[controller]` (or `GDL_GLYPHS=xbox`) keeps the
originals; on the PC that is the default and `switch` turns it on.

The controller picture on Options > Controls > Control Style is three
textures with the label lines baked in (an Xbox controller with its
coloured buttons and the XBOX logo). `controller_picture.c`, next to the
glyphs, finds them by hash and draws a dark Pro Controller under the game's
own line texels: by position, every face button, stick and the D-pad sit
where the lines already end. The triggers' L and R badges read ZL and ZR,
the White button's line (the Switch's L) ends at an L badge, and Start's,
which ended low in the middle where no Pro Controller button is, ends at
a + badge. The Black button had no line.

The word START in the game's text reads PLUS (`src/platform/button_words.c`):
the game's fonts have no + sign. That covers the text files (`*.ROM`,
rewritten as `gdl_fopen` opens them, with each string keeping its offset:
"PRESS THE PLUS BUTTON", "PLUS/PAUSE MENU") and the XBE's own four
"Press START" strings (title, save screen), changed in the data fill on
the Switch after the SHA-1 check, or in the image on the PC boot path. All
three follow `glyphs`.

## Files on the SD card

Everything lives in `sdmc:/switch/gdl/` (nxlink and hbmenu don't create
it; make it once):

| Path | What |
| --- | --- |
| `gdl_smoke.nro`, `gdl.nro` | The NROs. |
| `gdl.log` | stdout and stderr when the NRO was not started by `nxlink -s`. |
| `previous-run.log` | The run before's `gdl.log`, kept at start for a problem report after a crash (docs/report.md). |
| `exit-state.txt` | Removed at start, `clean` after a normal exit: missing means it crashed. |
| `missing.txt` | `gdl.nro` only: one line per missing function a stub caught, `0x<Xbox address> <name> <caller>`, appended run after run. |
| `crash-YYYYMMDD-HHMMSS.txt` | The port's crash report (UTC), one per crash; the newest 5 are kept (`gdl.nro`). Offsets map back with `aarch64-none-elf-addr2line -f -e <the build's .elf> 0x<offset>`. |
| `report-seen.txt`, `legacy-unbound-report-*.lur` | Report a problem (docs/report.md): the crash already offered, and a report that couldn't be sent. |
| `env.txt` | Optional settings, one `GDL_NAME=value` per line, `#` for comments: the PC's environment variables (`GDL_FRAMES`, `GDL_PAD_SCRIPT`, `GDL_FIXED_CLOCK`, ...). |
| `disc/` | The player's extracted game files (`GDL_DISC_DIR`), when the game runs. |
| `gdl.iso` | Or the player's own disc image (`GDL_DISC_IMAGE`). |
| `user/` | Saves and the other Xbox drives (`GDL_USER_DIR`). |
| `hd-textures.gtp` | Optional: the 2x HD texture pack the PC launcher builds from the player's disc ([hd-textures.md](hd-textures.md)); `hd_textures = off` in `user/gdl.ini` turns it off. |

`env.txt` wins over the defaults (`user/`, then `disc/` or `gdl.iso` if
present). The NRO's romfs is empty and will only ever hold the port's own
files. Game files stay on the player's SD card and are never in an NRO,
in git or in a release.

## The game build (gdl.nro)

`gdl.nro` links every unit of the decomp that builds for aarch64
(`gdl_game`) and calls `GauntletMain`, the game's main loop, once the
platform layer is up (`src/game/entry.c`). The `.cpp` units (the mb and pb
engine, `g3dmain`, `shell3d`, `bigape`, the WMV player) compile as C++
without exceptions or RTTI; their headers put the game's functions in
`extern "C"` blocks, so they keep their C names. On the Xbox, `main` in
`g3dmain.cpp` starts the display, pads and timer first; the port's own
`main` wins the link and calls `GauntletMain` instead, so the game will hit
missing functions early. Each one
is a generated stub (`tools/scripts/switch_stubs.py`): the first call logs

```
gdl: missing function _InitAnim (0x00014A80), called from 0x...
```

to `gdl.log` (or nxlink) and appends `0x00014A80 _InitAnim 0x...` to
`missing.txt`, then the game exits with code 70 (a clean exit: the log
ends normally and `exit-state.txt` says `clean`). The caller maps back with
`aarch64-none-elf-addr2line -f -e build/switch/gdl.elf`. With
`GDL_STUBS=continue` in `env.txt` a stub returns 0 instead, so one run
can name several functions before something crashes (the crash report
then says where). A 0 can also leave the game looping on a call that
should return non-zero, so in continue mode a stub called over 100,000
times from one caller logs `gdl: stub _X spinning at 0x...`, adds a line
ending in `spinning` to `missing.txt` and exits with code 70.

`GDL_START_WAVE=0x100` in `env.txt` (a debug option, off unless set)
starts the first level after character select at that wave instead of
the Tower: `0x100` is A1, `0x200` is B1 (the world in the high byte, the
level below). It sets the game's own `Options.startwave` on the first
`init_next_level` (and `Options.no_damage` too with `GDL_NO_DAMAGE=1`), from a
`src/game/patches.txt` block in `gamemain.11.c`; with the pad script's
route through the menus it reaches a level hands off. pc64 takes the same
variable from its environment.

The first hardware run (2026-11-19, 16cef50) hung that way with a black
screen: `init_psx2` loops on `sceSifRebootIop` and `sceSifSyncIop`, which
`shared/fakelib.h` folds onto `sceGsSyncV` (return 1). The decomp has no
C for the three functions fakelib.h folds onto, so
`src/game/fakelib_folded.c` defines them with the bodies the header
documents (`sceGsSyncV` returns 1, `sceGsSetDefDrawEnv` returns 0,
`AudioEndGame` is empty) and they no longer get stubs.

The platform layer implements the Windows and XDK functions under a `gdl_`
prefix (`include/xdk/xapi.h`: `#define GetTickCount gdl_GetTickCount`),
so the game's plain names went unresolved and were stubbed: file I/O
(`CreateFileA`, `ReadFile`, ...) and timers among them (hardware run 3).
For each name the platform defines as `gdl_<name>`, `switch_stubs.py`
writes a one-instruction trampoline (`GetTickCount: b gdl_GetTickCount`)
in place of a stub; the report calls them `forwarded`.

Under hbloader an NRO's exit returns to the loader in the same process,
and any thread still alive then brings up Atmosphère's "The software was
closed because an error occurred", even after a clean exit. On the Switch
`gdl_platform_init` registers `gdl_platform_shutdown` with `atexit`, so a
stub's `exit(70)` also closes SDL's audio and timer threads.

### Starting again from the Homebrew Menu

The loader also hands the next NRO the same heap memory. Pages the first
run left with the kernel or a system service (a transfer memory never
closed, a thread stack never unmapped, a device mapping) stay unwritable
or shared in the process, and the second gdl.nro started in the same
Homebrew Menu session faulted in malloc the first time it wrote one (seen
on the test Switch, 2026-11-26; a fresh Homebrew Menu session worked).
`src/platform/switch/nx_heap.c` replaces libnx's weak `__libnx_initheap`:
it takes the same heap but hands newlib only the longest run of plain
read-write pages (never less than 64 MB), and logs what it skipped
(`gdl: heap: ... still locked by an earlier NRO`). At exit, after the
port's own clean-up, it checks the heap again and writes any page still
locked to `sdmc:/switch/gdl/heap-exit.txt` (and the log, when that is the
SD card's): the address, memory type, attribute (1 borrowed, as by a
transfer memory or a mapped stack; 4 device-mapped) and permission name
what the run leaks. The update check and download threads are joined at
exit, and libcurl's TLS released, instead of being left detached.

To test it, a release-stamped build (`-DGDL_VERSION=99.0.0`, so the check
finds nothing newer and downloads nothing) runs the update check from the
start screen, with its sockets, TLS and thread. `GDL_START_SCREEN_SECS=<n>`
in env.txt quits from the menu after n seconds, once the check is done.
Start it twice in one Homebrew Menu session. `GDL_FRAMES` skips the start
screen and the check with it, so runs that use it never brought up the
network (a test Switch, 2026-11-26: five dev-build launches in one session, all
clean).

Result (a test Switch, 2026-11-26, both builds 99.0.0 with only
`GDL_START_SCREEN_SECS=40`; the console's wrong clock failed the TLS
certificate check, after sockets, curl and the thread had come up):
main 8f0e23b crashed on the second launch from both Sphaira and
nx-hbmenu, a data abort in `memset` from the start screen's first drawing
(`fill_path`, launcher/ui_draw.c), writing the first byte of a page
(far ...FD000). This branch ran two launches on each path with no crash.
Every start found the heap clean and every exit left 0 locked ranges, so
what cures it is the exit clean-up (the update thread joined, libcurl's
TLS released), most likely the detached check thread's stack, which was
never unmapped. The heap skip did nothing in these runs; it stays as a
safety net and as the report of what leaks.

### The game's data from the XBE

Data the decomp has no C for (strings, tables, initialised pointers: 940
names at the aa79d43 pin) is a zeroed stub in `stubs.c`. Hardware run 3
stopped on one: `init_psx2` writes through `lbl_0012C2F4`, a pointer the
Xbox initialises, which was NULL. Before `GauntletMain`, `src/game/entry.c`
calls `gdl_game_data_fill` (`src/game/datafill.c`), which fills every stub
from the player's `default.xbe` (`GDL_XBE`, else the disc's, through
`include/gdl_xbe.h`):

- The XBE must be the one the decomp was made from: its SHA-1 against
  `decomp/config/xbox/default.sha1`. Otherwise the game stops with code 71.
- `switch_stubs.py` reads each stub's `extern` declarations in the
  generated decomp to choose its layout. Scalars and arrays of non-pointers
  keep the Xbox bytes. A pointer (`T *x`, function pointers) or pointer
  array (`T *x[N]`, `T *x[N][M]`: N * M of them) gets 8-byte slots.
  Until 2026-11-27 only the first dimension counted, so `WeapHoldFxTree`
  (`[4][5]`), `FamiliarTree` (`[4][2]`) and `shop_bg` (`[4][5]`) had their
  Xbox size: players 3 and 4's rows ran into the next stub, and in
  `WeapHoldFxTree`'s case put host pointer bits into players' missile node
  flags (a 4-player LAN desync, docs/netplay.md). Each 32-bit Xbox word becomes the
  host address of the symbol it falls in, plus the offset. The lookup
  table, `datafill_table.c`, lists every game symbol the link has by Xbox
  address: names and addresses only.
- An address no symbol covers (string literals and tables without a name,
  .bss nobody named) points into a shadow of the whole Xbox image: the
  XBE's sections at their addresses, the rest zero, 12.5 MB kept for the
  run. `lbl_0012C2F4` and the PS2 register pointers (`D2_CHCR`,
  `GS_DISPFB1`, ...) all hold 0x1388BC, which lands there.
- Raw stubs keep any addresses they hold as 32-bit Xbox values, since
  their layout has no room for 8 bytes. Start-up logs how many there are,
  and lists stubs whose declarations disagree or that have none.
  `lbl_0011BE1C` is declared `[]` with no size, so its count runs past the
  array, and those words are logged as outside the image.
- Raw stubs get at least 0x800 bytes, twice their room if more. The room
  to the next symbol isn't a safe size: labels sit inside structs, some
  stubs are declared with placeholder types the code casts to bigger ones,
  and types with pointers are larger on aarch64 (runs 8 and 9 crashed on
  neighbours overwritten that way).

### Model files in the host layout

A model's geometry file (`OBJECTS.PS2`) is read whole, and on the Xbox
`SetupModel` turns the 4-byte offsets in its `MODELHEADER`, `ROMOBJECT`s
and `ROMTEX`s into pointers in place. With 8-byte pointers the file's
layout no longer matches the C structs, and the engine later stores host
pointers into them (`ROMTEX.TexDef`). `SetupModel` has no C in the decomp
yet, so on the Switch `src/game/model_expand.c` defines it: it builds host
copies of those three structs from field tables that
`tools/scripts/gen_layouts.py` generates out of the decomp's headers (each
field's Xbox offset from its comment, its host offset from `offsetof`),
and points the model at them. Structs without pointers (`OBJDEF`,
`TEXDEF`, `SUBOBJECT`) and the geometry and texture data stay in the
loaded block. `ROMTEX.TexBase` keeps the file's offset, which
`pbSetupTexture` rebases. 697 of the disc's 700 `OBJECTS.PS2` files have
the expected header (version `F00B000D`); `ITEMS/DEMO` and two levels have
older versions.

A hardware run needs, in `sdmc:/switch/gdl/`: `gdl.nro`, and the player's
game files as `disc/` (`tools/scripts/extract_xiso.py`, with
`default.xbe`) or `gdl.iso`.
Start it from hbmenu with R held over a game (full memory), or send it with
`nxlink -s gdl.nro` to see the log live. Bring back `gdl.log`,
`missing.txt`, `exit-state.txt` and any `crash-*.txt`.
`build/ci-switch/switch-stubs/switch_stubs.json` has every stub's original
address, owner and status, to look the names up.

## Frame pacing and the CPU clock (gdl.nro)

The game paces itself to 34 ms a frame (29.4 fps; [pc-settings.md](pc-settings.md),
"Frame pacing"). On the Switch `vsync` defaults to 1: the screen and the TV
output are 60 Hz, so each frame lasts two vblanks, a steady 30.00 fps, and
the game still counts its 34 ticks. Measured on the test Switch, handheld, standing
in A1 and in D3 among generators for 4,800 frames: a 33.33 ms mean, the
worst frame 33.6 ms, none over 34 ms. With `vsync = 0` the same scenes ran
at 29.2 to 29.4 fps. A `gdl.ini` written by an older build keeps its
`vsync = 0`; set it to 1 there.

gdl.nro runs the CPU at 1785 MHz while it runs, the system's own boost
clock (`nx_cpu.c`; `cpu_boost` under `[switch]`, `GDL_NX_CPU_BOOST`,
`GDL_NX_CPU_MHZ`), and puts the clock back at exit. The log says which:
`gdl: CPU clock 1785 MHz (was 1020)`.

For measuring: `GDL_FRAME_STATS=1` prints the wall time between frames every
600 frames (mean, worst, how many over 34 ms); `=2` also prints each frame
over 50 ms with its number. `GDL_SHOT` writes its picture in one go (a
row at a time stalled the game about 12 s a shot on the SD card; now about
0.4 s). nxlink passes about 256 characters of arguments: put the ones that
matter first, as later ones are dropped without a word. With `=2` each
600-frame line also has where the time went: the tick-count wait (what the
frame doesn't use), the swaps, and with `interpolate` the in-between frame's
parts (recording, pairing, vertex table, blending, GL draws and submits).

A Switch swap doesn't wait for the vblank, so with `vsync` on a thread
(`nx_vsync.c`) waits on the display's vsync event ("Internal" handheld,
"External" docked, reopened at each docking change; libnx's window already
holds "Default") and stamps each vblank on the clock. Each frame then
starts at the vblank its picture is shown at, the first after its frame
end, and the game's wait ends a lead before the vblank a period on: the
worst recent tail (wait end to frame end) plus 3 ms. The frame end waits
for the GPU (`glFinish`) before its swap, as the compositor shows a picture
only once the GPU is done with it, so the tail includes the GPU's time.
A frame end that comes early or late never moves the next frame, so the
phase can't drift. Without the thread, the clock falls back to scheduling
each frame one period after the last was due. Before this, a late phase
after a load could persist with `interpolate` off: A1 ran at 38.5 ms
(25.9 fps) after the level load in one build and at 33.33 ms in another.

Measured on the test Switch, handheld, CPU boost on, frames 1800 to 3600 as shown
(`GDL_FRAME_STATS=1` prints a "frames shown" line when paced this way):

| Scene | `interpolate` | Mean | Worst | Over 34 ms | Vblanks with no new picture |
|---|---|---|---|---|---|
| A1 | 0 | 33.33 ms | 33.43 ms | 0 | 0 |
| A1 | 1 | 33.33 ms | 33.45 ms | 0 | 0 |
| D3 | 1 | 33.33 ms | 33.55 ms | 0 | 0 |

The frame-end times in "frame stats" vary more than this (worst 37 to
46 ms) because the tail varies; the pictures still go out on the vblanks.
`interpolate` (about 60 pictures a second) is on by default on the
Switch. With it the GPU is close to full in A1 (GPU wait about 9 ms a
frame), and a burst of late frames was seen once. Every Switch build before
this one wrote `interpolate = 0` into a new `gdl.ini` as its default, so
a file older than version 4 has its `interpolate = 0` turned into 1 once
(docs/pc-settings.md, "Settings file version"). From then on the line is
the player's: Options > Graphics > Frame Rate > 30 fps saves 0, and it
stays.

Anisotropic filtering (`anisotropy`, `GDL_ANISOTROPY`) defaults to 16x on
the Switch and MSAA (`msaa`, `GDL_MSAA`) to off. On the test Switch, handheld, four
bots in A1 with `interpolate` and the 2x HD pack, frames 1200 to 3000:

| `anisotropy` | `msaa` | Pictures a second | Render thread a frame | Missed vblanks |
|---|---|---|---|---|
| 1 | 0 | 60.0 | 26.0 ms | about 0 |
| 2, 4 or 8 | 0 | 60.0 | 26.1-26.2 ms | about 0 |
| 16 | 0 | 60.0 | 26.3 ms | about 0 |
| 16 | 2 | 59.7-60.0 | 32.0 ms | about 7 |
| 16 | 4 | 44.1 | 41.8 ms | most |

Docked play (a larger picture) wasn't measured. A `gdl.ini` written by an
older build keeps its `anisotropy = 1`; Options > Graphics > Anisotropic
Filter changes it (after a restart).

Caps (docs/pc-settings.md, "Caps per device"): Resolution up to 3x
(1920x1440 at 4:3, more than enough handheld and docked) and MSAA up to
2x, since 4x drops it to 44 pictures a second (above). A `gdl.ini` with
`msaa = 4` or 8 is lowered to 2 and written back at start.

## Movies (gdl.nro)

`gdl.nro` plays the game's movies with the port's player and a static LGPL
FFmpeg built with devkitA64 (docs/movies.md, THIRD_PARTY.md); it adds
about 1.5 MB to the NRO. `movies = 0` in `[video]` (or `GDL_MOVIES=0` in
`env.txt`) skips them.

Hardware check, 2026-11-26, the test Switch handheld (`GDL_START_SCREEN=0` in
`env.txt` so the run goes straight into the game):

| Movie | Pictures shown | Decode + convert a picture | A/V drift at most |
| --- | --- | --- | --- |
| MIDWAY (boot) | 190 of 190, none dropped | 0.40 + 0.79 ms | 29.6 ms |
| opening (boot) | 1323 of 1323, none dropped | 0.54 + 0.79 ms | 22.7 ms |
| TITLE2 | 303 of 303, none dropped | 0.75 + 0.79 ms | 22.8 ms |
| movieA1 (`GDL_MOVIE_AS`) | 122 of 122, none dropped | 0.67 + 0.79 ms | 14.4 ms |

- A picture costs about 1.2 to 1.5 ms of the 33 ms it has (FFmpeg's NEON
  code for the decoder, plain C for the conversion).
- The screenshot 30 s in shows `opening` 4:3, pillarboxed, the right way
  up. The sound drove the clock (the drift above is the play cursor
  against the platform clock); whether it sounds right is still for a
  person to hear.
- A pad script (`GDL_PAD_SCRIPT=sdmc:/switch/gdl/pad.txt`) pressing A at
  frame 150 ended `movieA1` 2.41 s in, on that frame.
- Not checked yet: docked output, HOME during a movie, and a real Joy-Con
  press (sys-botbase input doesn't reach the game).

## The smoke test

`gdl_smoke` runs the whole platform layer with no game code and no game
files:

- **Video:** clears through the D3D8 layer to blue, green, red (one second
  each) and draws an RGB triangle. At frame 0 it reads the back buffer
  back and checks the clear colour and the triangle's centre.
- **Pads:** one square per port along the bottom: grey with no pad, yellow
  with one, white while A is held. The left stick moves it. Connections,
  removals and each press of A, B, X or Y (by Xbox name) are logged.
- **Audio:** a quiet 440 Hz tone, one second on the left, one on the
  right, through DirectSound. At frame 60 it checks the buffer is
  playing and its cursor moved.
- **Host:** a strip at the top right. The square is the mode (cyan
  handheld, magenta docked, grey on the PC), the white bar beside it the
  screen width (two thirds at 1280, full at 1920), and one dot below per
  resume. It logs `gdl_smoke: screen <mode> <w>x<h>` at start and on every
  change, and after a suspend or resume
  `gdl_smoke: lifecycle: N suspends, N resumes, N wakes; clock step N us`,
  where the step is the clock's advance over that frame: one frame
  (about 16667 us), not the time away.
- **Rumble:** ZL and ZR (the Xbox triggers) drive the left and right
  motors through `XInputSetState`, logged when a motor starts or stops
  (`gdl_smoke: rumble: port 0 left 65535 right 0`) and shown as two orange
  bars under the strip.
- **Crash:** holding - and clicking both sticks in for one second, or
  `GDL_SMOKE_CRASH=<frame>` in `env.txt`, writes to address 8 after
  logging `gdl_smoke: crash test (...)`.
- **Exit:** + and - together, closing the applet, or `GDL_FRAMES`.

It prints `gdl_smoke: PASS` or `gdl_smoke: FAIL (reason)` once, at frame 60.
On the PC it is the `platform_smoke` and `platform_smoke_no_gl` ctests.

## Hardware checks: screen, HOME and sleep, rumble, crashes

These need the console, and most need a person (the guide's section 1.4:
docking and waking from sleep can't be scripted). Do them in the guide's
"hands-on" sitting, with the dock, a detached Joy-Con pair and a Pro
Controller at hand. For S3 and S4, start `gdl_smoke.nro` from hbmenu
(title takeover) rather than nxlink and read `sdmc:/switch/gdl/gdl.log`
after: the console's Wi-Fi drops in sleep and nxlink loses the log. The
other rows work over nxlink as above. Leave auto-sleep at Never and only
put the console to sleep for S4.

The first sitting was on 2026-11-16, handheld only (no dock), driven from
the PC with nxlink, sys-ftpd and sys-botbase from a launcher opened by
title takeover. sys-botbase presses come from a virtual controller that
takes player 1, so SDL's first pad reads it and the Joy-Con in the
console together; rumble for that pad goes to both.

| # | Check | Steps | Pass when | Result |
| --- | --- | --- | --- | --- |
| S1 | Screen at start | Start handheld | `gdl: applet: handheld, focus 1` and `gdl_smoke: screen handheld 1280x720`; cyan square, bar two thirds long | Pass 2026-11-16: both lines; screenshot shows the cyan square and the two-thirds bar |
| S2 | Dock and undock (person) | Dock, wait 5 s, undock | Docking logs `gdl: docked, screen 1920x1080` then `gdl_smoke: screen docked 1920x1080`; the TV shows the full picture, magenta square, full bar; undocking logs both lines back at 1280x720; the tone and the colour cycle carry on | Skipped: no dock |
| S3 | HOME and back (scriptable) | HOME, wait 10 s, back to the game | Either `gdl: suspend (focus lost)...` and `gdl: resume after ~10000 ms` (focus hooks) or `gdl: frozen ~10000 ms with no applet message` (title takeover); then `gdl_smoke: lifecycle: 1 suspends, 1 resumes, 0 wakes; clock step` near 16667 us; one dot appears and the tone comes back | Pass 2026-11-16 after a fix: under title takeover no hook fired on HOME or on return (only `hook 0, focus 1` at start) and the frames simply stopped, so the first run missed it. With the freeze check: `frozen 10343 ms`, clock step 16722 us. Tone by ear not checked |
| S4 | Sleep and wake (person) | Power button, wait at least 10 s, wake, back to the game | The log has `gdl: woke from sleep` and a suspend and resume pair, `wakes 1`, a clock step near one frame; picture and tone come back; no crash report | Skipped 2026-11-16: needs hands on the console; not done in this sitting |
| S5 | Rumble in the console | Joy-Con attached; hold ZL, then ZR, then both, release | Both Joy-Cons buzz low on ZL and high on ZR; `rumble: port 0 left 65535 right 0` and so on; release logs `left 0 right 0` and stops both; the bars follow | Partial 2026-11-16 (felt by the owner): ZL a low buzz and ZR a high buzz, both pass. Both held is a known issue: it felt like a long low buzz, then a short high burst in the 0.1 s after sys-botbase let go of ZL before ZR. The log shows both values sent together (`left 65535 right 65535`, one `hidSendVibrationValues` per actuator), to npad 0x0 (sys-botbase's pad) and 0x20 (the Joy-Con in the console), 2 actuators each. The first run reached only the virtual pad and nothing was felt; rumble for SDL's first pad now goes to both. Follow-up: find a band mix (amplitudes, or frequencies further apart) where both read as both |
| S6 | Rumble detached and Pro | Repeat S5 with the pair in the grip, then with a Pro Controller | Both sides of each buzz, as in S5 | Skipped 2026-11-16: needs the Joy-Con detached by hand |
| S7 | Rumble held over HOME | Hold ZL, press HOME, wait, come back still holding ZL | Buzzing stops on HOME and starts again on return | Pause pass, resume unverified 2026-11-16: the buzz stopped on HOME (felt, and `frozen 5443 ms` in the log). It did not come back, but neither did the input: sys-botbase's virtual pad reads as released after HOME and a new press never reached the app, so the return half needs a real pad held by a person |
| S8 | Crash report from the pad | Hold -, click both sticks in for a second | `gdl_smoke: crash test (pad combo)`, then `gdl: crash: data abort or other exception, pc +0x...; report sdmc:/switch/gdl/crash-...txt` and Atmosphère's error dialog (close with A). The file has the reason, `far 0000000000000008`, registers and a backtrace: `addr2line -f -e build/switch/src/platform/smoke/gdl_smoke.elf` turns #0 into `crash_now` (or `crash_combo` or `host_frame`, if GCC inlined it) and the frames after into its callers, down to `main`. Its build id equals `aarch64-none-elf-readelf -n gdl_smoke.elf`. `exit-state.txt` is missing and a new file is in `sdmc:/atmosphere/crash_reports/` | Pass 2026-11-16 (sys-botbase holding -, LSTICK, RSTICK): report written, addr2line gives `crash_now`, `crash_combo`, `host_frame`, `main`; the frame after `main` is libnx's start-up, where the backtrace now stops |
| S9 | Crash report unattended | `GDL_SMOKE_CRASH=120` in `env.txt`, start | As S8 with `(GDL_SMOKE_CRASH)`, two seconds in. Take the line out of `env.txt` after | Pass 2026-11-16: `crash-20261116-034349.txt` on the SD card, `far 0000000000000008`, build id equal to the ELF's, addr2line gives `crash_now` inlined into `host_frame` and `main`; `exit-state.txt` missing, a new Atmosphère report, its dialog closed with A |

If S8 writes no file: a debugger attached to the process takes the
exception instead (libnx's `__nx_exception_ignoredebug` is left at 0),
and an `appletSetFocusHandlingMode` failure is logged as
`gdl: applet: focus handling mode not set` (applet mode, from the Album).

## Testing on the console

The PC builds and sends; no emulator is used (none runs headless). A
sitting follows the guide's sections 2 and 5:

```sh
nxlink -a <SWITCH_IP> -p gdl/gdl_smoke.nro -s build/switch/src/platform/smoke/gdl_smoke.nro
```

from a launcher opened by title takeover (hold R while starting a game),
with a timeout around it (the guide's section 2.1). The folder
`sdmc:/switch/gdl/` must exist first; an FTP upload with
`--ftp-create-dirs` makes it (sys-ftpd stalled on a plain `MKD`). The
first sitting was on 2026-11-16, handheld, build
2a21876, driven from the PC over sys-ftpd and sys-botbase 2.5.

| # | Check | Pass when | Result |
| --- | --- | --- | --- |
| 1 | `gdl_smoke.nro` starts and logs over nxlink | `gdl: Switch start, applet type 0` and a `gdl: GL ...` line naming a 3.3 or later core context from Mesa | Pass 2026-11-16: `applet type 0`, `GL 4.3 (Core Profile) Mesa 20.1.0-rc3 (NV120)` |
| 2 | First pixel | `gdl_smoke: video: background 0000C0` and `gdl_smoke: PASS`; screen cycles blue, green, red with the triangle | Pass 2026-11-16: `background 0000C0`, `triangle centre 545655` (same as the PC); screenshots show blue then green at 1280x720 |
| 3 | Pads | `gdl_smoke: pad: port 0 connected` with Joy-Con attached. Pressing bottom, right, left, top logs `port 0 A`, `B`, `X`, `Y` in that order; the square turns white on the bottom button and moves with the left stick | Pass 2026-11-16: sys-botbase B, A, Y, X logged `A`, `B`, `X`, `Y`. Ports 1 to 3 also reported connected with one controller; fixed since, check 9 |
| 4 | Audio | `gdl_smoke: audio: status 5`; the tone alternates left and right (by ear) | Pass 2026-11-16: `status 5`, cursor moving; by ear the tone moves from speaker to speaker |
| 5 | Exit | + and - quit back to the launcher, `exit-state.txt` reads `clean` | Pass 2026-11-16: 3,082 frames, back to the launcher, `exit-state.txt` `clean`, no new crash report |
| 6 | Log without nxlink | Started from hbmenu, `sdmc:/switch/gdl/gdl.log` has the same lines | Pass 2026-11-16: started by hand from the launcher, `gdl.log` has `log to sdmc:/switch/gdl/gdl.log` and the same lines through `PASS`, `exit-state.txt` `clean`, no new crash report |
| 7 | Applet mode warning | Started from the Album, the log says `applet mode (small heap)` | Not run (needs a launch from the Album) |
| 8 | Docked | Same picture at 1920x1080 after docking (needs a person; S2 has the log lines) | Not run (no dock at hand) |
| 9 | Only real pads | With only the handheld Joy-Con, the log shows `port 0 connected` and no other port, and the exit line `pads seen 0x1`; a second controller paired later logs `port 1 connected` | Pass 2026-11-16 (7553092): only `port 0 connected`, `pads seen 0x1`, clean exit. Pairing a second controller later not tried yet |

Stubbed or not done yet:

- In-game button prompts still show the Xbox letters (see "Face buttons").
- Rumble with both motors at once feels like the low band only (S5).
- Sleep and wake (S4), docking (S2) and rumble on detached Joy-Con or a
  Pro Controller (S6) are not yet checked on a console; S7's return half
  needs a person.
- No touch screen, motion or system keyboard; touch and motion stay
  stubbed.
- GL through Mesa is the first renderer; deko3d or Vulkan would come later
  and only if Mesa is too slow.
