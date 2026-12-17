# The launcher

`gdl-launcher.exe` is a small window for players: change the settings in
`gdl.ini` without editing the file, check that the game files and the
build are there, and start the game. It is one SDL2 program in C
(`launcher/`), with everything on screen drawn in code: no game art, no
images, and its three fonts built in.

## Running it

The Win32 build puts it at the top of the build folder, next to `boot/`:
`build\ci-Win32\gdl-launcher.exe` after `python tools\ci.py`, or
`build\w32\gdl-launcher.exe`. Double-click it.

- **Play** starts `gdl.exe` next to the launcher (a release install), else
  `gdlboot.exe` the way `play.bat` does: windowed, real clock, the game
  files from `GDL_DISC_DIR` or `GDL_DISC_IMAGE`, else `disc\` or `gdl.iso`
  next to the launcher (as the Switch keeps them in `sdmc:/switch/gdl/`),
  else `assets\disc` in a checkout. gdl.exe looks in the same places next
  to itself when started on its own. The game's
  output goes to `last-run.log` next to `gdl.ini` (the run before's becomes
  `previous-run.log`), and the launcher closes. **Report a problem**, under
  the cards, sends a problem report when the game won't start
  (docs/report.md). Beside it, **Export saves**, **Import saves**,
  **Restore a backup** and **Open saves folder** move the saves between
  devices as a `.lus` file (docs/cross-save.md).
  If the game files or the build are missing, it says what to do instead.
- **Graphics** edits the `[video]` and `[audio]` settings: display (window
  or fullscreen), window size, picture shape (4:3 or widescreen), vsync,
  frame rate (60 fps, a frame drawn between each two of the game's, or the
  original 30), internal resolution (shown as real pixels for the screen, up to that
  screen's cap: docs/pc-settings.md, "Caps per device"), filter and
  volume. Changes are saved as they are made; the game reads them at its next start. "FOR THIS PC" marks the
  choice that suits the screen and graphics card, and "Use the settings for
  this PC" applies all of them. The first run does that once, by itself.
- **Controls** edits player 1's keys (click a key, then press the new one;
  Escape cancels) and every controller's buttons, in Xbox positions.
- **HD textures** upscales every texture on the player's disc 4x and packs
  them for the game, and makes the Switch's 2x pack with how to put it on
  the SD card. Each texture goes through the model the port picked for it
  (`launcher/hd-textures-choices.txt`, built in). `gdl-launcher --dev`
  adds the model and **Review textures**, which compares every model's
  result per texture and folder and edits those picks ([hd-textures.md](hd-textures.md)).
- Build, Game data and Mods are marked "(soon)".

The window has its own title bar: drag it by the empty top strip,
double-click to maximise, resize from any edge. Enter plays from Home;
Escape closes a list or a message, then goes back to Home.

## One settings table

The launcher compiles the game's own `src/platform/sdl/config.c` and
edits `gdl.ini` through it (`gdl_setting_at`, `gdl_setting_save`), so it
can never offer a setting the game doesn't read, and both find the file
the same way. A save writes `gdl.ini.tmp` and renames it over `gdl.ini`.
The launcher only adds friendly labels and choices for each setting
(`rows` and `c_pad` in `launcher/launcher_gui.c`); a setting the table
doesn't know is left out.

## Invite links

A release launcher is the handler for `legacy-unbound://join/CODE` links
(docs/online.md, "Invite links"): started with one, it starts the game
straight into that room with no window, or shows why it couldn't (no game
files, say). On a Mac the link arrives while the window opens and does the
same. It registers itself when its window opens (Windows: per-user
registry; Linux: a hidden .desktop file and `xdg-mime`; macOS: the app's
Info.plist), only if another launcher or none has the links.

## Without a window

```
gdl-launcher --cli paths                 the launcher, root, game files, gdlboot.exe, gdl.ini
gdl-launcher --cli hw                    the screen, graphics card and what vsync gives there
gdl-launcher --cli links [on|off]        which launcher opens invite links; make it this one, or none
gdl-launcher --cli invite <link>         the room an invite link names (starts nothing)
gdl-launcher --cli get video.vsync       a setting, by section.key or GDL_ name
gdl-launcher --cli set video.vsync 1
gdl-launcher --cli play                  starts the game and waits; its exit code
gdl-launcher --cli screenshot <state|all> <png|dir> [scale] [seconds]
gdl-launcher --cli texpack fetch | scan | build <pc|switch> [model] [pack] | info [pack]
gdl-launcher --cli texpack review <folder> <png> [scale] [texture]
gdl-launcher --cli version               this build's version and release feed
gdl-launcher --cli update check | apply  a newer release, and installing it ([updater.md](updater.md))
```

`screenshot` draws a page into memory and writes a PNG, with no SDL video,
for a fixed typical PC with default settings. The states are `home`,
`home-modal`, `home-update`, `home-update-notify`, `home-update-notes`,
`home-update-notes-notify`, `home-updating`, `graphics`, `graphics-open`, `controls`,
`controls-capture`, `controls-pad`, `controls-pad-open`, `hd`,
`hd-fetching` (Make HD textures getting the upscaler first),
`hd-building` and `review`; `seconds`
picks the time of day (one day is 48 s: 10 is night, 21 dawn, 30 midday).
The `launcher_screenshots` test renders them all. `GDL_LAUNCHER_DISPLAY_FONT=<file.ttf>`
draws the titles in another font, for comparing candidates.

## Inside

| File | What |
| --- | --- |
| `launcher.c` | `main`: the window, or `--cli` |
| `launcher_core.c` | finding the game, its files and the build; hardware; starting the game. No UI |
| `launcher_gui.c` | the window: one state, redrawn each frame, with a hit list for input |
| `lc_update.c` | updates: the check at start, downloading and checking a release's PC files, swapping them in ([updater.md](updater.md)) |
| `ui_draw.c` | the rasterizer: paths, anti-aliased fills by signed-area accumulation, gradients, shapes |
| `ui_font.c` | text over stb_truetype, with a glyph cache |
| `ui_icon.c` | the app icon: a firelit stone gate on a night tile, at any size; `--cli icon launcher/app.ico` remakes `app.ico` (built in through `app.rc`) after a change |
| `texpack_review.c` | the HD textures review: which folder each texture belongs to, each model's preview of a folder, and the choices file |
| `texpack_build.c` | the HD texture pack: the disc's textures (`src/texpack/`) through the upscaler into BC7, and fetching the upscaler ([hd-textures.md](hd-textures.md)) |
| `ui_scene.c` | the scene over every page: a walled town taken by monsters (zombies and skeletons on the walls, an orc on the gatehouse, a demon on a tower, their banners over the gate, roofs burning) and four adventurers on the road coming to clear it out; bats and ghosts at night. Generic monsters, original silhouettes, under a 48-second day |
| `fonts/` | Lato Regular and Bold, New Rocker, each with its SIL OFL text |
| `third_party/` | stb_truetype and stb_image_write (public domain or MIT) |

`tools/scripts/embed_files.py` turns the fonts into C arrays at build time.
The layout is a fixed 960 x 600 space, scaled and letterboxed into the
window. The window redraws at about 15 fps when idle, 60 while the scene
resizes between pages, and not at all while minimised.

The art is original and code-drawn: nothing from the game's discs, box or
logo. If the real game art is wanted later, it should be loaded at run time
from the player's own disc, like the game itself.

## Next

- A Build page that runs the build (`tools/ci.py` or CMake) with progress.
- A Game data page that finds a disc image and runs the extract step.
- The same icon on gdlboot.exe and the game's window (gdlboot.exe is linked by `gen_boot`, so its resources need their own step).
