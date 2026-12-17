# PC settings: window, video, audio and controls

What a player can change on the PC build, and how. Headless runs
(`GDL_HEADLESS=1`) never show a window, whatever is set here.

## Playing

The easiest way is the launcher, `gdl-launcher.exe` in the build folder
(docs/launcher.md): its Graphics and Controls pages change every setting
below without editing the file, and Play starts the game as `play.bat`
does.

Double-click `play.bat` at the top of the checkout. It sets `GDL_DISC_DIR`
to `assets\disc` next to itself (the game files extracted from your own
disc, docs/boot.md), starts `build\w32\boot\gdlboot.exe` (or
`build\ci-Win32\...`, which `tools/ci.py` builds) in a window, and runs
until you close it. If the game files or the exe are missing it says how
to make them and waits for a key. Set `GDL_DISC_DIR` or `GDL_EXE` before
running it to use others. The console behind the game shows its log.

A windowed `gdlboot.exe` with no `GDL_FRAMES` runs until the window is
closed; headless runs still stop after one frame unless `GDL_FRAMES` says
otherwise, so tests are unchanged.

## The settings file

Settings live in `gdl.ini` in the user folder, next to the saves: on
Windows `%APPDATA%\gdl-port\gdl\gdl.ini`, on the Mac
`~/Library/Application Support/gdl-port/gdl/gdl.ini` (SDL's pref path), or
`GDL_USER_DIR/gdl.ini` when that is set. `GDL_CONFIG=<file>` names another.
In portable mode (`portable.txt` in the game's folder, or on a Mac beside
the app; include/gdl_portable.h) the user folder is `user-data/` beside it,
for the settings, saves, HD pack and run files alike. `GDL_USER_DIR` wins
over it and headless runs never use it. The launcher's Graphics page
switches it (`gdl-launcher --cli portable on|off` from a script), copying
the folder in use when the new one has no `gdl.ini` yet.

- The first windowed run writes it with every setting at its default and a
  comment on each. A later build that knows more settings adds them and
  keeps the player's values (comments the player wrote are not kept).
- Each setting also has an environment variable, which wins over the
  file, so scripts and tests can change one thing for one run.
- `[section]` headers and `key = value` lines; a line starting with `#` or `;`
  is a comment; section and key names ignore case; unknown ones are skipped.
- Headless runs don't read or write it unless `GDL_CONFIG` names one, so
  tests and reference frames never depend on the player's choices.

```ini
[settings]
version = 2

[video]
fullscreen = 0
width = 0
height = 0
scale = 0
filter = linear
anisotropy = 16
msaa = 4
aspect = auto
vsync = 0
interpolate = 1

[audio]
volume = 100
```

The tables below give each setting by its environment name.

## In the game: Options > Graphics

The game built from the decomp's C (`gdl.nro` on the Switch, `gdl.exe`
on 64-bit Windows, docs/pc64.md) has a Graphics page in its own Options
menus: the title screen's Options, the Tower's Settings and the one in a
level each get a Graphics entry after their last. It looks like the Audio
page: one line per setting with its value, left and right (or A) to
change the highlighted one, B to go back. Each change is saved to `gdl.ini`
as it is made, so a game closed on the page (Android's Recents) keeps it.
The game's own options (music and effects volume, stereo, screen position,
difficulty, compass, multiplayer) are saved as they change too, to its
`GameOptions.opt` (src/game/prefs_save.c): the original wrote that file
only when a character's save was made. In a LAN or online game they are
the session's and stay unsaved. The Win32 boot path (`gdlboot.exe`) runs the original x86 menus
and has no such page; the launcher's Graphics page covers it.

| Line | Setting | Choices | Takes effect |
| --- | --- | --- | --- |
| Frame Rate | `interpolate` | 60 fps, 30 fps | after a restart |
| Resolution | `scale` | Auto, 1x, 2x, 3x, 4x, 6x, 8x, shown as real pixels (`1920x1440`; Auto as its lines, `Auto (1440p)`), up to this screen's cap (below) | at once |
| Widescreen | `aspect` | On (`auto`: more view at the sides, nothing distorted), Off (`4:3`) | at once |
| Fullscreen | `fullscreen` | On, Off (not on the Switch or Android) | at once |
| Vsync | `vsync` | On, Off (not on the Switch) | at once |
| Anti Aliasing | `msaa` | Off, 2x, 4x, 8x, up to this device's cap (below) | at once (the back buffer is made again) |
| Anisotropy | `anisotropy` | Off, 2x, 4x, 8x, 16x | at once (each texture as it is next drawn) |
| Screen Filter | `filter` | Smooth (`linear`), Sharp (`nearest`) | at once |
| HD Textures | `hd_textures` | On (`auto`), Off: the launcher's pack ([hd-textures.md](hd-textures.md)); `No pack`, which doesn't step, when there is none to use (on Android, `Import pack`, which opens the file picker) | after a restart |

- Resolution shows the back buffer's real size rather than its scale: the
  width it is drawn at (640, wider with Widescreen on: 852 at 16:9) and
  480 lines, times the scale. Auto shows the size it draws now. The
  launcher's Resolution list does the same for the screen it opens on
  (`Fit the screen (2556x1440)`, `1704x960`), as wide as its Picture shape.
  `gdl.ini` keeps the scale number.
- While a restart-only line is highlighted, a line under the list says it
  applies when the game restarts. A restart-only change made this run
  still shows when the page opens again.
- A value the file has that the page doesn't offer (`aspect = 16:9` or
  `stretch`, which stay file-only) shows
  as it is, with `/` for `:` since the game's font has no colon (nor `-`
  or `+`); stepping moves to the page's own choices.
- An environment variable still wins at the next start over what the page
  saved, and the log says so.
- Headless runs save only to a file `GDL_CONFIG` names, as always.
- The page is port code (src/game/gfx_menu.c over
  src/platform/sdl/video_options.c), reached through small patches to the
  game's DoOptions in src/game/patches.txt; the decomp is unchanged.
  `GDL_CONFIG=<file>` with a pad script shows it headless: from the title,
  START, DOWN, A (Options), UP, A.

## Window and fullscreen

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_WIDTH`, `GDL_HEIGHT` | the largest multiple of 640x480 that fits the desktop (640x480 headless) | the window's size at start |
| `GDL_FULLSCREEN` | 0 | 1: start in desktop fullscreen |

- The window can be resized freely (down to 320x240). The game image keeps
  the Xbox's 4:3 and is letterboxed or pillarboxed in black, centred
  (`gdl_d3d_present`).
- **Alt+Enter** or **F11** switches between the window and desktop
  fullscreen (borderless, at the desktop's own resolution, so no mode
  change). The window comes back at its earlier size. The mouse pointer is
  hidden in fullscreen. Neither key reaches the game: Alt+Enter doesn't
  press Start.
- Alt+Tab away from fullscreen leaves the game in place rather than
  minimising it.

Headless, `GDL_FULLSCREEN=1` resizes the hidden window to the desktop
instead, so tests can check the fullscreen image without showing anything.

## Internal resolution

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_SCALE` | 0 in a window (fit), 1 headless, 3 on a Mac, 1 on Android | the game draws at N x 640x480 (up to the device's cap, below) |
| `GDL_FILTER` | linear | `nearest` (or `sharp`): present without smoothing |

The game still thinks it draws 640x480: the D3D back buffer is a
framebuffer object N times larger, and viewports, scissor rectangles and
clears are scaled to it (src/platform/gl/gl_d3d.c). Pre-transformed (RHW)
vertices go through the viewport too, so the HUD and menus land where they
do at 1x, only sharper. With `GDL_SCALE=0` the scale follows the window:
the smallest whole N whose image is at least as tall as the window shows
it (1440p fullscreen draws 3x, 1080p draws 3x and scales down). A change
takes effect from the next frame.

Headless runs default to 1, so `GDL_SHOT` frames and replay checks are
unchanged. `GDL_SHOT` saves the back buffer at the internal resolution.

### Caps per device

Drawing more than twice the screen's lines only throws pixels away, so
each device is offered the choices that fit it (`gdl_config_apply_caps`
in src/platform/sdl/config.c):

| Device | Highest Resolution | Highest MSAA |
| --- | --- | --- |
| PC, Mac or Linux, 1080p screen | 4x (2560x1920 at 4:3) | 8x |
| 1440p screen | 6x | 8x |
| 2160p (4K) screen | 8x | 8x |
| Steam Deck (800 lines) | 3x | 8x |
| Switch, handheld (720) or docked (1080) | 3x | 2x |
| Android handheld or phone | 3x at 720 lines, 4x at 1080, more on a taller screen | 4x |
| Android on a 4K TV (USB-C or HDMI out) | 8x | 4x |

- Resolution: the largest of 1, 2, 3, 4, 6 and 8 whose 480 x N lines are
  at most twice the screen's height in real pixels (a Retina Mac's, not its
  points; the window's own drawable height when that is larger), never
  below what Auto picks there, and never above what the GPU can make a
  framebuffer for at 4:3 (`GL_MAX_TEXTURE_SIZE` and
  `GL_MAX_RENDERBUFFER_SIZE`; a wider picture is checked again as it is
  drawn). The Switch stops at 3x. Android always offers at least 3x
  (`gdl_scale_platform_floor`), so a 720p handheld keeps the
  choices it had, and goes as high as the screen it shows on.
- MSAA: 2x on the Switch, 4x on Android, 8x elsewhere, and never more than
  the GPU's `GL_MAX_SAMPLES`. Anisotropy has no cap (16x everywhere).
- Options > Graphics and the launcher don't offer choices above the caps;
  stepping skips them. The game takes the cap again whenever the window
  changes size or screen (an Android handheld plugged into a TV, a window
  moved to another monitor; `gdl_config_screen_changed`, with a log line)
  and as the page opens: the scale goes back up to what the file or the
  page asked for, at most the new cap. The launcher uses the first
  display, where the game opens.
- A `gdl.ini` value above a cap (from a bigger screen, or an older build)
  is lowered as the game starts, with a log line (`gdl: graphics: scale 8
  is more than this screen needs; using 4`), and written back, so the
  launcher and the page show what runs. On Android a scale over only the
  screen's cap is lowered for that run and stays in the file, since the
  same device may be on a TV next time (`gdl_config_scale_run_only`); one
  over what its GPU can draw is written back there too. One from the
  environment (`GDL_SCALE`, `GDL_MSAA`) is lowered for that run only.
  Headless runs keep what they ask for.

## Texture filtering and anti-aliasing

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_ANISOTROPY` | 16 in a window and on the Switch, 1 headless and on Android | anisotropic filtering: 1 (off), 2, 4, 8 or 16 |
| `GDL_MSAA` | 4 in a window, 0 headless, on the Switch and on Android | multisample anti-aliasing: 0 (off), 2, 4 or 8 samples (2 on the Switch, 4 on Android; "Caps per device") |

Both are extras the Xbox never had; the defaults are what most PC GPUs
run at no visible cost. Both are clamped to what the GPU offers, and the
log says what was used (`gdl: anisotropic filtering 16x`, `gdl: MSAA
4x`). Both apply when the game starts, and Options > Graphics changes
them as it runs: a new MSAA makes the back buffer (and the in-between
frame's) again at the next present, on the render thread where there is
one; a new anisotropy reaches each texture as it is next bound, turned
down as well as up.

- **Anisotropy** keeps floors and walls seen at a slant sharp instead of
  blurring them. It applies to every texture the game samples smoothly;
  textures it samples point by point (some HUD art) stay as they are.
- **MSAA** smooths the stair-steps along polygon edges. The game draws
  into a multisampled back buffer at the internal resolution, which is
  resolved into a plain one before it is shown or read back (`GDL_SHOT`),
  so it works together with `GDL_SCALE` (which is supersampling: the most
  expensive and the sharpest). A GPU that can't make the multisampled
  buffer gets MSAA off and a log line saying so. With `GDL_INTERPOLATE` the
  in-between frames are multisampled the same way, so edges don't flicker
  between smooth and stepped at 60 fps.

Headless runs keep both off unless the environment sets them, so
reference frames are unchanged. On the Switch anisotropy starts at 16x
and MSAA off: on the test Switch (handheld, four bots in A1, 60 fps, the 2x HD
pack) 16x costs about 0.3 ms of render time a frame (26.0 to 26.3 of the
33.3 ms) and missed no vblank, while MSAA 2x took it to 32 ms, with no
room left, and 4x dropped it to 44 fps. On a Steam Deck (1280x800, the
4x pack) the PC's 16x and 4x MSAA hold 60 with the GPU 15% busy (10%
with both off; 19% at 8x MSAA). A `gdl.ini` that already has a value
keeps it; `env.txt` or `gdl.ini` can change either.

### HD textures

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_HD_TEXTURES` | `auto` | `auto`: the pack the launcher built (`hd-textures.gtp` next to `gdl.ini`; on the Switch also in the app's folder); `off`; or a pack's path |
| `GDL_HD_STYLE` | `classic` | the launcher's next HD texture build: `classic` or `detailed` (more surface detail on heroes, monsters and items). The game doesn't read it |

The launcher's HD textures page builds the pack from the player's own disc
([hd-textures.md](hd-textures.md)). Headless runs load none unless the
variable names one.

### Movies

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_MOVIES` | `1` | `1` plays the game's movies (64-bit builds: gdl.exe from pc64, gdl.nro), `0` skips them, or a comma-separated list of names plays only those |

Headless runs skip them unless the variable is set; LAN games always do
([movies.md](movies.md)).

## Audio

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_VOLUME` | 100 | master volume, 0-100, applied to the final mix |

## Controls

`[keyboard]` binds player 1's keys and `[controller]` every pad's buttons,
one line per Xbox control. Each takes up to four names, comma-separated;
an empty value unbinds the control. The environment names are
`GDL_KEY_<CONTROL>` and `GDL_BUTTON_<CONTROL>` (`GDL_KEY_START=Space`).

| Control | Keyboard default | Controller default |
| --- | --- | --- |
| `a`, `b`, `x`, `y` | Z, X, C, V | a, b, x, y |
| `black`, `white` | S, A | rightshoulder, leftshoulder |
| `lt`, `rt` | Q, E | lefttrigger, righttrigger |
| `start`, `back` | Return; Backspace, Escape | start, back |
| `ls`, `rs` (stick clicks) | 1, 2 | leftstick, rightstick |
| `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right` | T, G, F, H | dpup, dpdown, dpleft, dpright |
| `left_up`, `left_down`, `left_left`, `left_right` | arrows | (the left stick) |
| `right_up`, `right_down`, `right_left`, `right_right` | I, K, J, L | (the right stick) |

`[controller] glyphs` (`GDL_GLYPHS`) picks the controller the game
shows: `xbox` (the default on the PC), `switch` (the Switch build's
default): the Switch button in each face button's place in the prompts
(B, A, Y, X), a Pro Controller on Options > Controls > Control Style, and
PLUS for START in the text (docs/switch.md), or `auto` (Android's
default): `switch` when the controller in hand at start has
Nintendo-style letters (a Switch Pro Controller, an 8BitDo pad, the
handhelds in docs/android.md "Controllers"), else `xbox`; on the Switch,
`switch`. The game's Options > Controls > Buttons page changes it (its
Pictures line, below).

- Key names are SDL's (`SDL_GetScancodeFromName`): letters and digits,
  `Return`, `Space`, `Tab`, `Left Shift`, `Right Ctrl`, `Keypad 8`, `F1`,
  and so on. They name key positions, so the defaults stay put on other
  keyboard layouts.
- Controller names are SDL's game controller names, by Xbox position: `a`
  is the bottom face button on any pad. Buttons: `a b x y back guide start
  leftstick rightstick leftshoulder rightshoulder dpup dpdown dpleft
  dpright`; axes: `lefttrigger righttrigger` (also `leftx` and the other
  stick axes, which count their positive half). A trigger bound to a button
  reads fully pressed; a button bound to a trigger reads the trigger.
- The sticks always drive the sticks. On the keyboard each stick direction
  is a full tilt, and opposite directions held together cancel.
- A name SDL doesn't know is reported once on stderr, and that control is
  left unbound rather than the run stopping.
- Alt+Enter never presses whatever Return is bound to (it switches
  fullscreen), and F11 is taken for that too.
- Pad scripts (`GDL_PAD_SCRIPT`, docs/xapi.md) bypass every binding,
  unless `GDL_PAD_SCRIPT_RAW=1`: then a script line is the pad's own
  buttons (in Xbox positions) and goes through the player's bindings, as a
  real pad does (for testing the Buttons page headless).

### In the game: Options > Controls > Buttons

The game's Controls menu (title screen, Tower and in a level) has a
Buttons entry after Auto Attack, on `gdl.exe` (pc64) and `gdl.nro`
(`src/game/buttons_menu.c` over `src/platform/xdk/xapi/bindings.c`). It
is the player's own: whoever opened the menu changes their buttons, so up
to four players each have theirs.

- One line per control: the game's button, named as the prompts show it
  (`[controller] glyphs`: the Xbox's names, or the Switch's by position,
  so the bottom button is B), then the pad button that gives it now and,
  for player 1 on a PC, the keys. Player 1's list also has the eight stick
  directions, which only the keyboard binds. The list scrolls a line at a
  time past either end; Pictures and Reset are last.
- Pictures: the `[controller] glyphs` choice, for every player. A steps
  it Auto, Xbox, Switch; it is saved to gdl.ini at once, and the button
  pictures and the names on this page change at once (PLUS for START in
  the game's text follows as the game next loads its text). It works in a
  LAN game too: it only changes what this console shows.
- A on a line, then let go: the next button pressed (or key, for player 1
  on a PC) takes that control. The control that had that button gets the
  line's old one, so no control is ever left without a button. Nothing
  pressed for 5 seconds leaves it unchanged. While it waits, that
  player's pad reads as nothing pressed, so the menu never sees the press.
- Reset puts the player back on the shared `[controller]` buttons (and
  player 1 on the default keys).
- Each button set, and Reset, is saved to gdl.ini at once: `[controller] player1` ... `player4` hold a
  player's own buttons as `control=buttons` pairs (`a=b; b=a; x=x; ...`),
  and empty means the shared `a` ... `dpad_right` above, which the
  launcher's Controls page sets for every pad. Keys go to `[keyboard]`.
  On the Switch gdl.ini is on the SD card (`sdmc:/switch/gdl/user/gdl.ini`).
- The button prompts follow: the game's A, B, X and Y pictures show the
  button that now gives that control, for the player whose options menu
  is up, else player 1 (`src/platform/xdk/gfx/button_glyphs.c`). The
  Control Style picture and PLUS/START in the game's text stay as they are.
- Bindings apply where a pad is read, before LAN play sends it, so every
  console plays the same presses. During a LAN game the page only shows
  the buttons; a console uses the bindings of the player it is.

### Testing controllers headless

`GDL_VPAD=<script>` (src/platform/sdl/vpad.c) plugs in SDL's own virtual
game controllers (`SDL_JoystickAttachVirtualEx`, an Xbox pad or a Switch
Pro Controller's ids) and holds keys, by frame, so a headless run takes
the path a person's controller does: the hot-plug events, the ports in the
order pads arrive (the first joins the keyboard on port 0), the player's
bindings, and the keyboard state player 1 reads. Their rumble is logged
(`gdl: vpad: pad N rumble <low> <high>`). Lines: `<frame> plug <n>
[xbox|switch]`, `unplug <n>`, `pad <n> <SDL names>|NONE` (axes as
`leftx=-32767`), `key <SDL key names>|NONE` (`Left_Shift` for "Left
Shift").

`tools/scripts/vpad_check.py --exe <gdl> --disc <disc>` runs
four_players_pad.txt both ways and wants the same state hashes: four
virtual pads; a and x swapped in `[controller]` with x pressed for a;
player 1 on the keyboard with `a = Space`; a pad unplugged and plugged in
again mid-level (back on its port); and, with `GDL_BOT` fighting, the
game's rumble reaching the virtual pads and stopping (39321/0 for 21
frames, the first hit). ci.py's mac step runs it when the disc is there.
Virtual pads take SDL's mapping for their buttons, so what a real Switch
pad's labels do (`SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS`) still needs
a real pad.

## Aspect ratio and widescreen

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_ASPECT` | `auto` in a window, 4:3 headless | `auto`: as wide as the window (fullscreen: the screen), up to 32:9, never narrower than 4:3; `4:3`: the original; `16:9`, `16:10`, `21:9` or any `W:H`: Hor+ at that shape; `stretch`: 4:3 filling the window, distorted |

The game draws its 3D scene and its 2D screens alike as untransformed
vertices through D3D's projection matrix (one vertex format, 0x242, with
`SetPerspectiveMode` switching the projection), so widescreen fits in the
D3D layer without touching game code:

- The back buffer is drawn wider: 480 x the aspect, rounded down to a
  multiple of 4 (852 at 16:9), times the internal scale. With `auto` it
  follows the window: a 4:3 window draws 4:3, fullscreen on a 16:9 screen
  draws 16:9, and resizing the window changes it from the next frame.
- Every viewport, scissor and clear is stretched over that width, and clip
  x is multiplied by 640 / 852 (`gdl_glb_x_squeeze`). The two cancel, so
  nothing is distorted and the 3D view shows more to the left and right
  with the same vertical view (Hor+).
- 2D screens (legal, title, splash, map, menus, the HUD) are drawn the same
  way, so they stay 4:3 and centred, with the level visible at the sides
  where there is one. The middle 640 columns of a 16:9 frame match the 4:3
  frame.
- One exception: a solid 2D quad (no texture, or one of 16x16 or less)
  that spans the whole 4:3 width is stretched over the whole wide width.
  That is how the game draws the black bars above and below the wizard's
  speech and its hint menu; squeezed, they left the level showing at their
  ends.

### What the game counts as on screen

The game also decides from its own 4:3 view what is on screen, and that
matters to play, so the boot host widens those tests too (`wide.c`):

- `_MBWorldSphereClip` tests a sphere against the view's side planes, which
  `_pbProjCalc` stores every frame as the sine and cosine of the half angle
  at camera +0x60 and +0x64. `_do_enemies` stores the result per enemy;
  `enemy_ai_control` idles an enemy that is out of its range and not on
  screen, several `move_logic` routines wake one when it comes on screen,
  and the renderer skips objects that aren't. Without the change, enemies
  in the side strips stood idle (or weren't drawn) as if off screen. After
  each `_pbProjCalc` the side planes are now widened to atan(w tan a), w
  being 852 / 640 at 16:9, so what you see is what the game treats as on
  screen.
- `_MBWindowProject` gives the screen position the camera keeps players
  inside (`_screen_limitation`, `someone_will_be_off_screen`, `_do_camera`,
  `DiffRate`, `_get_screen_pos`). Its x is pulled towards the centre by the
  same factor, so with several players the screen edge they are held at,
  and the camera framing, use the whole wide picture instead of an
  invisible wall at the 4:3 edge.

The calls into those two functions (4 and 10 sites) are redirected to
wrappers; at 4:3 the wrappers change nothing, and `GDL_WIDE_VIEW=0` leaves
the calls alone, for comparisons. The sites and the arithmetic are in
`include/gdl_wide.h`, shared with the 64-bit C builds (pc64 and the Switch), whose generated copies of
`pbProjCalc` and the ten callers call into `src/game/game_wide.c`
(`src/game/patches.txt`; only with `GDL_WIDE_VIEW=1` and never in LAN
sessions, see below); the planes are
worked out with sqrt and division only (sin = y / r, cos = x / r), not
libm's atan2, sin and cos, so every host widens them to the same bits. The visible-enemy count also gates a
voice line in `_PlayerMotion` (15 or more on screen), which can now count
enemies in the side strips.

Is it an advantage? You see more of the level at the sides (items,
generators and enemies a little earlier), as any Hor+ widescreen does.
Everything you can see behaves as it does on a 4:3 screen, so enemies
there wake and attack rather than standing idle; that makes widescreen a
little busier, not easier.

#### The C builds (pc64 and the Switch): the game's tests stay 4:3

Widening the game's tests changes play: enemies in the side strips wake,
generators there spawn, and the camera frames several players wider, so
a 16:9 game drifts from a 4:3 one within seconds (the state hash differs
from frame 800 in A1). The C builds now leave those tests at 4:3 at every
aspect, alone as well as in LAN sessions, and draw the wide picture beside
them (`src/game/wide_hold.c`; `GDL_WIDE_VIEW=1` brings back the widened
tests, for comparisons). The game plays exactly as on a 4:3 screen, and
the state hash at 16:9 and 21:9 matches 4:3 frame for frame.

- `pbTreeTraverse` culls models against the wide picture's side planes
  instead of the game's (`MBDrawObjectTest`, through
  `gdl_wide_draw_visible`), so walls, items and enemies in the side
  strips are drawn rather than popping in at the 4:3 edge. The draw cull
  only decides what is drawn; nothing the game reads comes from it (its
  one write, the `view_flag` bits, is never read).
- An enemy outside the 4:3 view that the game keeps waiting there would
  be out of sight on a 4:3 screen, so it isn't drawn: one whose AI is
  idle (out of its sight range and not on the game's screen), or a barrel
  carrier that hasn't noticed anyone yet. It fades in over about eight
  frames once the game wakes it or it reaches the 4:3 view, and fades out
  if it goes back to waiting. The fade sets the alpha of its nodes for the
  draw and puts it back afterwards.
- Particle systems (torches, fires, sparkles) keep the game's 4:3 test:
  it also decides whether a system emits, and emitting draws on the
  game's random numbers. Particles in the side strips can still appear at
  the 4:3 edge.
- With several players, the camera holds them inside the 4:3 frame as the
  original does, so a player can't walk into the side strips.
- `GDL_WIDE_DRAW=0` culls with the game's planes and turns the fade off,
  as builds before it did, for comparisons.

### Overlays

Checked headless at 16:9 in A1 (pad script, `GDL_WARP=A1`): the in-game
menu (START) and the "Please reconnect the controller" message are
parchment panels over the level, not full-screen dims, so the level shows
at the sides as it does at 4:3. Level changes go through the world map, a
4:3 picture with black sides, and fade there. Death and game over weren't
reached; if they dim the whole screen, the dim covers only the middle.

Other limits: pre-transformed (XYZRHW) vertices would be stretched (the
game sets no such vertex format), and a viewport smaller than the screen
and off-centre keeps its size but moves outward with the stretch.

### Settings file version

`gdl.ini` has a `[settings] version`. Version 1 files (before this
setting) wrote every default out, so their `aspect = 4:3` was the old
default rather than a choice: reading one turns it into `auto` and
rewrites the file as version 2. In a version 2 file `4:3` stays 4:3.
Version 3 made `auto` the default `[net] delay`, so an older file's
`delay = 2` becomes `auto`. Version 4 made 1 the Switch's default
`interpolate`: on the Switch an older file's `interpolate = 0` (written
out as the old default) becomes 1. A PC file's 0 was always a choice and
stays. Version 6 made 1 the Mac's default `vsync`: on a Mac an older
file's `vsync = 0` becomes 1. Version 7 made 3 the Mac's default `scale`:
on a Mac an older file's `scale = 0` becomes 3 (docs/macos.md). Version 8
made `auto` Android's default `[controller] glyphs`: on Android an older
file's `glyphs = xbox` becomes `auto`. Each change happens once, as the file is rewritten at the new
version; after that the file keeps what it says.

`stretch` keeps 4:3 rendering and fills the window instead of pillarboxing.
Headless runs default to 4:3 and give the same frames as before.
`play.bat` doesn't set `GDL_ASPECT`, so `gdl.ini` decides.

## Frame pacing

The game keeps its own rate, whatever the display: `MBEndFrame` (through
`pbPulseTime`) waits until 34 ticks of `GetTickCount` have passed since
the last frame, so it runs at 29.4 fps and counts two 60 Hz fields a
frame. By default vsync is off (on a Mac and the Switch, on), so a 60,
120 or 144 Hz monitor changes nothing; the cost is tearing. Plain vsync
would end a frame only at a vblank after its 34 ms: 50 ms at 60 Hz, 41.7 ms (five vblanks) at 120 Hz,
34.7 ms at 144 Hz, so two of those three would slow the game.

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_VSYNC` | 0; 1 on the Switch, the Mac and Android | 1: frames end at a vblank, with no tearing, when the display's refresh suits the game |

With `vsync = 1` a frame lasts the whole number of vblanks closest to
34 ms, if that is within 3% of it: two at 60 Hz (30 fps), three at 90 Hz,
four at 120 Hz, five at 144 Hz (28.8 fps), eight at 240 Hz. At 75, 100 or
165 Hz no count is close enough, so vsync stays off and the log says so;
otherwise it logs `gdl: vsync on: 60 Hz, every 2 vblanks (30.00 fps)`.
The refresh rate is read once, at start.

The game still counts exactly 34 ticks a frame, so it sees the same two
fields and the moving platforms behave as before; only the wall-clock rate
moves, by up to 3%. `GetTickCount` is shaped to the display
(`gdl_vsync_game_us`): within a frame it runs a little fast, so the
game's 34-tick wait ends 3 ms before the vblank it is due at, then holds
at 34 while the swap waits for that vblank. A frame that misses its
vblank still counts 34 (the picture shows one frame twice); one that runs
a whole period late, such as a level load, sees real time from there, as
without vsync. If the driver doesn't wait at the swap the frames come
every 31 ms or so instead, with tearing. The busy wait is as short as the
work allows: it ends 3 ms early, and the swap waits without spinning.

Measured headless on the PC with the real clock (`GDL_FIXED_CLOCK=0`),
1,800 attract-mode frames, normal priority, the PC otherwise about 85%
busy: mean 34.6 ms (28.9 fps), median 34.0 ms, 99% under 37.5 ms. The
mean includes level loads, which take longer frames.

- A windowed run keeps normal process priority; only headless runs drop
  to below normal, to share the PC with builds. At below normal a busy
  machine could hold the game thread past its frame.
- The game's wait for its 34 ticks (MBEndFrame) sleeps through most of
  the frame on a PC, Mac or Linux (`GDL_FRAME_SLEEP`, default 1 there;
  never on the Switch or Android). The game tells the tick count the
  count it waits for (src/game/patches.txt), and the tick count sleeps
  until a margin before it, on a high-resolution waitable timer on
  Windows and nanosleep elsewhere; the game's own loop spins the margin.
  The margin follows the host: the worst a sleep woke late lately plus
  0.3 ms (at most 4 ms, 10 ms on a Mac), so a machine whose sleeps run
  late spins more instead of ending frames late. With 60 fps on, a sleep also ends for
  the held picture half way. `GDL_FRAME_SLEEP=0` spins the whole wait
  as the game did, which kept most of a core (0.8-0.9) busy.
  `GDL_FRAME_STATS=1` prints a "frame wait" line: the process's CPU use
  in cores, the time slept a frame and the margin now.

  Measured on the PC (64-bit build, headless, real clock, four bots in
  A1, 60 fps on, 1,800 frames, the PC otherwise about a quarter busy),
  without and with the sleep: CPU 103% of a core against 19-23%; 29.4
  fps and 58.8 pictures a second both ways; worst frame after the first
  600 frames 35.3 ms against 36.5 ms, worst gap between pictures 18.9
  against 19.9 ms. Slept 28-29 ms a frame in 2.7 sleeps, margin 0.7-0.9
  ms. With 60 fps off: CPU 9%, slept 31.5 ms a frame. An earlier try
  (11-16) that slept the early part and spun the last 2.5 ms fell to
  26-27 fps on a PC about 85% busy; it ran at normal priority with a
  fixed margin. The same A/B with the PC loaded to 84%: 29.4 fps both
  ways; with the sleep one frame of 600 took 65 ms (two gaps between
  pictures over 25 ms), spinning the worst was 43.5 ms. Headless runs drop
  to below normal priority, so a window at normal priority fares better.

  On the Mac (Apple Silicon, same run, headless 1,800 frames and
  windowed 1,500): a headless nanosleep wakes 4-7 ms late (macOS
  coalesces the timers of an app not in front), so at a 4 ms cap the
  frames ran 37.3 ms (26.8 fps); at 10 ms, 29.4 fps, CPU 23% of a core
  (spinning: 29.4 fps, 103%). Windowed the margin stays at 2.3 ms: 0
  vblanks missed in 600, worst picture 35.3 ms, CPU 32-35% (spinning:
  105-107%). A time-constraint thread policy woke on time headless (18-21%)
  but under a full CPU load missed 60-300 vblanks in 600 windowed, so the
  wider margin it is.
- `GDL_FRAME_STATS=1` prints the wall time between frames at the stop:
  mean, fps, median, 99th percentile, min and max, in 0.5 ms steps.
- `GDL_DRAW_STATS=1` prints, every 300 frames, where a frame's drawing
  goes: the draw window (the frame's first draw to the end of its
  present), the time in the D3D layer's draw and clear calls, the time in
  the GL backend (draws, clears, viewports, flushes and the present, each
  counted once; the GL submits within it), the swap and GPU waits, texture
  uploads, and texture and palette locks and resources freed. The present
  can block on the window's next buffer: with vsync on that wait shows in
  the backend's time, not as a wait (docs/render-thread.md).
- `GDL_RENDER_THREAD=1` does all the GL work, interpolation included, on a
  thread of its own, so the game's thread only runs the game and its own
  draw code (docs/render-thread.md). Off by default on the PC, on by
  default on the Switch (`render_thread` under `[switch]` in gdl.ini), the
  Mac and Android (under `[video]`).
  With it and interpolation, a helper thread blends the in-between
  picture's vertices and finishes recording its draws
  (`GDL_INTERP_HELPER=0` turns it off, `=2` records on the render thread), and
  `GDL_RT_STATS=1` reports where the render thread's time goes. `GDL_PROFILE=1` (the
  64-bit Windows build) prints a sampling profile of the game's thread at
  the stop.

### About 60 fps: frames in between (`GDL_INTERPOLATE`)

| Variable | Default | Meaning |
| --- | --- | --- |
| `GDL_INTERPOLATE` | 1 in a window and on the Switch, 0 headless | 1: a picture blended between each two of the game's, so the screen shows about 59 a second; 0: the game's own 29.4 |

The game itself still runs exactly as before: 34 ms frames, the same
logic, physics, animation and timing, and the same pictures (a headless
run with it on saves the same game frames, byte for byte). Only the
screen gets more:

- Every draw of a frame is recorded on its way to GL
  (`src/platform/xdk/gfx/d3d_interp.c`). At the frame's end the last two
  frames make one in between: the newer frame drawn again with each vertex
  half way between where it was and where it is. The game moves every
  vertex itself (its world and view transforms stay identity), so this
  covers the camera, characters, enemies and effects alike.
- The two frames' draws are paired in order, as a diff would. Where the
  game draws several alike pieces (the same state, texture and size, such
  as the tiles of the K5 slime boss's skirt), each takes the nearest of
  them in the frame before, so one piece coming or going doesn't blend
  the rest onto their neighbours. The game
  re-strips its characters every frame from the triangles that face the
  camera, so their vertices are paired one by one by texture coordinates
  within each mesh instead. Draws left over then pair by their geometry
  alone (layout, vertex count, first texture's contents), nearest first:
  the game sorts some draws differently from frame to frame and gives the
  ground under a moving light a second texture stage in one frame and not
  the next, which used to leave half of a busy frame unpaired and skip
  its in-between picture every other frame (judder in scripted scenes and
  big fights; G3: 134 skips in 4,100 frames before, 7 after, all real
  screen changes). Textures and palettes count by contents, not by
  object. Anything new, or that moved a fifth of the screen or more (a
  camera cut), shows the newer frame; a frame that mostly doesn't pair (a
  new screen) gets no frame in between, and `GDL_INTERP_DEBUG=1` names
  each one (`interp cut`).
- The in-between frame is shown at once and the game's own frame is held
  back, to be shown 17 of the game's 34 ticks later, from its wait for the
  next frame (`gdl_platform_mid_frame`, called from `GetTickCount`). So
  the screen shows N-1, N-1/2, N, ... 17 ms apart, half a frame (17 ms)
  later than without it.
  In LAN and online play the frame's hold for the other consoles shows it
  instead, 17 ms of real time after the frame end (docs/netplay.md).
  `GDL_FRAME_STATS=1` also prints the pictures sent to the window: their
  rate and the longest gap between two.
- With `vsync = 1` the swap interval is halved (one vblank at 60 Hz), so
  each picture gets its own vblank: 60 fps exactly, the game at 30.
- The cost is a second draw of every frame on the GPU, plus about 0.5 ms
  of CPU a frame on the PC for recording and pairing (1,800 frames
  headless: 0.4 ms recording, 0.15 ms pairing, 0.9 ms drawing the frame
  in between).

`GDL_SHOT_WINDOW=N` with it on saves `window-N.ppm`, the frame between
N-1 and N as shown, and `window-N-game.ppm`, the game's frame N. For
checking: `GDL_INTERP_DEBUG=1` prints each frame's draw and pairing
counts and a cost report at exit (3 also leaves out what wasn't
blended), and `GDL_INTERP_T=t` draws the frame in between t of the way
(1 gives the newer frame's own picture).

## Updates

`[update] check` (`GDL_UPDATE_CHECK`, default 1) lets a release build look
for a newer release at start and offer it with its notes (nothing is
installed until the player chooses Update); `[update] url`
(`GDL_UPDATE_URL`) replaces the release feed; `[update] restart` (`GDL_UPDATE_RESTART`,
Switch only, default 0) starts the new gdl.nro at once instead of quitting
to the Homebrew Menu. Dev builds never look. [updater.md](updater.md) has
the rest.

## Problem reports

`[report] url` (`GDL_REPORT_URL`) is where **Report a problem** sends:
empty for the project's report service, `off` to never send (the report
is only saved in the settings folder), or another service's `https://` URL.
Nothing is sent unless the player confirms it. `GDL_REPORT_PROMPT=0` turns
off the question after a crash. [report.md](report.md) has the rest.

## Checking it headless

`GDL_SHOT_WINDOW=N[,M...]` saves the window as presented on frame N,
letterbox included, as `window-<N>.ppm` in the working directory (boot path
and the skeleton alike). `GDL_SHOT` (docs/boot.md) still saves the game's
own 640x480 back buffer.

```sh
GDL_HEADLESS=1 GDL_FRAMES=1500 GDL_SHOT_WINDOW=1500 GDL_WIDTH=1280 GDL_HEIGHT=720 \
  GDL_DISC_DIR=<disc> build/w32/boot/gdlboot.exe
```
