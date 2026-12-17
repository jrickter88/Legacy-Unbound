# Legacy Unbound

**Legacy Unbound** is an unofficial, fan-made port of **Gauntlet Dark Legacy**
for the original Xbox (Midway, 2002). It runs the game natively on **Windows
PC**, on **Linux and the Steam Deck**, on a **Mac** with Apple Silicon, on
a **Nintendo Switch** running homebrew, and on **Android** phones and
handhelds, with widescreen, 60 fps, HD textures,
the game's movies, button remapping, and multiplayer over a LAN or the
internet.

It is code only. No game files come with it: you play with your own copy of
the game.

> **Beta (version 0.9.6).** The game is playable, but expect rough edges,
> and please report what you find (see
> [Reporting a problem](#reporting-a-problem)).

- [What you need](#what-you-need)
- [Getting Legacy Unbound](#getting-legacy-unbound)
- [Play on Windows](#play-on-windows)
- [Play on Linux or a Steam Deck](#play-on-linux-or-a-steam-deck)
- [Play on a Mac](#play-on-a-mac)
- [Play on a Switch](#play-on-a-switch)
- [Play on Android](#play-on-android)
- [Features](#features)
- [Controls](#controls)
- [Settings and saves](#settings-and-saves)
- [Moving saves between devices](#moving-saves-between-devices)
- [Playing together on a LAN](#playing-together-on-a-lan)
- [Playing together online](#playing-together-online)
- [HD textures](#hd-textures)
- [Updates](#updates)
- [Known issues](#known-issues)
- [Troubleshooting and FAQ](#troubleshooting-and-faq)
- [License](#license)

## What you need

- **Your own copy of the original game for the Xbox, US release**, as a
  disc image (`.iso`) you made from your own disc, or the files extracted
  from it. Other releases (European, PlayStation 2, GameCube, arcade) won't
  work: the game checks that its main file, `default.xbe`, is the US Xbox
  one.
- **For the PC:** Windows 10 or 11 (64-bit), and a graphics card with
  OpenGL 3.3 or later. A game controller is optional; the keyboard works
  too. Nothing else needs installing.
- **For Linux and the Steam Deck:** a 64-bit (x86-64) Linux with OpenGL 3.3
  or later; SteamOS on a Steam Deck works as it comes. Nothing else needs
  installing.
- **For a Mac:** a Mac with Apple Silicon (M1 or later) and macOS 13 or
  later. Intel Macs aren't supported. A controller is optional.
- **For the Switch:** a Switch running the **Atmosphère** custom firmware
  with a homebrew launcher (hbmenu or Sphaira), and an SD card with about
  1 GB free for the files extracted from your disc, more for HD textures.
  A whole disc image is about 7.8 GB, too big for a FAT32 card (the usual
  format), so use the extracted files, or an exFAT card for `gdl.iso`.
- **For Android:** a 64-bit (arm64) phone, tablet or handheld (Anbernic,
  Retroid, AYN, Ayaneo and the like) with Android 7 or later and OpenGL ES
  3.2, and about 1 GB free for your game files (2 GB while a folder is
  copied in). A controller, or a handheld's own buttons; there are no
  touch controls.

Windows, Linux (including the Steam Deck), the Mac, the Switch and Android
all have releases.

Legacy Unbound never downloads, shares or uploads your game files. They stay
on your PC, your Mac, your Steam Deck, your SD card and your Android
device.

## Getting Legacy Unbound

Download the latest release from the
[Releases page](https://github.com/trailerparktycoon/Legacy-Unbound/releases).
Each platform is one download:

| Platform | Download |
| --- | --- |
| Windows | `legacy-unbound-windows-x64.zip` |
| Linux and the Steam Deck | `legacy-unbound-linux-x86_64.tar.gz` |
| Mac (Apple Silicon) | `legacy-unbound-macos-arm64.zip` |
| Switch | `legacy-unbound-switch.zip` |
| Android (arm64) | `legacy-unbound-android-arm64.apk` |

The release also holds `gdl.nro` on its own (what the Switch's update
downloads), FFmpeg's source code (the movies play with FFmpeg, whose
licence asks for it) and `SHA256SUMS`. The program files keep the short
name `gdl`, so saves and settings from earlier builds carry over. They hold no game data: that comes
from your own disc. `SHA256SUMS` lets you check the downloads.

**Game data from your disc.** You put your own disc image (`.iso`), or the
files extracted from it, next to the game. Each time it starts, Legacy
Unbound reads the parts of the game it needs from your `default.xbe` there;
that takes under a second, and nothing is kept or shared.

You can also build Legacy Unbound yourself from the source code:
[docs/build.md](docs/build.md) has every step.

## Play on Windows

1. Download `legacy-unbound-windows-x64.zip`, right-click it and choose
   **Extract All**. It holds one folder, `Legacy Unbound`; put it wherever
   you like, for example `C:\Games\Legacy Unbound`.
2. Put your disc image in the same folder and name it `gdl.iso`. Or, if
   you extracted the files from your disc, put them in a folder named
   `disc` there (so that `disc\default.xbe` is next to `gdl.exe`).
3. Double-click `gdl-launcher.exe`. The first time, Windows may say
   "Windows protected your PC", because the program isn't signed: choose
   **More info**, then **Run anyway**. The **Game files** card on its home
   page shows where it found your disc; click it if it says "Not found yet".
4. Press **Play**. The game checks that it's the US Xbox release, then
   opens on its start screen: **Play**, the LAN choices and the online
   choices.

Press **Alt+Enter** or **F11** to switch between a window and fullscreen.
Close the window to quit.

The launcher also holds the settings (display, window size, widescreen,
vsync, filtering, volume, keys and controller buttons) and builds HD
textures. Most of the same settings are in the game itself, under
**Options > Graphics** and **Options > Controls**.

## Play on Linux or a Steam Deck

On a Steam Deck, do steps 1 to 4 in **Desktop Mode** (Steam button > Power >
Switch to Desktop), then play in Game Mode.

1. Download `legacy-unbound-linux-x86_64.tar.gz` and unpack it in your home
   folder (in Dolphin, the file manager, right-click it and choose
   **Extract > Extract archive here**). You get a folder named
   `legacy-unbound-linux-x86_64`; move or rename it as you like.
2. Put the files extracted from your disc in a folder named `disc` inside
   it, so that `disc/default.xbe` is next to `gdl` (`Default.xbe` is fine
   too). Or put your disc image there and name it `gdl.iso`.
3. In Steam, choose **Games > Add a Non-Steam Game to My Library**, click
   **Browse**, set the file type to **All Files**, pick `gdl` in that folder
   and click **Add Selected Programs**. It shows up as `gdl`; you can rename
   it to Legacy Unbound in its **Properties**.
4. On a Steam Deck, go back to **Game Mode** (the Return to Gaming Mode icon
   on the desktop).
5. Start it from your library (under **Non-Steam** on a Steam Deck). It
   fills the screen, and the Steam Deck's controls work as an Xbox pad. It
   opens on the start screen: **Play**, the LAN choices and the online
   choices.

On a Linux desktop you can also run `./gdl` from that folder, or
`./gdl-launcher` for the launcher with all the settings. Press **Alt+Enter**
or **F11** for fullscreen there.

## Play on a Mac

1. Download `legacy-unbound-macos-arm64.zip` and double-click it to unzip
   it.
2. Before you open it the first time, make a folder for the game outside
   Downloads (in Applications or Documents, say) and drag **Legacy
   Unbound.app** into it in the Finder. Use the Finder for this: macOS runs
   an app it hasn't seen moved from a temporary copy, where it can't find
   your disc or update itself.
3. Put your disc image in that folder, beside the app, named `gdl.iso`, or
   the files extracted from your disc in a folder named `disc` there (so
   that `disc/default.xbe` is beside `Legacy Unbound.app`). Never put them
   inside the app.
4. The app isn't notarized by Apple, so macOS stops it the first time.
   Double-click it, and when macOS says it was "Not Opened", click
   **Done**. Then open **System Settings > Privacy & Security**, scroll
   down to **Security**, click **Open Anyway** next to "Legacy Unbound"
   was blocked, then **Open Anyway** again, and enter your password (or
   use Touch ID). From then on it opens normally, and updates itself.
   (On macOS 13 and 14, right-click the app and choose **Open** instead.)
5. Press **Play**, as on Windows. macOS asks once whether the game may use
   the local network: allow it for LAN games.

Press **Cmd+Ctrl+F**, the green button at the window's top left, **F11**
or **Option+Return** to switch between a window and fullscreen. Cmd+Q
quits.

Settings, saves, HD texture packs and logs are in
`~/Library/Application Support/gdl-port/gdl` (in the Finder: **Go > Go to
Folder**). Saves copy between a PC and a Mac as they are.

## Play on a Switch

1. Download `legacy-unbound-switch.zip` and unzip it. It holds a `switch`
   folder with `gdl/gdl.nro` and the licence texts in it.
2. Copy that `switch` folder to the root of the SD card (it joins the
   `switch` folder already there), so that `gdl.nro` is at
   `/switch/gdl/gdl.nro`. Then copy into `/switch/gdl/`:

   | Copy | To |
   | --- | --- |
   | The files extracted from your disc (recommended) | `/switch/gdl/disc/` |
   | *or*, on an exFAT card, your disc image instead | `/switch/gdl/gdl.iso` |
   | Optional: the Switch HD texture pack | `/switch/gdl/hd-textures.gtp` |

   Copy with the SD card in your PC (or over USB) if you can. Copying the
   disc files over FTP works but is slow: about half an hour for 1 GB.

3. Open the homebrew launcher **by holding R while you start any game** on
   the Home menu (this is called *title takeover*). Then choose **Legacy Unbound**.
   It reads the game's data from your disc each time it starts.

   Open it this way, not from the Album: from the Album, homebrew gets only
   a little memory and the game won't start.

Face buttons work **by position**, as on an Xbox pad: the bottom button (B on
a Switch) does what the Xbox's A does, and the game's on-screen prompts show
the Switch buttons. To pair more controllers, or split a Joy-Con pair into
two players, hold **minus and plus** together on any controller.

The Switch plays at 60 fps by default, as the PC does. If an earlier build
had you at 30 fps, this one moves you to 60 once; after that, **Options >
Graphics > Frame Rate** keeps whatever you choose.

## Play on Android

1. Copy your disc image (`.iso`) or the folder of files extracted from
   your disc onto the device: its storage or its SD card, over USB or
   however you usually copy files.
2. Download `legacy-unbound-android-arm64.apk` on the device (or copy it
   over) and open it. Android asks once to allow installing apps from
   wherever you opened it (the browser, the file manager): allow it, then
   choose **Install**. On some handhelds that setting is under **Settings >
   Security > Unknown sources** instead.
3. Open **Legacy Unbound**. The first time it asks for your game files:
   - **Disc image**: pick your `.iso`. It's used where it is, nothing is
     copied, and the game remembers it.
   - **Folder**: pick the folder that holds `default.xbe`. Its files are
     copied into the game's own folder once (a minute or two); after that
     you can delete your copy.

   The D-pad moves between the choices and **A** picks; Android's file
   picker works the same way.
4. Press **Play**, as on the other platforms.

The game is landscape, fills the screen, and takes the 4:3 or widescreen
picture that suits it. A handheld's own buttons are player 1; more
controllers join as players 2 to 4. To pick other game files later, press
and hold the app's icon and choose **Change game files**.

Settings and saves are in the app's own storage. **Uninstalling the app
deletes them, and a folder copied in**; an update keeps them. To move your
saves to or from another device, use a code or sync (see
[Moving saves between devices](#moving-saves-between-devices)).

Graphics start at 1x resolution with anti-aliasing and anisotropic
filtering off, which keeps handhelds at full speed. A faster phone or
tablet can raise them in **Options > Graphics**. Resolution goes as high
as suits the screen the game shows on: 3x or 4x on most devices, up to 8x
on a 4K TV over USB-C. Anti-aliasing goes up to 4x.

HD textures work too, with a pack built by the launcher on a computer: see
[HD textures](#hd-textures).

Face buttons work by position, as on the Switch: the bottom button does
what the Xbox's A does, whatever its label. On a handheld with
Nintendo-style letters (an Anbernic RG552, AYN Odin or Retroid Pocket) that's
the button printed B, and the game shows the Switch's buttons to match. If
the pictures don't match your controller, change them under **Options >
Controls > Buttons > Pictures** (see [Controls](#controls)).

There are no touch controls yet: use a controller or the handheld's own
buttons. The picture stays in the device's normal landscape, so it doesn't
flip when you turn a phone over.

## Features

- **Native versions** of the whole game for Windows, Linux and the Steam
  Deck, the Mac, the Switch and Android.
- **Widescreen** with more of the world at the sides and nothing stretched.
  The players' panels stay where they were in the original. Turn it off for
  the original 4:3.
- **60 fps**: frames drawn between the game's own make it look smoother,
  while the game itself plays exactly as the original. On by default on
  every platform, in LAN and online games too; Options > Graphics > Frame Rate sets 30 fps instead.
- **The game's movies**: the opening, the level and boss movies and the
  ending play as on the Xbox, in single-player and in multiplayer games.
- **Higher resolutions**, anti-aliasing, anisotropic filtering, and a smooth
  or sharp screen filter, changed as you play in Options > Graphics.
  Resolution is shown in pixels, up to about twice your screen's height (3x
  the original on the Switch).
- **HD textures**: the launcher makes an upscaled texture pack from your own
  disc, for your computer, the Switch and Android (see
  [HD textures](#hd-textures)).
- **Button remapping** for each of the four players, in the game's own
  menus, with the on-screen prompts following your choices.
- **Up to four players** on one screen, with controllers or (for player 1 on
  the PC) the keyboard.
- **Multiplayer across consoles**: two to four PCs, Macs, Steam Decks,
  Switches or Android devices, in any mix, play one game together on the same network
  (see [Playing together on a LAN](#playing-together-on-a-lan)) or over the
  internet (see [Playing together online](#playing-together-online)).
- **Each player's own characters**: in a multiplayer game everyone plays
  and keeps their own saved characters.
- **Quick chat** in LAN and online games: five ready-made phrases, from
  "Need food!" to "Good game", shown on every player's screen.
- **Rumble** on Switch controllers.
- **Saves** on your computer or SD card, separate from the game so updates never
  touch them.
- **Cross-save**: move your characters to another device with a code, keep
  devices in step with sync, or use a file (see
  [Moving saves between devices](#moving-saves-between-devices)).
- **Updates** download and install themselves (see [Updates](#updates)).

## Controls

The game was made for the Xbox pad. Any controller your computer recognizes
works on a PC, a Mac or a Steam Deck, with buttons matched by position (the bottom face button is the
Xbox's A, and so on).

| Xbox pad | PC keyboard (player 1) | Switch |
| --- | --- | --- |
| Left stick (move) | Arrow keys | Left stick |
| Right stick (up, down, left, right) | I, K, J, L | Right stick |
| D-pad (up, down, left, right) | T, G, F, H | D-pad |
| A (bottom) | Z | B (bottom) |
| B (right) | X | A (right) |
| X (left) | C | Y (left) |
| Y (top) | V | X (top) |
| Black / White | S / A | R / L |
| Left / right trigger | Q / E | ZL / ZR |
| Start | Enter | Plus |
| Back | Backspace or Esc | Minus |
| Stick clicks | 1 / 2 | Stick clicks |

To change them, open **Options > Controls > Buttons** in the game (each
player sets their own), or the launcher's **Controls** page on the PC.
**Reset** on the Buttons page puts a player back on the defaults. Holding a
button to skip a movie follows your choices too.

**Pictures**, on the same page, picks which buttons the game's prompts
show, on every platform: **Xbox**, **Switch**, or **Auto**, which goes by
your controller on Android and a computer and shows the Switch's buttons on
a Switch. It changes only the pictures, not what the buttons do.

On the PC, **Alt+Enter** or **F11** toggles fullscreen.

In a LAN or online game, hold **Back** (**minus** on the Switch) and press
the D-pad or the top face button for quick chat (on the PC keyboard,
**F1** to **F5**); see [Playing together on a LAN](#playing-together-on-a-lan).

## Settings and saves

Your settings (`gdl.ini`) and saves are kept here:

| | Folder |
| --- | --- |
| Windows | `%APPDATA%\gdl-port\gdl\` (paste it into File Explorer's address bar) |
| Linux and Steam Deck | `~/.local/share/gdl-port/gdl/` (a hidden folder in your home folder) |
| Mac | `~/Library/Application Support/gdl-port/gdl/` (in the Finder: **Go > Go to Folder**) |
| Switch | `/switch/gdl/user/` on the SD card |
| Android | the app's own storage, which other apps and a USB cable can't reach |

Back that folder up to keep your characters safe. Updating the game never
touches it. (On Android, use a code or sync instead: see
[Moving saves between devices](#moving-saves-between-devices).) To keep it
next to the game instead, see [Portable mode](#portable-mode).

Most settings can be changed in the game (**Options > Graphics** and
**Options > Controls**) or in the launcher, and each change is saved as you
make it. Every setting in `gdl.ini` is
described in [docs/pc-settings.md](docs/pc-settings.md). If a setting goes
wrong, close the game and delete `gdl.ini`: the next start writes a fresh
one with the defaults, and your saves are kept.

### Moving saves between devices

Your saves are the same on every platform, so you can carry on with your
characters on another device. Choose **Saves** on the game's start screen,
or use **Export saves**, **Import saves** and **Restore a backup** on the
launcher's Play page (**Back** from any of them shows the rest). All eight
save slots move together.

- **With a code:** choose **Upload saves** and you get an 8-character code.
  On the other device choose **Download saves** and enter it. The code works
  for 3 days or 10 downloads, whichever comes first, and **Delete from
  server** ends it sooner.
- **With sync:** choose **Sync > Turn on sync**, then **Sync > Join sync** on
  the other device and enter the pairing code the first one shows (it works
  once, for 10 minutes). From then on your saves are fetched when the start
  screen opens and sent when the game closes. If both devices have changed,
  the game shows both sets and asks which to keep.
- **With a file:** **Export saves** writes a `.lus` file into your settings
  folder. Copy it to the other device's settings folder (or, on a computer,
  to Downloads) and choose **Import saves** there. On Android, exported files
  stay in the app's own folder, where you can't copy them from, so use a code
  or sync.

A download or import replaces all eight slots, after showing you both sets.
The saves it replaces are backed up first: the newest 10 backups are kept,
and **Restore a backup** puts one back. What the server can and can't see is
under [Playing together online](#playing-together-online), "Save sync"; more
is in [docs/cross-save.md](docs/cross-save.md).

### Portable mode

On Windows, Linux, the Steam Deck and the Mac you can keep everything next
to the game instead, so the whole game lives in one folder you can copy to
a USB stick or another drive. It's off unless you turn it on.

- **In the launcher:** on the **Graphics** page, press **Keep files with the
  game**. Your settings, saves, HD pack and logs are copied into a
  `user-data` folder next to the game, and the game uses that folder from
  then on. The old folder is left as it was. **Use the user folder** on the
  same page switches back (copying `user-data` there if it has no settings
  yet).
- **By hand:** put an empty file named `portable.txt` next to the game:
  next to `gdl.exe` on Windows, next to `gdl` on Linux, and on a Mac in the
  folder that holds `Legacy Unbound.app` (never inside the app). The game
  then uses `user-data` beside it, starting fresh; copy your old folder's
  contents into `user-data` first to keep your saves. Delete `portable.txt`
  to go back.

The game's folder has to be one you can write to, so not `Program Files`.
Updates only replace the game's own files and never touch `portable.txt` or
`user-data`, in either mode. The Switch is always portable: everything is
in `/switch/gdl/` on the SD card.

## Playing together on a LAN

Two to four consoles on the same home network (Wi-Fi or wired, the same
router) play one game, one player each, in any mix of Windows PCs, Linux
PCs, Steam Decks, Macs, Switches and Android devices. Every console needs the same version of
Legacy Unbound and its own copy of your game files.

1. Start the game on every console. It opens on its start screen.
2. On one console choose **Host a LAN game**. Its screen shows its address
   and who has joined.
3. On each of the others choose **Join a LAN game**. They find the host by
   themselves.
4. When everyone is in, press **Start** on the host (**Plus** on the Switch,
   **Enter** on the PC keyboard). The game starts everywhere at once. In the
   game each player joins with Start on their own controller.

The lobby shows each player's signal, and the game picks how much input
delay to allow from it, so presses feel the same on every console. On a
slower link it adds a frame or two of delay rather than lean on
corrections, where another player's character slides back into place:
a round trip up to about 90 ms plays with two frames, up to about 125 ms
with three, and slower links with four. The lobby shows the delay it will
use. Each joiner
presses its A button (B on the Switch) when it's ready.

**Room settings.** In its lobby the host presses **X** (**Y** on the
Switch) for the room's settings: who can join, how many players it takes,
whether new players may still join, the difficulty, whether shots pass
through, stun or hurt other players, the **Room name** (online, for a room
anyone can join: the name the game made up for it in **Find a game**),
**Best connection hosts** (below), and **Card details**, which shows each
player's card as link and signal or as round trip and loss. Every console
plays with the room's settings.

**Your own characters.** Each player brings their own saved characters
from their own console, or makes a new one, and keeps what they earn
there. No save files cross the network, and nothing another console sends
is ever written to yours.

If a connection hiccups, the game shows "Waiting for player 2" (or "Waiting
for the host") and carries on when it comes back. If someone leaves, or
their console stays silent for 20 seconds, they drop out: their character
leaves the level and the others play on. To leave, hold **Back and
Start** together for two seconds (**minus and
plus** on the Switch). To say something quickly, hold **Back** (**minus**)
and press the D-pad: up "Need food!", right "Over here", down "Wait for
me", left "Ready", or the top face button for "Good game" (on a PC
keyboard, **F1** to **F5**). Everyone sees it for a few seconds with your
hero's name. If the host leaves, the game goes on: another player
becomes the host and everyone sees who. With **Best connection hosts** on,
the host's place also moves during the game, at a level load, to the
player with the best connection to everyone. More detail is in
[docs/netplay.md](docs/netplay.md).

## Playing together online

Friends on different networks play the same way as on a LAN, through the
project's public online server, `legacy-unbound.duckdns.org:47475`, which
introduces the consoles to each other. If that name doesn't answer, the game
tries the same server's backup name, `legacy-unbound.webredirect.org`, by
itself. Where it can, each console then talks
straight to the others; where a router or a VPN won't allow that, the game
goes through the server instead. The server is built in, so there's nothing
to set up.

1. If **Host online** and **Join online** are greyed out on the start
   screen, your build doesn't have the server built in yet, or `gdl.ini`
   turns it off (`server = off`). Open `gdl.ini` (see
   [Settings and saves](#settings-and-saves)) and, under `[net]`, set:

   ```ini
   server = legacy-unbound.duckdns.org:47475
   ```

2. On one console choose **Host online**. Its lobby shows a six-character
   **room code** (letters and numbers). Send it to your friends.
3. On each of the others choose **Join online** and enter the code, on the
   keyboard or with the pad (up and down change a letter, left and right
   move).
4. The lobby shows each player's link: "Direct", "Relayed" through the
   server, "LAN", "via host", or "connecting". When everyone is in, the
   host presses **Start**, as on a LAN.

**Find a game.** A host can list its room for anyone to join: in the room
settings, set **Who can join** to **Anyone**. **Find a game** on the start
screen lists those rooms; pick one to join it, or press **Y** (**X** on the
Switch) to join the first open one. Rooms are private by default, and a
listed room's name is made up by the game, never typed by a player.

Everything else (each player's own characters, room settings, dropping out,
a new host when the host leaves, the same version on every console) works
as in a LAN game. Online, the room and its code stay with the new host.

**Getting back in.** If your connection drops and the game goes on without
you, choose **Join online** with the same room code within five minutes, on
the same device. You catch up and take back your own place and character
while the others play. This works for a lost connection, not after you left
on purpose, and only while the same host is running the game.

**Privacy.** The server never sees your game files or saves; it passes on
only the controller presses and the lobby's messages. It sees each player's
IP address, only to connect you and to limit how often one address can make
or join rooms. It keeps nothing on disk and its logs hold only counts, never
addresses or room codes. On a direct link the consoles also see each other's
addresses; on a relayed link they don't.

**Save sync.** Upload saves, Download saves and Sync (start screen >
Saves) send your save slots (character names, classes, levels, stats and
items) to the server over HTTPS, encrypted there with your code or sync key,
which the server never keeps, so it can't read them. Anyone with the code or
key can download them, so keep it to yourself. A code's saves go after 3
days or 10 downloads (or Delete from server), a sync key's 90 days after the
last sync (or Turn off sync); encrypted copies can stay in server backups up
to 3 more weeks. Your address is used only in memory to limit abuse. Export
and Import never use the network. Details: `docs/report.md`.

**Problem reports.** Nothing is ever sent automatically. A report goes only
when you choose **Report a problem** and confirm it, and the screen before
sending lists every file in it. It holds your description, the game's log,
the newest crash and desync reports, the online play statistics, your
`gdl.ini` and the run's exit notes, plus the version, platform, system
version and graphics card. Your home folder and user name are replaced with
`<home>` in all of it. It never includes saves, game files, disc data or HD
texture packs. Reports are kept for at most 30 days, server backups
included, can be read only by the project's maintainers and are never made
public. The report service uses your IP address only, in memory, to limit
how many reports one address can send.

**Your own server.** To play through a server of your own instead, put its
address in `server = ` under `[net]` in `gdl.ini` on every console. [docs/online.md](docs/online.md)
shows how to run one, on any small cloud machine or a home PC.

## HD textures

The launcher (on Windows, Linux and the Steam Deck, and the Mac) can redraw
every texture in the game with an AI upscaler and pack them into one file.
It's made from your own disc and never leaves your computer unless you copy
it to your SD card. It reads the same game files the game plays from: your
`gdl.iso`, or the `disc` folder of files extracted from it.

1. Open the launcher (`gdl-launcher.exe`, `gdl-launcher` on Linux, or
   Legacy Unbound.app) and go to **HD textures**.
2. **Make HD textures**: one click. The first time, it downloads the
   upscaler (about 80 MB; it needs a graphics card with Vulkan, or a Mac),
   then builds the pack: about 8 minutes on a fast graphics card, hours on
   a Steam Deck. You can switch pages while it works. When it's done the
   launcher says **HD textures are on**, and the game uses them from its
   next start.
3. **Build for the Switch**: a smaller pack that fits the Switch's memory.
   **Open the folder** shows it; copy `hd-textures.gtp` to `/switch/gdl/` on
   the SD card (or use **Copy to** with the card in your PC).
4. **For Android**: copy that same smaller (2x) pack to the device; it's the
   one I recommend there, since the full 4x pack needs a lot of memory. In
   the game choose **Options > Graphics > HD Textures > Import pack** and
   pick the file, or press and hold the app's icon and choose **Import HD
   textures**, which also replaces a pack you already have. The game uses it
   from its next start: close the app in Recents, then open it again.

**Style**, at the top of the page, picks the look before you build:
**Classic** (the default), or **Detailed**, with more surface detail on
the heroes, monsters, items and weapons: mail, leather, scales and wood
grain. A pack keeps the style it was built with; after changing it, build
again.

**Options > Graphics > HD Textures** in the game turns the pack off and on.
More in [docs/hd-textures.md](docs/hd-textures.md).

## Updates

Legacy Unbound updates itself from the Releases page. On the PC and the
Mac, the launcher's home page shows **Update available** beside **Play**
when there's a new release; choose **Update**, and it downloads the new
files, checks them and restarts. On a Mac it puts the new **Legacy
Unbound.app** in place of the old one, in the same folder, and opens it;
if it doesn't open by itself, start the app again. On Linux and the Steam Deck, the start screen shows a
banner when there's a new release: press **Y** to download and install it,
then start the game again from Steam when it says **Updated**. Your disc
folder stays where it is. On the Switch, the start screen shows a banner when
there's a new release: press **X**, then **B** (Update) on the next page,
to download and install it. The game then closes. When it says
**Updated**, close the homebrew launcher (HOME, then X to close it) and
start the game again from the Homebrew Menu. On Android, the game checks
for a new release when it starts (once a day): choose **Update**, and it
downloads the new APK, checks it, and hands it to Android, which asks you
to confirm the install. The first time, Android asks you to allow Legacy
Unbound to install its updates (**Allow from this source**).

Updates replace the program files only. They never touch your saves,
settings, game files or HD texture packs. Every file is checked against the
release's `SHA256SUMS` before anything changes. More in
[docs/updater.md](docs/updater.md).

## Known issues

- **Windows** may say "Windows protected your PC" the first time, because
  the program isn't signed: choose **More info**, then **Run anyway**.
- **The Mac app isn't notarized by Apple**, so macOS stops it the first
  time: see [Play on a Mac](#play-on-a-mac), step 4.
- **On the Switch, after an update**, close the homebrew launcher (HOME,
  then X) before starting the game again.
- **A Switch that sleeps for more than 20 seconds** during a multiplayer
  game drops out of it. Keep it awake while you play together.
- **A whole `gdl.iso` doesn't fit a FAT32 SD card** (the usual format): use
  the files extracted from your disc in `/switch/gdl/disc/`, or an exFAT
  card.
- **Updates on Linux and the Steam Deck** use the system's own `libcurl`.
  SteamOS and the common desktop Linux systems have it.
- **0.9.6 plays online and on a LAN only with 0.9.6**, not with 0.9.5 or
  older. Update every console first.
- **On Android** there are no touch controls yet, and exported save files
  can't be copied off the device: use a code or sync (see
  [Moving saves between devices](#moving-saves-between-devices)).

## Troubleshooting and FAQ

**Why do I need my own copy of the game?**
Legacy Unbound is only code. Everything the game is made of (levels,
characters, sound, movies, and the game's own tables of numbers) comes from
your disc. That's what keeps this project legal to share.

**Why does it need my `default.xbe`?**
Part of the game is made of tables of numbers inside the game's main file,
`default.xbe`. Legacy Unbound doesn't include them: it reads them from your
own copy each time it starts, which takes under a second.

**The launcher or the game says my game files are wrong.**
Only the US Xbox release works. Make sure the disc image is a full copy of
your own US disc. If you extracted the files yourself, the folder must
contain `default.xbe`.

**I copied a `VIDEO_TS` folder from my disc.**
That isn't the game. A PC's DVD drive can only read the small video part of
an Xbox disc, which holds the message telling you to put it in an Xbox; the
game itself is in a part only an Xbox (or a drive made for dumping Xbox
discs) can read. Make the disc image from your disc that way, and put it
next to the game as `gdl.iso`, or the files extracted from it in `disc`, so
that `default.xbe` is there. The launcher's **Game files** card, and the
game when started on its own, say so when `VIDEO_TS` is all the `disc`
folder holds.

**I built HD textures but the game looks the same.**
Check that **Make HD textures** finished: the card on the **HD textures**
page shows how many textures the pack has, and **In the game** is **On**.
The game loads the pack when it starts, so restart it after a build. Its
log says `gdl: hd textures:` and the pack's path when it loaded one.

**HD textures on Android: "Import pack" refuses my file, or nothing changed.**
Pick the `hd-textures.gtp` the launcher built, not a zip or a folder, and
make sure the device has room for a copy of it. The pack is used from the
next start, and going Home and back isn't one: close the app in Recents and
open it again. If the game stutters with the 4x pack, import the smaller
one from **Build for the Switch**.

**The button pictures, or the buttons, are the wrong way round.**
Buttons go by position: the bottom one is the Xbox's A, whatever its label.
**Options > Controls > Buttons > Pictures** changes the pictures (Auto, Xbox
or Switch), and the lines above it change the buttons themselves.

**I imported the wrong saves.**
Choose **Saves > Restore a backup**. The saves an import, a download or a
sync replaced are kept there, the newest 10.

**My upload code doesn't work on the other device.**
A code lasts 3 days or 10 downloads, and a sync pairing code 10 minutes and
one use. Upload again, or choose **Sync > Pair another device**, for a new one.

**On the Switch the game doesn't start, or closes at once.**
Start the homebrew launcher by holding **R** while starting a game, not from
the Album. Check that `/switch/gdl/disc/default.xbe` (or `/switch/gdl/gdl.iso`)
is on the SD card. After an update, close the homebrew launcher fully before
starting the game again.

**The movies don't play.**
They come from the `MOVIES` folder of your disc, so check that it's in your
disc image or in the `disc` folder you extracted. On the PC, the FFmpeg
`.dll` files from the Windows zip must be next to `gdl.exe`.

**My antivirus flags a DLL.**
A few antivirus scanners (for example Cynet) flag the FFmpeg DLLs in the
Windows download, such as `avcodec-61.dll` and `swresample-5.dll`. These
play the intro movies. It's a false positive: the DLLs are unsigned builds
of unmodified FFmpeg, and FFmpeg's source is one of each release's files.
To be sure your copy is genuine, check the zip against `SHA256SUMS` from the
release page (see [Getting Legacy Unbound](#getting-legacy-unbound)), then
allow the files in your scanner.

**A LAN game doesn't find the host.**
Make sure everyone is on the same network and the same version. Windows
Firewall may ask once when you host or join a LAN or online game; allow it
on private networks. A **Mac** asks once whether the game may use
the local network: allow it. If it still can't find it, put the host's
address in the joiner's `gdl.ini`, under `[net]`, as `address = ` followed by
the address on the host's screen.

**The online choices are greyed out, or joining online fails.**
An older build may need the server set in `gdl.ini`, and `server = off`
there turns online play off (see
[Playing together online](#playing-together-online)); everyone needs the
same server. Check the room code, and that everyone has the same version. If
Windows Firewall asks, allow it on private networks.

**It says the host is on a different version.**
Everyone needs the same version. 0.9.6 doesn't play online or on a LAN with
0.9.5 or older: update every console.

**My connection dropped in the middle of an online game.**
Choose **Join online** with the same room code within five minutes to take
back your own place (see
[Playing together online](#playing-together-online)).

**My Switch went to sleep during a multiplayer game and dropped out.**
Sleep turns off the Switch's Wi-Fi. A short sleep can recover, but after 20
seconds the console drops out. Keep it awake during a multiplayer game. In
an online game you can rejoin with the room code within five minutes.

**The game is too slow or stutters.**
Try **Options > Graphics** with a lower **Resolution** or **Anti Aliasing**
off, which change at once, or **Frame Rate** at 30 fps, from the next start.

**Options > Graphics doesn't offer the resolution or anti-aliasing I want.**
Each device is offered what suits it: resolutions up to about twice the
screen's height (3x the original on the Switch), and anti-aliasing up to 2x
on the Switch, 4x on Android and 8x on a computer. Plugging a handheld or
laptop into a bigger screen raises the limit.

### Reporting a problem

The easiest way is **Report a problem**, on every platform:

- **In the game:** on the start screen press **X** (the Switch's **Y**; **C**
  on a keyboard). After a crash, the next start asks whether to report it.
- **In the launcher**, when the game won't start: **Report a problem** on
  the Play page.

Type what happened (on a Steam Deck, **STEAM + X** brings up the keyboard; on
Android, the bottom face button or a tap does), check the list of what will
be sent, then pick:

- **Send and open the issue form:** you get a report code and a QR code
  (in the launcher, your browser) for the bug form on GitHub with the code,
  your platform, version and description filled in. On Android, pick your
  device from the form's list too.
- **Send without GitHub:** the report goes privately to the maintainers,
  with no account needed. Keep the code if you want to ask about it.

If the report can't be sent, it's saved in the folder below as
`legacy-unbound-report-<time>.lur`, and the game says where.

To report by hand instead, open the
[Issues page](https://github.com/trailerparktycoon/Legacy-Unbound/issues/new/choose),
say which version and platform you have, what you were doing and on which
level, and attach the game's files from its settings folder: `gdl.log` or
`last-run.log`, and any `crash-*.txt`, `desync-*.txt` or `fatal.txt`. Never
attach your game files.

| | Where the log and crash reports are |
| --- | --- |
| Windows | `%APPDATA%\gdl-port\gdl\` (`last-run.log` when started from the launcher) |
| Linux and Steam Deck | `~/.local/share/gdl-port/gdl/` |
| Mac | `~/Library/Application Support/gdl-port/gdl/` |
| Switch | `/switch/gdl/` on the SD card (`gdl.log`, `crash-*.txt`); desync reports in `/switch/gdl/user/` |
| Android | the app's private folder, which Android keeps from file managers and other apps: use **Report a problem** on the start screen (**X** on a controller), which sends them for you |

In [portable mode](#portable-mode) they are in `user-data` next to the game.
Only the newest five crash and desync reports are kept.

## Building from source and contributing

[docs/build.md](docs/build.md) covers building every version yourself, the
tests and how the code is laid out; [docs/linux.md](docs/linux.md) covers
Linux and the Steam Deck. Issues and pull requests are both welcome:
[CONTRIBUTING.md](CONTRIBUTING.md) says how to report a problem, what
changes I take, how an accepted pull request lands, and the rules for
anything you share. Security problems go privately, as
[SECURITY.md](SECURITY.md) says.
[docs/README.md](docs/README.md) lists the technical notes.

Legacy Unbound was built with heavy use of AI, mainly Claude: the
decompilation, the port's code, the tools and these docs. What you can
check doesn't depend on that: the source is all here, every matched
function in the decompilation is compared byte for byte with the original
by its tooling, and every release is tested on real hardware: PCs, a Steam Deck, a Mac
and Switches.

## License

The code in this repository is under the MIT license ([LICENSE](LICENSE)).
It covers the code only: this project contains no game assets, executables
or data from the game, and you need your own legally obtained copy of the
original game for the Xbox to play. See [NOTICE.md](NOTICE.md).

Gauntlet, Gauntlet Dark Legacy and related names and marks belong to their
respective owners. Legacy Unbound is an unofficial fan project, not
affiliated with or endorsed by them.
