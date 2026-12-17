# State hash: do two builds play the same game?

Step 1 of the multiplayer spike (input lockstep needs every machine to
compute the same game from the same pads). The game builds (`gdl.exe`
from `-DGDL_GAME_C=ON`, and `gdl.nro`) can log a hash of the game's state
every second; the same pad script on two builds should give the same
lines. The first line that differs says which part of the state went
first, and a dump of that frame names the field.

## Turn it on

| Variable | Meaning |
| --- | --- |
| `GDL_STATEHASH=<file>` | On: one line every `GDL_STATEHASH_EVERY` frames to the file. |
| `GDL_STATEHASH_EVERY=N` | Frames between lines; 30 (about a second at the game's rate). 1 narrows a divergence to its frame. |
| `GDL_STATEHASH_DUMP=A[:B]` | Also writes every hashed field's value at the sampled frames A to B to `<file>.dump`. |
| `GDL_STATEHASH_PSYS=1` | Adds ` psN=` to each line: the particle systems (N live) by their plain fields and the particle clock. The draw runs them, not the game, so `all=` and netplay's desync check leave them out; rollback's check compares them (docs/rollback.md). |

On the PC they are environment variables. On the Switch they go in
`env.txt` or, better for a test, after the NRO on nxlink's command line
(`nxlink -s gdl.nro GDL_STATEHASH=sdmc:/switch/gdl/statehash.txt`):
`GDL_NAME=value` arguments win over `env.txt`.

A line looks like

```
2160 all=FD2D3ECE6FF086B4 seed=2FF836F5 p=8CDFCFE8,E6B35360,E6B35360,E6B35360 e25=4A3E466D i487=BC6EE3DC
```

the frame, the hash of everything, the game's `rand` seed
(`sRandomSeed`), each player, the enemies (and how many) and the items
(and how many).

## What is hashed

`src/game/statehash.c` reads the decomp's structs by field name, so the
same code runs on every build:

- `sRandomSeed`.
- Each of the four players: type, states, action, the world matrix, the
  animation's sequence and frame, angles, position, attributes, power,
  pushes and knockback, damage and attack state, health, keys, potions,
  experience, gold.
- The enemies (`NumEnemies` of the 25 slots): type, state, action, world
  matrix, animation, health, timers, position, angles, destination,
  speeds, AI modes and counters.
- The items (`NumItems`): world matrix, animation frame, active state,
  action, health and the scalar words of the per-type data.

Only values are hashed, floats by their bits. Pointers and padding are
left out, so a 64-bit build at other addresses hashes the same. For items
that means the per-type data words that hold a pointer on the Xbox, and on
64-bit builds the transporter's and rotator's real pointer, which lands in
the last data word (`shared/item.h`).

## Check two runs

```powershell
python tools/scripts/gen_lockstep_pad.py        # tools/scripts/lockstep_pad.txt
```

That script is `replay_pad.txt`'s route through the menus (a new game, a
one-letter name, the first character) and then about 9,000 frames of
seeded walking, attacks and magic. With `GDL_START_WAVE=0x100` the game
skips the Tower and the walking happens in A1. pc64, from a scratch folder
with an empty user folder:

```powershell
$env:GDL_HEADLESS = "1"; $env:SDL_AUDIODRIVER = "dummy"; $env:GDL_FIXED_CLOCK = "1"
$env:GDL_DISC_DIR = "<main checkout>\assets\disc"; $env:GDL_USER_DIR = "$PWD\user"
$env:GDL_PAD_SCRIPT = "<worktree>\tools\scripts\lockstep_pad.txt"; $env:GDL_STUBS = "continue"
$env:GDL_START_WAVE = "0x100"; $env:GDL_STATEHASH = "statehash.txt"; $env:GDL_FRAMES = "11300"
<worktree>\build\pc64\RelWithDebInfo\gdl.exe | Out-Host
python <worktree>\tools\scripts\statehash_diff.py statehash.txt <other run>\statehash.txt
```

The Switch takes the same settings as nxlink arguments, with
`GDL_FIXED_CLOCK=1` (it isn't headless), the pad script copied to
`sdmc:/switch/gdl/`, and a new `GDL_USER_DIR` for each run so the
player's saves are neither read nor written.

`statehash_diff.py` prints `MATCH`, or the first differing frame and its
parts; with `--dump` and two dumps of that frame it lists the fields.

## Real rules

Every other CI game run sets `GDL_NO_DAMAGE=1`, so the state hashes agree
even when the rules are wrong: a game where the enemies crowd the player
and never attack passed them all. `GDL_GAMECHECK=<file>`
(`src/game/gamecheck.c`, off unless set) writes the rules as counts read
from the game's state after every frame, a line every 30 frames and at
each death and game over:

```
frame 2400 mode 0x4010 hp 500.0,500.0,500.0,500.0 attacks 0 hits 0 struck 12 damage 0 pickups 0 deaths 0 over 0
```

`attacks` counts enemies starting an attack (action 0xc or 0x10, or
`attack_index` set to a player), `hits` their landed blows (`attack_count`),
`struck` frames an enemy's health fell, `damage` frames a playing player's
health fell, `pickups` frames one's gold, keys, potions, crystals or health rose,
`deaths` a playing player's health reaching 0, `back` a player who died
put back in play, and `over` game over (`game_mode` 0x4014). The counts
only grow.

`tools/scripts/gamecheck.py --exe <gdl> --disc <disc>` runs these games
into A1 with damage on and checks them; ci.py's state step runs it first
(`gamecheck_check`, about 6 s on the Mac), and it runs as well against
pc64's `gdl.exe`. `--no-damage` is the check's own check, which ci.py runs
after: idle and fight with `GDL_NO_DAMAGE=1` must fail on player 1's
damage (the enemies still swing and land; only the damage is off), so a
check that stopped seeing damage fails CI too:

- **idle** (`gamecheck_idle_pad.txt`, 2,400 frames): player 1 stands
  among the grunts at the start of A1 (A1 starts at frame 800; they hit
  from about 930). Enemies attack and hit, player 1's health falls,
  player 1 dies (about frame 1380) and the game puts them back in play
  with no input (about 1825: a lone player continues; idling never
  reaches game over, so the check doesn't ask for it).
- **fight** (`gamecheck_fight_pad.txt`, 2,400 frames): from frame 830
  player 1 turns, steps and swings among them. The player's blows land,
  and enemies attack, hit and hurt player 1.
- **pickup** (`gamecheck_pickup_pad.txt`, 2,400 frames): the stick held
  up from frame 2200; player 1 walks past the grunts and along the wall
  to the green gem (item 407 at 8.3, -30.7), taken by frame 2340. The
  pickups count and player 1's crystals (`save.stuff[].crystals`, the
  report's `gems`) go up.

- **save** (after the pickup run, 60 frames): the pickup run has the
  game write player 1 to save slot 3 at frame 2390 with its own
  `PlayerWriteSaveFile` (`GDL_GAMECHECK_SAVE=2390:3`), and gamecheck.py
  writes a save in v0.9.5's format to slot 5 (the SHA-1 of the 0x2A74-byte
  `P_SAVE`, then the record; `SaveMeta.xbx` in UTF-16). The game started
  again with the same user folder reads both with its own
  `XBOX_LoadGauntletPlayer` (`GDL_GAMECHECK_LOAD=3,5`): the name, class,
  level total, experience, gold found and crystals must be the ones
  written, so a change that breaks reading old saves fails. The layout
  was checked against a save v0.9.5 itself wrote (2026-12-16): the same
  bytes where it matters, and that save read back the same in this build.

`GDL_GAMECHECK_ITEMS=<frame>` adds, at that frame, every powerup in the
level to the report: its index, subtype (GrabPowerup's: 1 gold, 2 keys, 3
food, 4 potions, 15 gems), value, active flags, position and name, to plan
a route to one. Food heals only a hurt player, so at full health it's no
use for a pickup run.

## The same fight everywhere

The bug fixed in #348 (calls with no prototype on compilers other than
MSVC) made enemies never hit the player on the Mac, Linux, Android and the
Switch while the PC's MSVC build was right: the platforms played a
different game, which breaks online play between them without a word.
`tools/scripts/fighthash.py` plays gamecheck.py's fighting route into A1
with damage on, 1,500 frames, a state hash every frame, and prints the
SHA-256 of the hash lines (`fight-hash <digest>`); it fails when the
enemies never hit (a fight that isn't one). Nothing is committed: the
hashes are output of the player's disc, so each machine keeps its file.

- ci.py's state step (the Mac's clang build) and pc64 step (the PC's
  MSVC build) run it (`fight_check`, about 2 s) and write the digest to
  `build/fight-hash.txt`. Two machines' digests must be the same; when they
  aren't, compare `build/ci-state/fighthash/statehash.txt` (the Mac) with
  `build/ci-pc64/fighthash/statehash.txt` (the PC).
- ci.py's android step plays the same fight on the emulator and compares
  it frame by frame with the Mac's file (`--against`;
  `statehash_diff.py` names the first frame and part that differ).

## Results

| Date | Runs | Result |
| --- | --- | --- |
| 2026-11-21 | pc64 against pc64, 11,300 frames | MATCH at all 376 lines. |
| 2026-11-21 | pc64 at 4:3 against the default aspect | MATCH: the view's shape doesn't reach the game state. |

| 2026-11-21 | pc64 with every libm call the game makes (sin, cos, tan, atan, atan2, acos, log, exp) 1 ulp up, then 1 ulp down | Up: MATCH. Down: only signed zeros differ (`sin(0)` nudged below zero rounds to `-0.0f`), from frame 810 in some items' angles and for a while in player 1's facing. |

| 2026-11-21 | pc64 against the Switch (gdl.nro, hardware), 11,300 frames | RNG seed, all four players and all enemies MATCH at every line. Items differ from frame 810: a dump of that frame showed only `worldmat[3][3]` of 236 items, 0 on pc64 and 0x00000055 on the Switch, stack garbage from NewItem (below). |
| 2026-11-21 | pc64 against the Switch with the NewItem fix, 11,300 frames | MATCH at all 376 lines: seed, players, enemies and items. |
| 2026-11-21 | pc64 with `char` unsigned (`/J`, as on the Switch's aarch64) | MATCH with signed `char`: no game value reached depends on it in this run. A later LAN soak found one that does (`struct item`'s `opener`, docs/netplay.md); the Switch build takes `-fsigned-char` since. |

NewItem (`items.16.c`) builds the item's matrix in a stack local and never
sets `tmat[3][3]`, so SetItem copies whatever the stack held. The original
does the same. `src/game/patches.txt` sets 0.0f in the copy (what the PC
builds had), and pc64's hashes are unchanged by it.

The libm test is the worst case of two C libraries disagreeing: every one
of about 6.5 million calls was off by an ulp, where real libraries differ
on a small share of inputs. The game stores its results as floats, so the
double's last bit reached a float only twice in the whole run. Signed zero
still matters to a lockstep game (`atan2(-0.0f, x)` is -pi, not pi), so
the hash keeps it, but no gameplay value moved.

The first pc64 runs differed in the items from frame 810: the
transporters' `dest` pointer, which a 64-bit build keeps in the last data
word, was being hashed. It is left out now.
