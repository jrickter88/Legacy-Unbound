# HD textures

The launcher can redraw every texture in the game at 4x with an AI
upscaler and pack them into one file the game loads in place of the
originals. Everything comes from the player's own disc and stays on their
PC: the repository holds the code, never a texture, a pack or an upscaled
image.

## For players

In the launcher, open **HD textures**. The build reads the same game files
the game plays from: `gdl.iso` next to the launcher, or the files extracted
from it in `disc` (the folder when both are there).

1. **Make HD textures** (**Build again** once there is a pack): one click
   for both steps. When the upscaler isn't there yet it downloads it first
   (about 80 MB: Real-ESRGAN's ncnn upscaler and the models, into
   `upscaler/` next to the launcher), then builds. The upscaler runs on any
   graphics card with Vulkan. On Linux and the Steam Deck it is the same
   release's Linux build, fetched with `curl` and unpacked with `unzip`
   (both come with SteamOS); the Deck's own GPU (RADV) runs it. The build
   takes about 8 minutes on a fast graphics card. The pack,
   `hd-textures.gtp`, goes next to `gdl.ini`, where the game finds it; the
   game uses it from its next start, and the launcher ends with "HD
   textures are on" (it turns **In the game** back on if it was off). Both
   steps keep going while the player looks at other pages, and **Stop**
   ends either. **In the game** turns the pack off and on again without
   deleting it; until a pack is built it says "No pack" and is greyed out,
   as Options > Graphics > HD Textures is in the game. Players never fetch the upscaler on its own any more: in
   LU issue #2 a player did that, saw "Upscaler ready" and thought the
   textures were made.
2. **Build for the Switch**: a 2x pack, which fits the Switch's memory. It
   is cut from the PC's pack in a few seconds when there is one, or built
   from the disc otherwise (getting the upscaler first, as above). It lands in `switch-sd/switch/gdl/` in the
   settings folder: copy the `switch` folder inside `switch-sd` to the root
   of the SD card (**Open the folder** shows it), or, with the card in the
   PC, click **Copy to E:**. The game finds
   `sdmc:/switch/gdl/hd-textures.gtp` by itself.
3. **Android**: copy a pack to the device (the Switch's 2x pack is the one
   to use: most Android GPUs have no BC7, so the game decodes the pack's
   textures to 4 bytes a pixel there, and a 4x pack needs a lot of
   memory). In the game, Options > Graphics > HD Textures shows **Import
   pack** while there is none: it opens Android's file picker, and the
   pack picked is checked and copied next to `gdl.ini` in the app's own
   folder. A long press on the app's icon, **Import HD textures**, does the
   same before the game starts, and also replaces a pack already there.
   The game uses the pack from its next start (close the app in Recents
   if it is running). With adb, `adb push hd-textures.gtp
   /sdcard/Android/data/org.legacyunbound.game/files/` works too.

Each texture goes through the upscaler model the port picked for it
(below). Players choose only the **Style** at the top of the page:

- **Classic** (the default): the port's picks as they are.
- **Detailed**: more surface detail on heroes, monsters and items. The
  same picks, except that the textures in `PLAYERS/`, `MONSTERS/`,
  `ITEMS/`, `WEAPONS/` and `POWERUPS/` that the picks send to Real-ESRGAN
  go through PBRify SPAN V4 instead (below).

A pack keeps the style it was built with: the card's line names it
("22068 textures at 4x, 2.7 GB, Classic"). After the style is changed the
card says "Detailed applies after you build again" until **Build again**
makes the pack in the new style. The Switch's pack is cut from the PC's,
so it takes the PC pack's style; its card asks for the PC's pack to be
built again first when that one is in the other style.

On an RTX 5080 the whole disc takes about 8 minutes and makes a 2.7 GB
pack for the PC and a 0.7 GB one for the Switch (the table at the end).
The game's own menus have the same switch: Options > Graphics > HD
Textures, from the next start.

### The setting

| `gdl.ini` | Variable | Default | Meaning |
| --- | --- | --- | --- |
| `[video] hd_textures` | `GDL_HD_TEXTURES` | `auto` | `auto`: `hd-textures.gtp` next to `gdl.ini`, then (on the Switch) in the app's folder, or (on Android) in its external files folder; `off`; or a pack's path |
| `[video] hd_style` | `GDL_HD_STYLE` | `classic` | the style the launcher's next build makes: `classic` or `detailed`. Only the launcher reads it; the game draws whatever pack it finds |

Headless runs have no `gdl.ini`, so they never load a pack unless
`GDL_HD_TEXTURES` names one: reference frames don't change. The log says
which pack loaded: `gdl: hd textures: <path> (22068 textures, 4x)`.

### The port's picks

Which model each texture goes through is decided once, by the port, and
shipped: `launcher/hd-textures-choices.txt`, built into the launcher. It
holds folder paths, texture keys and model names, never pixels: nothing
from the game is in the repository.

```
* ultrasharp-4x                  every texture no other line names
LEVELS/levelA1/ realesrgan-x4plus a folder on the disc (the longest match wins)
STATIC/ original                 the game's own: left out of the pack
0123456789abcdef realesrgan-x4plus one texture, by its key
```

A texture belongs to the first folder of the disc it is found in (the
walk's order), and its own line wins over its folder's, which wins over
`*`. The models are 4x-UltraSharp (`ultrasharp-4x`), Real-ESRGAN
(`realesrgan-x4plus`), Real-ESRGAN anime (`realesrgan-x4plus-anime`) and
AnimeVideo v3 (`realesr-animevideov3`), all in the upscaler download, and
PBRify SPAN V4 (`pbrify-span-4x`), which the launcher carries itself
(`launcher/models/`, built into the launcher) and writes into the
upscaler's `models/` before each build: no extra download, and an
upscaler fetched by an older launcher gets it too.

The picks (2026-11-21), from comparing every model on samples of every
disc group:

| Textures | Model | Why |
| --- | --- | --- |
| Everything not below: characters, monsters, items, weapons, HUD, fonts | Real-ESRGAN | clean edges; UltraSharp turns dithering and font edges into noise |
| `LEVELS/`, `MAPS/` | 4x-UltraSharp | keeps the grain of stone, wood and ground |
| Soft see-through effects, in any folder (6,058 textures) | AnimeVideo v3 | the only one that keeps glows, fire and smoke soft; the others draw hard or dark outlines |
| The three small pixel fonts (the 8x8 prompt font, the small serif font, the HUD digits) | original (left out) | every model rounds 8-pixel letters into smudges ("Accept" read "Aooept"); the originals stay crisp. Added 2026-11-25: a pack built before then still has them |

#### Styles

A style is the picks with a few lines over them, in `tp_styles`
(`launcher/texpack_build.c`), so the styles can't drift apart: the build
reads the shipped picks, then the style's lines, then a player's own file.
A texture's own line still wins over its folder's, so the soft effects and
pixel fonts keep their picks in every style. The pack's header records the
style's index in its `flags` (0, Classic, in every pack made before
styles); `texpack info` prints it.

| Style | Lines over the picks | Why |
| --- | --- | --- |
| Classic | none | the picks above |
| Detailed | `PLAYERS/`, `MONSTERS/`, `ITEMS/`, `WEAPONS/`, `POWERUPS/`: `pbrify-span-4x` | PBRify SPAN V4 was trained on PBR material textures: it draws mail, leather, scales and grain where Real-ESRGAN smooths them. Too busy for levels, where UltraSharp's grain stays |

A third, heavier style (PBRify V4, a DAT model) can go at the end of
`tp_styles` with its own model; the setting, the page's list and the
pack's flags take any number.

`tools/scripts/hd_picks.py` writes the file from these rules and a scan of
the disc (`GDL_SCAN_KEYS=1 gdl-launcher --cli texpack scan`). A texture
counts as a soft effect when at least a quarter of its visible pixels are
part see-through (16 or more) across 12 or more alpha levels. Exceptions
found later go in with the review below.

A player's own `hd-textures-choices.txt` next to `gdl.ini`, if there is
one, overrides the shipped lines it names (for modders; the launcher never
writes it for players).

### Reviewing the picks (developers)

`gdl-launcher --dev` shows the HD textures page's **Upscaler** model (the
`*` line) and **Review textures** in place of **Style** (a dev build still
builds in the saved `hd_style`). In a checkout it edits the shipped file,
`launcher/hd-textures-choices.txt`, directly, so a review is a normal
commit; elsewhere it edits the player's file. The review shows one disc
folder at a time: every texture's result from each model side by side,
at the pack's own pixels (one upscaled pixel per screen pixel, so a
bigger window shows a bigger part), next to the game's own.

- **Folder** picks the folder (by group: LEVELS, PLAYERS, MONSTERS, ...);
  `<` and `>`, or Page Up and Page Down, go to the next one. A folder is
  upscaled with every model the first time it is opened, about half a
  minute for a level on a fast card; the previews stay in
  `hd-textures-work/review/` for next time.
- **Whole folder** sets the model for the folder's textures: the
  default, a model, or the game's own (no HD for them).
- Click a picture, or press 1 to 5, to use it for the texture on show;
  **Use the folder's** takes a texture's own pick back. A dot on a
  thumbnail marks a texture with its own pick. Left and right go through
  the textures; clicking the small picture of the whole texture moves the
  part shown.

Every pick is saved at once.

A texture's key is the one `GDL_TEX_DUMP` puts in its file name (below).
A model is any `models/<name>.param` in the upscaler's folder.

## How it works

### Finding a texture

A texture is found by its **key**: FNV-1a 64 over its width and height
(two little-endian uint32) and its top level as RGBA8, exactly as the
renderer decodes it (`gdl_texpack_key`, `include/gdl_texpack.h`). The
renderer computes it on each upload (`hd_upload` in
`src/platform/gl/gl_d3d.c`) and looks it up in the pack's sorted index;
the launcher computes the same key from the disc. A pack needs no names,
addresses or game data to match.

### Reading the disc

The textures come from the extracted folder or straight from the image
(`src/texpack/texpack_disc.c`): the image through the game's own XDVDFS
reader (`src/platform/xdk/xapi/xiso.c`, `gdl_xiso_list` and
`gdl_xiso_read`). Both walk the folders in the same sorted order, so a
texture's first folder, and its pick, are the same either way: the US
image and its extracted files give the same 22,068 keys in the same
order (2026-12-05).

Each model folder on the disc has `OBJECTS.PS2`, whose model header lists
the textures (`ROMTEX`, `include/shared/mb_model.h` in the decomp), and
`TEXTURES.PS2` with their bits: 4- and 8-bit indexed with a 16- or 32-bit
palette (PS2 CLUT order), 16-bit and 32-bit, and the game's own alpha
ramps. `src/texpack/texpack_disc.c` converts each the way the game does
when it loads a model (`pbLoadTex` and `sXlatTexture`,
`code/mb/pb_texture.cpp`): PS2 alpha (0x80 opaque) to 8 bits, 16-bit ones
through the D3D texture's A1R5G5B5. The US disc has 22,068 distinct
textures in 711 model folders. Every texture the game drew in the Tower
and four levels (876 of them) had a match.

### Building

`launcher/texpack_build.c`, in chunks of 1,024 textures so the disk only
ever holds two chunks' images:

1. Each texture's colours are bled into its see-through pixels, so the
   upscaler never pulls junk into an edge, and it gets a border: wrapped
   for solid textures (most tile), clamped for see-through ones. Alpha goes
   in a second, grey image (its name starts `a-`). All are PNGs in
   `hd-textures-work/prep/<model>/<chunk>/`.
   - Textures up to 64x64 (82% of the disc) share sheets of up to
     1024x1024, laid out in rows tallest first, one set for colour and one
     for alpha. Each gets an 8-pixel border of its own, so no neighbour is
     within the model's reach of its edge. The upscaler spends 10-30 ms on
     every image whatever its size, so 18,000 small images cost minutes;
     about 110 sheets cost seconds.
   - Bigger textures are an image each, with a 4-pixel border.
2. One run of `realesrgan-ncnn-vulkan -s 4 -j 2:4:4` upscales a chunk's
   folder on the GPU (each run takes about 3 s to start, so colour and
   alpha share it). `-j 2:4:4` was 10% faster than the default on level
   chunks and a quarter faster on effects; if a run fails with it, the
   chunk is tried again with the default.
3. Meanwhile, on the cores, the chunk before it is cut out of its sheets
   (or its border cropped off) and its alpha put back. A 2x pack halves
   the result with alpha-weighted 2x2 boxes. The mips, down to 1x1, are
   made the same way, and every level is compressed to BC7 (bc7enc). The
   GPU and the cores no longer wait for each other.

Small textures come out a little different from a build made before
sheets (2026-12-10): the model's guesses at fine grain depend on what
surrounds a texture. They look the same, and the tiniest (16x16 and
smaller) look better: alone, the upscaler drew patterns into them that
aren't there.

The Switch's 2x pack from the PC's 4x pack copies each texture's levels
from the second one down, with no new compression.

### The pack

`hd-textures.gtp`, little-endian: a 32-byte header (`GDLHDTX1`, version,
count, scale, flags (the low byte: the launcher's style), index offset), each texture's levels largest first, then
the index, sorted by key (32 bytes an entry: key, top size, levels,
format, offset, size). The game reads the index at start and each
texture's levels when the game uploads it.

### Drawing

A texture from the pack is uploaded as BC7 with its own mips, or decoded
to RGBA8 on a GPU without BC7 (`bc7decomp`). It is always sampled through
its mips, even where the game's original had none, since it is several
times the size the game drew it at. UVs don't change: the game never
knows.

BC7 goes into immutable storage (`glTexStorage2D`, then each level with
`glCompressedTexSubImage2D`) where the driver has it: on the Switch a
texture made level by level cost about 0.3 ms a level, a quarter less this
way. Such a texture uploaded again (a palette change) gets a new GL name
and goes level by level from then on. `GDL_HD_STORAGE=0`: level by level
always.

With the render thread, a helper thread reads the pack ahead of the
uploads (`GDL_HD_PREFETCH=0` turns it off). The game's uploads reach the
render thread as a queue, each with a copy of the texture's bits; the
helper works down the same queue, decodes each top level, finds its key
in the pack and reads it, on the Switch on the interpolation helper's
core, idle while a level loads. The render thread checks the key itself
and reads as before when the helper's isn't the one it needs. At most
48 MB is read ahead. `GDL_LOAD_STATS=1` logs the split: `hd upload: N read
ahead (ms waiting for them), ms reading here, ms in GL`.

### On a Mac

The same page and button. Its download fetches Real-ESRGAN's macOS
build (Apple Silicon, MoltenVK inside: nothing else to install) into
`upscaler/` in the settings folder; the pack goes next to `gdl.ini`
there. Apple's OpenGL has no BC7, so the game decodes the pack's textures
to RGBA8 as they load (docs/macos.md has the numbers).

## For developers

- `gdl-launcher --cli texpack fetch | scan | build <pc|switch> [--style classic|detailed] [model] [pack] | info [pack]`
  does what the page does, printing progress. The style is `--style`,
  else `GDL_HD_STYLE` or `gdl.ini`'s `hd_style`. `texpack review <folder>
  <png> [scale] [texture]` renders the review of a folder with the real
  files (texture -1: the folder picker), upscaling it first if needed. `GDL_UPSCALER_DIR` points it
  at another upscaler folder, `GDL_HD_CHOICES` at a choices file, and
  `GDL_USER_DIR` at another settings folder (the work folder and the packs
  go there). They read the disc the launcher finds, `GDL_DISC_DIR` or
  `GDL_DISC_IMAGE` as for Play.
- `GDL_TEX_DUMP=<dir>` makes the game write each texture's top level once,
  as `<key>_<w>x<h>_<format>.tga` with its alpha: to check keys, or to
  look at what a level uses. Never commit what it writes.
- `GDL_HD_TEXTURES=<pack>` with `GDL_SHOT` compares a frame with and
  without a pack headless.

## Third-party code

- `src/texpack/third_party/bc7enc.c`, `bc7decomp.cpp` (Richard Geldreich,
  MIT or public domain, `LICENSE-bc7enc.txt`).
- `src/texpack/third_party/stb_image.h` (public domain or MIT).
- The upscaler is downloaded, not shipped: Real-ESRGAN ncnn Vulkan
  (xinntao, BSD-3-Clause) with its models, and 4x-UltraSharp (Kim2091,
  CC BY-NC-SA 4.0) as ncnn files from Upscayl's repository at a fixed
  commit. UltraSharp's licence is non-commercial: fine for this port, and
  credited here.
- `launcher/models/pbrify-span-4x.param`, `.weights`: 4x-PBRify_UpscalerSPANV4
  by Kim2091 (part of PBRify_Remix), CC0 1.0, converted to ncnn with
  `tools/scripts/convert_span_ncnn.py` (`launcher/models/README.md`).

## Measured

US disc, 4x-UltraSharp, on the PC (RTX 5080, 2026-11-21):

| | |
| --- | --- |
| Textures on the disc | 22,068 in 711 model folders (136 megapixels) |
| Reading them | about 1 minute |
| Upscaling and packing, 4x | 12 minutes 14 seconds in all |
| The PC's pack (4x, BC7, mips) | 2.7 GB |
| The Switch's pack (2x), cut from the PC's | 0.7 GB, 1 second |
| Work folder at most | one chunk's images (1,024 textures), a few hundred MB |
| Textures the game drew in the Tower, A1, B1, C1 and E1 | 874, every one found in the pack |

Sheets, one upscaler run a chunk and the GPU and cores working at once
(the shipped picks, the US disc from `assets/disc`, RTX 5080 and 24
threads, `gdl-launcher --cli texpack build pc`, 2026-12-10):

| | Before (e513a7e) | After |
| --- | --- | --- |
| The whole 4x build | 806 s (13 min 26 s) | 483 s (8 min 3 s), twice, the same pack both times |
| Reading the disc and writing the work images | | 41 s |
| Upscaler runs (about 3 s each just to start) | up to 46 | 23 |
| Textures in the pack | 22,065 | 22,065, the same keys |
| Textures up to 64x64 (17,904) | | different from before: PSNR median 38.1 dB, 5th percentile 25 dB (454 sampled); the same look, different fine grain |
| Bigger textures (4,161) | | byte for byte the same |
| The Switch's pack, cut from the PC's | | 0.7 GB, 3 seconds |
| Work folder at most | one chunk | two chunks, a few hundred MB |

The two styles, the same way (`--style`, 2026-12-10, the GPU shared with
other work):

| | Classic | Detailed |
| --- | --- | --- |
| The whole 4x build | 417 s | 380 s |
| Textures in the pack | 22,065 | 22,065, the same keys |
| Against the build before styles (38b10d3) | every texture the same | every texture the same as the PBRify trial's pack |
| Textures through PBRify SPAN V4 | 0 | 9,651 |
| The PC's pack | 2.7 GB | 2.7 GB |
| The Switch's pack, cut from the PC's | | 0.7 GB, 2 seconds, Detailed |

Packs are compared texture by texture: the order the packing threads write
textures in varies from run to run, so two builds of the same picks differ
in their offsets, never in a texture.

Where the 483 s go: 41 s reading, then the upscaler (UltraSharp's level
chunks, mostly textures bigger than 64x64, are about two thirds of it);
BC7 packing runs beside it and only the last chunk's waits. Tried and
dropped: PNG compression level 1 for the work images (no faster), more
upscaler threads than `-j 2:4:4` (no faster).

On the Switch (gdl.nro at c2cd3cf, 2x pack, the A1 route for 3,010
frames, 2026-11-25), with the pack against without it:

| | With | Without |
| --- | --- | --- |
| Textures from the pack | 433, none missing; BC7 on the GPU | |
| The pack's textures on the GPU | 8.8 MB at most | |
| Reading and uploading them | 2.4 s in all, 33 ms at most for one | |
| Seconds per 600 frames in A1 | 28.4, 28.4, 28.3 | 28.4, 28.3, 29.5 |
| Frame 600 (title, menus, the level loading) | 43.9 s | 36.6 s |

Play runs at the same speed. Startup and the level load take longer with
the pack, by up to 7 s on that first run.

Reading ahead and immutable storage (the test Switch, four players into A1, fixed
clock, `GDL_LOAD_STATS=1`, 2026-12-06; two runs each):

| | Before | After |
| --- | --- | --- |
| A1 load (frames 800-805) | 1848, 1977 ms | 1313, 1457 ms |
| The pack's textures, reading and uploading | 1365, 1452 ms | 665, 673 ms |
| Pack reads on the render thread | 560, 657 ms | 20, 18 ms (329 of 333 read ahead; 80, 114 ms waiting) |
| GL calls (2,496 levels) | 804, 794 ms | 644, 654 ms |
