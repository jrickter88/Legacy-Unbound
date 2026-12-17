# LAN play: several consoles, one game

Two to four consoles on the same network play one game together: the
Switch (`gdl.nro`), the PC's game build (`gdl.exe` from `-DGDL_GAME_C=ON`,
docs/pc64.md), Linux and the Steam Deck (docs/linux.md) and the Mac
(docs/macos.md), in any mix. Each console has one player.
Every session runs rollback (docs/rollback.md): each console runs ahead on
predicted pads and puts the game right when the real ones differ, so a
late packet costs no wait. It is always on; there is nothing to set.
The Win32 reference build (`gdlboot.exe`) can't take part: it runs the
original x87 code, which doesn't compute the same floats as the C builds.

Consoles on different networks play the same game through the online
server instead: docs/online.md.

## Playing

The game builds open on a start screen: **Play**, **Host a LAN game** or
**Join a LAN game** (up and down, then the button in the Xbox A's place:
B on the Switch, A or Z on the PC; Enter or + works too).

- The host's screen shows its address and the players who are in. Press
  START (+ on the Switch, Enter on the PC) to begin once they are.
- A joiner looks for a host on the network by itself. With more than one,
  or when broadcasts don't get through, set the host's address under
  `[net]` in gdl.ini.
- Each player brings their own characters and keeps what they earn:
  every player has all eight save slots of their own, holding their
  console's characters in the slots they have on its disk, the rest
  Empty for new characters. Character select's load and save lists show
  each player their own eight. When a character is saved, only the
  console of the player saving writes it, to the same save slot on its
  own disk. Nothing another console sends is ever written to this one's
  storage; see "Each player's own characters" below. Alone, the host's
  saves keep their own slots, as outside a session.
- Every console needs the same version of the game (0.9.6 doesn't play with
  0.9.5 or older). A joiner whose host
  has another one (or whose host is full) shows "The host is on a
  different version" ("The game is full") with what to do, until a button
  is pressed; then it goes back to the start screen. Started straight into
  a lobby (`[net] mode`, `GDL_NET`, no start screen), it closes after the
  press (exit 5) instead of playing alone without a word. Online, the
  server's "another build" and "room full" answers show the same.
- Each player joins the game as usual, with START on their own pad: the
  host is player 1, the joiners players 2 to 4 in the order they came in.
- When a frame has to wait for another console for half a second, the
  game shows "Waiting for player 2" (or "Waiting for the host") over the
  last frame; after two seconds without a word the link counts as lost (the
  notice says so) but both sides keep sending, and the game goes on as
  soon as packets come again, from the same address or a new one. Online,
  a lost link also asks the server to introduce both sides again, for a
  fresh direct path or else the relay (docs/online.md, "Reconnect"). A
  Switch that wakes from sleep makes its socket again and goes the same
  way.
- **The lobby.** Each player's card shows its link's signal, one to four
  bars from the round trip and the loss (four under 40 ms, three under 80,
  two under 150, else one; one fewer with more than 2% of the lobby's
  pings lost), and its kind: LAN, or online Direct (a punched path) or
  Relayed (through the server). The host's cards are its links to each
  joiner; a joiner's show the host's. X (Y on the Switch) shows Details
  instead: the raw round trip in ms and the loss. The lobby also shows the
  input delay the game will start with: the host picks it from the pings
  unless `[net] delay` sets one.
- **Ready.** A joiner presses A (B on the Switch) when it is ready, and
  again to take it back; each card says Ready or Not ready. The host's
  START only begins once every joiner is ready ("Waiting for everyone to
  be ready" until then; START pressed too early does nothing).
- **Removing a player.** In the host's lobby, left and right pick a
  joiner's card and Y (X on the Switch) asks "Remove player N?"; A removes
  them (B on the Switch), B keeps them (A on the Switch). That console shows "You were removed by the host"
  and goes back to its start screen, and it can't join that room again
  (online: its address, for the room's life; on a LAN: its address, for
  this host's lobby and the lobbies it goes back to after a game).
- **Copying the room code.** On the PC, Ctrl+C in an online host's lobby
  puts the room code on the clipboard ("Room code copied"), for pasting
  into a chat. The Switch has no clipboard.
- To leave mid-game, hold BACK and START together for two seconds (- and
  + on the Switch; Escape and Enter on the PC's keyboard). A joiner who
  leaves (or whose console stays silent for the `[net] timeout`, 20
  seconds) drops out on every console at the same frame, and the others
  play on: their character leaves the level as one who quits
  (`inactivate_player`, from the frame end where the session first lacks
  them; src/game/entry.c), so no console asks for their controller back.
  Before 0.9.6 every console stopped on "Please reconnect the controller"
  instead (Legacy-Unbound issue 7). When the host leaves (or goes quiet for 3 seconds), the others
  play on too: the lowest-numbered player left becomes the host and everyone
  sees "The host left. Player 2 is the host now." for a moment (Host
  migration, below); the host that left goes to its start screen. A host
  alone in its game goes back to its lobby instead, with the same room code
  online, and a joiner that can't go on (no other player left with it, or
  the mesh off) goes to its start screen (see Leaving, below), first
  showing why ("The host ended the game", "Connection lost") until a button
  is pressed. From its lobby the host goes on to the start screen with B
  (Leave).
- **Quick chat.** Mid-game, a player says one of five phrases: hold BACK
  (- on the Switch) and press the D-pad, up "Need food!", right "Over
  here", down "Wait for me", left "Ready", or Y (the top face button: X on
  the Switch) "Good game". On the PC's keyboard F1 to F5 say the same five,
  in that order. The phrase shows for three and a half seconds at the top
  left of every console's screen, the sender's included, after the hero's
  name in the hero's colour, up to three at a time. A player says one at
  most every second and a half. While BACK is held the D-pad and Y never
  reach the game (BACK itself does, as always), so chat can't move the
  power-up list or attack. See "Quick chat" under How it works.
- **Rejoining.** A joiner that dropped out or left can join the same game
  again while the host is in its lobby: before the game starts, or once
  the host has ended a game and is back there. Online, Join online has the
  last room's code filled in; on a LAN, Join a LAN game finds the host as
  before. Coming back within five minutes from the same address, it is the
  same player number again.
- **Taking back a dropped seat (online).** A joiner dropped by the timeout
  can come back to its own seat while the game is still under way: Join
  online with the same room code within five minutes, from the same user
  folder. It catches up as a new player does (next), then plays on as the
  same player number, also when the host closed the room to newcomers. A
  player who left on purpose or was removed can't, nor can anyone else take
  the seat, and it isn't kept when the host changes. On a LAN a dropped
  player waits for the host's lobby.
- **Joining a game under way.** Join online with the room's code, or Join
  a LAN game, works while the host is mid-game too. The console shows
  "Joining the game" while it catches up: it plays the session from its
  start, silent and without drawing the game, then joins as a new player
  number with its own characters, and the game carries on for the others
  without a pause (a second at most while it joins). Catching up takes
  about 4 s per 6,000 frames (three and a half minutes) of play on a PC,
  and about 17 s on a Switch. Only a player number no one has had in this
  game can be taken (or one's own dropped seat, above), one console at a
  time, and not while the room is
  closed or full; otherwise it shows "The game has already started" and
  can try again once the host is back in its lobby.

- **Room settings.** In its lobby the host presses X (Y on the Switch)
  for the room's settings; up and down pick a row, left and right change
  it, B (A on the Switch) or X again closes the panel, and START still
  begins from it. The rows:

  | Row | Choices | What it does |
  | --- | --- | --- |
  | Who can join (online only) | Friends with the room code (the default), Anyone | Anyone lists the room in Find a game (docs/online.md, "Finding a game") |
  | Players | Up to 2, 3 or 4 (the default), the host included | A joiner past it hears "The game is full". Lowering it takes nobody out |
  | New players | Welcome (the default), Closed | Closed turns newcomers away ("The host closed this game"); a player whose place is kept (it left or dropped in the last five minutes) still comes back |
  | Difficulty | Easy, Medium, Hard | The game's own Options > Difficulty, for every console |
  | Shots | Pass through other players (the game's Normal), Stun, Hurt | The game's own Options > Multiplayer Mode, for every console |
  | Room name (listed rooms) | Two words and a number; A for another | The name in Find a game. Never typed, so nothing a stranger reads came from a player |
  | Best connection hosts | Off (the default), On | Mid-game the host's place moves to the player with the best links, at a level load (Host migration, below) |
  | Card details | Link and signal, or round trip and loss | The host's Details |

  Difficulty and Shots start as the host's own options (`T:\GameOptions.opt`)
  and every console takes the room's at the start (`T_START`), over its own
  options (`gdl_net_session_prefs`, from `init_prefs` and
  `check_prefs_loaded` through `src/game/patches.txt`); in the game the
  pause menu's Options change them as before, the same on every console.
  Every change in the lobby goes to the joiners at once and asks each to
  be ready again ("The host changed the settings below"), so nobody starts
  a game they didn't agree to. The lobby shows the settings in one line
  under the players. Back from a game the host's lobby keeps them
  (`GDL_NET_ROOM_SET` in its next run, below).
- **Settings every console shares.** A few settings change the game
  itself, not just how it looks: whether movies play, and the test
  variables `GDL_START_WAVE`, `GDL_NO_DAMAGE` and `GDL_VIDEO_STANDARD`.
  Movies are the host's: every console plays them, or skips them, as the
  host does. For the others a joiner with a different value is turned away
  with "The host has other game settings", naming the setting and both
  values, until a button is pressed.

The start screen is skipped headless, with `GDL_FRAMES`, or with
`[net] start_screen = 0`.

## Settings

Under `[net]` in gdl.ini, or as environment variables (nxlink arguments on
the Switch):

| Setting | Variable | Default | Meaning |
| --- | --- | --- | --- |
| `start_screen` | `GDL_START_SCREEN` | 1 | The start screen; 0 goes straight into the game. |
| `mode` | `GDL_NET` | off | `host` or `join` starts straight in that lobby. |
| `address` | `GDL_NET_ADDRESS` | auto | The host to join, `a.b.c.d` or `a.b.c.d:port`; auto finds one. |
| `delay` | `GDL_NET_DELAY` | auto | Frames between a press and its move: `auto`, the host picks 2 to 8 from the pings (below), or 1 to 10 for that number whatever the pings. Files written before settings version 3 had `2` written out as the default; it reads as `auto`. |
| `port` | `GDL_NET_PORT` | 47474 | The host's UDP port. |
| | `GDL_NET_PLAYERS=N` | | The host starts once N players (itself included) are in, without START. For tests. |
| `timeout` | `GDL_NET_TIMEOUT` | 20 | Seconds of silence before a console is dropped (at least 4); the link shows as lost after 2. |
| | `GDL_NET_RESYNC=0` | 1 | Tests: end the session at the first desync instead of resyncing (docs/rollback.md, "Resyncing"). |
| | `GDL_NET_SPOIL=<frame>` | | Tests: this console's game state spoiled on purpose at that frame (player 1's armour), to see a resync put it right. |
| | `GDL_NET_LOG_OUT=<file>` | | Write the session's log of final frames there when it ends. |
| | `GDL_NET_CATCHUP=<file>` | | Tests: play a session's log back without a network (above, "The session's log"). |
| | `GDL_NET_LATE=0` | 1 | The host refuses consoles that say hello mid-game, as before joining mid-game ("Joining mid-game"). |
| | `GDL_NET_DESYNC=log` | stop | Only log a desync and play on, instead of the report, the message and stopping (exit 4). |
| | `GDL_NET_PACE=0` | 1 | No 34 ms hold per frame: run as fast as the slowest console. For tests. |
| | `GDL_NET_BIND=a.b.c.d` | | The address to listen on; `127.0.0.1` keeps a test on one machine. |
| | `GDL_NET_ANY_BUILD=1` | | Let in a console with another build. |
| | `GDL_FRAME_US=34000` | | Without a session: the fixed clock at the session's step, for a reference run. |
| | `GDL_NET_SYNC=0` | 1 | No time sync (below). For tests. |
| | `GDL_NET_MESH=0` | 1 | Joiners send no pads to each other (the mesh, below); the session plays as through the host alone. For tests. |
| | `GDL_NET_SKEW_US=N` | 0 | Hold each frame N µs longer (-5,000 to 5,000), as a slow clock would. For tests of the time sync. |
| | `GDL_NET_SHOT=<file.ppm>` | | Save the window with the first "Waiting for ..." notice (headless runs draw to a hidden window), or the page that says why the host didn't let this console in. |
| | `GDL_NET_CUT=F:MS[:direct]` | | From frame F, for MS ms of real time, nothing goes in or out of this console; with `:direct`, only what goes straight to another console (online: the server's path stays). For tests of the reconnect. |
| | `GDL_NET_REBIND=F` | | A new socket at frame F, as after the Switch wakes from sleep. For tests. |
| | `GDL_NET_LOBBY_BUSY_MS=N` | 0 | Each lobby pass takes N ms more (at most 200), as drawing a screen does. For tests of the round trip. |
| | `GDL_NET_ROLLBACK_COVER` | 2 | The host, with rollback and `delay` on auto: frames of the round trip it leaves to rollback rather than the delay (docs/rollback.md, "Input delay"). `4` gives the older pick (the window covers all it can). For tests. |
| | `GDL_NET_RAISE` | auto | How far the host may raise the delay mid-session when frames keep waiting for pads (below): `auto` raises only a delay that came from the pings, up to the larger of 4 and the start's delay + 2 (at most 8); `0` never; a number N up to N frames. |
| | `GDL_NET_WAITLOG=<file>` | | Write a row a frame: `frame wait_us gap_us lead_there lead_here sync_us delay` (how long the frame waited for pads, the real time since the last frame, the leads the time sync uses, its hold correction, the delay). For tests. |
| | `GDL_NET_LEAVE_AT=F` | | Leave the game at frame F, as BACK and START held do (the host hands the game to the others). For tests. |
| | `GDL_NET_BEST_HOST=1` | 0 | The host's lobby starts with Best connection hosts on. For tests. |
| | `GDL_NET_BEST_HOLD=S` | 30 | Seconds of game time (34 ms frames, so the same on every machine) a better-linked player must stay better before the host's place moves to it. For tests. |
| | `GDL_NET_BEST_TEST=P:MS[+P:MS]` | | The host counts its links to players P (1-4) MS ms slower, as if they were far. For tests. |
| | `GDL_NET_THEN=mode;NAME=value;...\|...` | | Once this console is out of the session, start again (as the start screen would) with `GDL_NET=mode` and those settings; the part after `\|` goes on to the run after that. Headless runs start again only with this. For tests. |
| | `GDL_NET_END_SHOT=<file.ppm>` | | Save the page that says why the session ended. For tests. |
| | `GDL_NET_LOBBY_FRAMES=<folder>` | | Draw the lobby even headless or with `GDL_FRAMES`, and save each of its pictures (up to 30 a second) as `<folder>/lobby-<ms>.ppm` at 1920 x 1080, `<ms>` from when the screen opened. For recording the lobby. |
| | `GDL_NET_READY=auto\|0\|ms` | auto | When a joiner marks itself ready: `auto` at once with no lobby screen (headless, tests), else when the player says so; `0` only when the player says so; a number that many ms after the host lets it in. |
| | `GDL_NET_PAGE_SECS=N` | | A page that waits for a button (the session's end, a refusal) goes on by itself after N seconds, for console runs with nobody at the console. |
| | `GDL_NET_ROOM_SET=listed,locked,most,difficulty,shots,word,word,number[,best]` | | The host's room settings at its lobby's start (Room settings, above; difficulty 0-2, shots 0-2, the name's words 0-31 and number 0-98, Best connection hosts 0 or 1). A host back from a game gets its own here. For tests. |
| | `GDL_NET_KICK=N[:ms]` | | The host removes player N (2-4) 2 s (or ms) after it is in, as the lobby's Remove player does. For tests. |
| | `GDL_NET_BEAT_US=us[:every]` | 0 | Every `every`th frame (2) is held `us` µs longer before its pad is read (at most 30,000), as the Switch's 30 Hz frames beat against its 60 Hz display. For tests. |

Everything is logged as `gdl: net: ...` lines.

## How it works

Only pads cross the network (src/platform/xdk/xapi/net.c,
include/gdl_net.h); every console runs the whole game on them, with
rollback (docs/rollback.md) running it ahead of pads that are late.

- **The pads.** At the end of frame N each console reads its player's pad
  and schedules it for frame N + delay. The host gathers the joiners' pads
  and, once it has every pad of a frame, sends all consoles that frame's
  four pads together. A console runs frame N only when it has frame N's
  pads; `XInputGetState` and the device masks then return those, the same
  on every console (src/platform/xdk/xapi/pad.c). Frames 0 to delay have no
  buttons pressed. Every packet repeats what the other side hasn't
  acknowledged yet (up to 16 frames), so a lost packet costs nothing.
  The host's merged pads are the only thing that makes a frame final, so
  a dropped player is dropped at the same frame everywhere. Joiners also
  send their own pads to each other (the mesh, below), but only to stand
  in for a prediction until the merged pads come.
- **Waits on the sound side.** While a sound bank loads or the music stream
  stops, the game spins on the tick count, and on the fixed clock each call
  moves the count on 1 ms. Each console's own mixer decides how long that
  takes, so in a session such a wait takes no game time: the tick count goes
  back to where it was when the wait began (src/platform/xdk/xapi/timer.c,
  the loops bracketed in src/game/patches.txt). Without it two consoles
  could leave a load with different clocks and seeds. ci.py's pc64 step
  checks it: the same run with every wait spun 300 times longer
  (`GDL_WAITS_FREE=1 GDL_WAIT_SPIN=300`) must give the same state hashes.
- **The delay.** In the lobby the host pings each joiner every 100 ms
  (`T_PING`, answered at once with `T_PONG`; the host's clock goes out and
  comes back, so no clocks need to agree) and keeps the last 20 round
  trips. At the start it takes each joiner's 90th percentile, the worst of
  them, and picks delay = ceil((round trip + 10 ms) / 34 ms) + 1, held to
  2 to 8 frames: a press has to reach the host and its merged pads come
  back before the frame it plays on. Up to 24 ms gives 2, 50 ms 3,
  100 ms 5, 200 ms 8. That is lockstep's; with rollback (every shipping
  session) the host takes 2 frames off it, to at most 4 and at least what
  the window can't cover (docs/rollback.md, "Input delay"): up to 92 ms
  gives 2, 126 ms 3, more 4. The start waits until every joiner has its 20 (on
  the path the game will use, online: a link that changes from relayed to
  direct starts counting again), or 6 seconds after it came in; a joiner
  whose pings never came back counts as 200 ms. The delay goes out in
  `T_START`; `[net] delay` set to a number skips all this. Each ping also
  carries what the host has for that joiner so far, so its lobby shows the
  same ping and delay.
  A console busy drawing its lobby reads its socket only between frames,
  so a ping or pong can wait there for a frame's time: on the Switch Lite
  the lobby showed 33 to 38 ms over Wi-Fi where the same link measured 7 to
  10 ms headless, and the delay came out a frame high. Each console
  therefore notes when it last saw its socket empty. The joiner sends back
  in the pong how long the ping may have waited, and the host adds its own
  wait for the pong. A sample where both waited under 3 ms is exact; the
  host uses only those when it has 10 of them, and otherwise takes half the
  waits off each sample.
- **Raising the delay.** The lobby's pings are a few seconds of a quiet
  link; Wi-Fi then has spikes, busy bursts and stalls the pings never saw.
  The host counts the frames that waited over 1 ms for pads in windows of
  300 frames (10 s). Two or more waits adding up to 100 ms or more in a
  window raise the delay a frame, from the frame after the last one whose
  merged pads have gone out (so none went out at the old delay for it).
  Every `T_MERGED` from then on carries the new delay and its frame
  (`NETW_MERGED_HEAD` is 17 bytes; 16 frames of four pads still fit 1,200),
  and a console can't reach that frame without a `T_MERGED` that says so.
  At that frame each console plays its last pad once more for the new frame
  in between: nothing waits for it and the pads stay the same everywhere.
  The waits that brought a raise don't count again: the next window starts
  300 frames after it. `GDL_NET_RAISE` (above) sets how far it goes; a
  delay set to a number in `[net] delay` is never raised under `auto`.
  The log says `the delay goes to N frames at frame F`, then `the delay is
  now N frames`.
- **The clock.** A session runs the fixed clock at the game's own 34 ms a
  frame (`gdl_clock_set_frame_us`): game time, timers and the audio mixed
  each frame (1,632 samples) all follow frames, never the real time, so
  every console computes the same frames. Each frame is then held to 34 ms
  of real time, so the game runs at its usual 29.4 fps. Vsync is off in a
  session. In-between frames (`interpolate`) stay as set (60 fps by
  default): they are only drawn, so every console still steps the same
  frames whether it shows them or not. The fixed clock's ticks race
  through the game's wait, so the hold shows the game's own frame half a
  frame (17 ms) after the frame end instead, in real time, and never later
  than the hold's end; a hold that waits longer for another console keeps
  that frame up until the next one.
- **The start.** The lobby runs before the game's first frame. A joiner
  broadcasts on the port (or sends to the address), says hello with its
  build (the port's and the decomp's commits; another build is refused),
  and the host welcomes it with a game port and the session key. At the
  start the host packs the files in its user folder's drive folders (`T`,
  `U`, ...; not gdl.ini) and sends them, 1,000 bytes a packet, each
  acknowledged; then the start, with the delay and the players.
- **Packets** (protocol 5, src/platform/xdk/xapi/net_wire.h; 3 since the
  session agrees rollback's window, docs/rollback.md, 4 since the mesh, 5
  since host migration). Every datagram starts `GDLN` | protocol (5) | type |
  peer | session key: peer is the sender's game port (0 the host until a
  takeover, else the host's; the others a joiner, 255 before the
  welcome), the key a 64-bit random number the host makes for the session
  (later the matchmaking server will hand it out). A packet with another
  key is dropped without a word. The host knows a joiner by its port and
  the key, not by its address: when the address changes (a router's NAT
  gives it a new port, or it comes back on another network), the host logs
  `player N now sends from ...` and sends there; a joiner follows the host
  the same way. No datagram is larger than 1,200 bytes, so none is cut on
  a path with a smaller MTU (a VPN, a mobile network): a save chunk is
  1,000 bytes, and the merged pads' resend window stops at 16 frames or
  1,200 bytes, whichever comes first (16 frames of four pads are 1,198).
  Measured in the runs below: pads 90 bytes, merged pads 140, save chunks
  1,025. A console with protocol 1 (an older build) gets an answer in its
  own protocol and shows "the host has another build"; the host logs it. A
  protocol 2 console (also an older build) is told the same way.
- **The mesh.** With rollback, each joiner also sends its own pads to
  every other joiner every frame (`T_PEERPADS`: the pads that joiner
  hasn't acknowledged, the same 18-byte pad and 1,200-byte cap, with an
  ack and a clock for the round trip). A pad heard this way stands in for
  that player's prediction (`gdl_net_final_pad` gives it for a frame that
  isn't final yet), so another joiner's moves show up about one hop sooner
  than through the host. The host's `T_MERGED` stays the only thing that
  makes a frame final, and rollback checks only final frames, so the drop
  and desync rules are the same: a hint that was wrong (the host dropped
  that player from that frame) costs one ordinary rollback. On a LAN the
  host's roster (`T_ROSTER`) gives each joiner's address as the host hears
  it; a joiner also follows another that sends from a new address. Online
  the roster gives each joiner's public and local addresses (as the
  server gave them to the host) and joiners punch to each other the way
  they punch to the host (docs/online.md); pads between joiners go only
  over a direct path, never through the server, and a pair that can't
  punch in 3 seconds sends none (the host's merged pads carry them, as
  before). In the lobby the same packet without pads goes every quarter
  second; each joiner reports its round trips to the others in `T_READY`
  and the roster passes them on, so the lobby's Details show each
  joiner's links to the others on its card ("P3 14 ms", online "P3 Direct
  14 ms" or "P3 via host"). At the end of a session each joiner logs
  `mesh: player N: ... its pads came before the merged pads for F frames`.
- **Time sync.** Game time stays exactly 34 ms a frame; only the real time
  each frame is held changes. Each merged packet tells the joiner how many
  frames ahead of need its pads reached the host; the joiner also counts
  how far ahead of need the merged pads reach it. Every 30 frames it moves
  its hold 1 or 2 ms shorter when the host has been waiting for it more
  than it waits for the host, longer the other way, until the two are
  about even. A console whose clock runs slow then no longer holds the
  host (and everyone) back.
- **Desyncs.** Every 30 frames each joiner sends the hash of its game state
  (src/game/statehash.c, the `all=` value of a GDL_STATEHASH line; the RNG
  seed, players, enemies and items) and the host compares it with its own
  for that frame. A difference is logged as `DESYNC at frame N` on the host
  and the joiner, and the joiner resyncs: it puts its game back to a
  checkpoint and runs the frames since again on the final pads
  (docs/rollback.md, "Resyncing"). When every joiner's game differs from
  the host's, the host resyncs its own. Only when that doesn't bring the
  hashes back together (or there is no checkpoint to go back to, as just
  after a load) does the session end as before: 90 frames later (by when
  every joiner has heard of it) every console writes every hashed field to
  `<user folder>/desync-<frame>-host.txt` or `-join.txt`, shows "The two
  games came apart" over the game and stops. Diffing two of those files
  names the field. `GDL_NET_RESYNC=0` ends the session at the first
  desync; `GDL_NET_DESYNC=log` only logs and plays on (for tests);
  `GDL_STATEHASH` and `GDL_STATEHASH_DUMP` around the frame give more, as
  in docs/statehash.md.
- **The session's log.** Every console keeps each final frame from the
  session's first (`src/platform/xdk/xapi/net_log.c`): the players in it
  and the pads that changed, a byte a frame when nobody presses anything,
  with the session's sim settings, difficulty and multiplayer mode at frame
  0. Every console plays the same game from the same pads, so the log is
  all a console needs to build the session's game again by running it,
  which is how a friend arriving late catches up (a memory image
  couldn't: each platform's build lays its memory out its own way, and PCs
  and Switches play together). `GDL_NET_LOG_OUT=<file>` writes it when the
  session ends; `GDL_NET_CATCHUP=<file>` plays one back without a network,
  unpaced, gameplay frames undrawn, with the session's sim settings from
  the log. A 6,000-frame, three-player session's log is 7.7 KB and plays
  back in about 4 s on the PC, its state hashes matching the host's; 53,000
  frames (30 minutes) of four-player soak play take 39 s undrawn.
- **Leaving.** A console that leaves (BACK and START held, the window
  closed, `GDL_NET_LEAVE_AT`) says `T_BYE` with a reason (left, the host
  ended the game, a desync, the lobby cancelled), three times a few
  milliseconds apart. The host drops a joiner that left from the next
  frame on, at the same frame everywhere (the merged pads' port mask says
  so), and plays on. A host that leaves with players in its game says
  `T_BYE` "handed over" and the others go on with a new host (Host
  migration, below); with nobody to hand over to, or with the mesh off,
  joiners of a host that left show "The host ended the game". A console
  that just goes quiet is dropped at the timeout instead;
  one the host dropped that is heard from again gets `T_BYE` "dropped"
  (once a second) and shows "Connection lost" at once, as it does at its
  own timeout.
- **Back to the start screen.** The game can't go back to its first frame
  in place (the decomp keeps its state in globals and on its own heap), so
  a console that is out of a session starts the game again
  (src/game/net_title.c): the socket closes and the room is left first,
  then the PC starts a new gdl.exe with the same command line and exits,
  and the Switch has the loader start this gdl.nro again (`envSetNextLoad`;
  a loader that can't closes the game as before), and Android starts the
  app again in a new process (docs/android.md, "Back to the start screen
  after netplay"). The next run gets
  `GDL_NET=off` (the start screen, not the lobby again), the player's own
  `GDL_USER_DIR` back (from older builds, where a joiner played from
  `<user>/netplay/`), the last
  room's code for Join online to fill in (`GDL_NET_LAST_ROOM`), and
  `GDL_RESTARTED=1`, so `GDL_LOG` goes on in the same file. Nothing of the
  game or the session is left over. Runs without a start screen (headless,
  `GDL_FRAMES`, `[net] start_screen = 0`) exit as before, unless
  `GDL_NET_THEN` says what the next run does (tests, below).
- **Rejoining** (net.c, the "Rejoining" section; one place for all of it,
  so drop-in can later go there). A host that ends a game sends `T_BYE`
  "lobby" and starts again straight into its lobby: online with
  `GDL_NET_KEEP_ROOM=code:handle:key`, where a keepalive from its new
  socket moves it on the server (with its new local address) and the room
  and its code stay; on a LAN on the same port with
  `GDL_NET_KEEP_SEATS=ip,ip,ip`. Its joiners say "The host is back in its
  lobby". A joiner that left or was dropped keeps its place for its
  address for five minutes: online the host tells the server (`S_DROP`,
  docs/online.md) and a JOIN from that address gets that place back; on a
  LAN the host picks it for that address itself. A kept place is only a
  preference: when no other is free, a newcomer takes it. In the host's
  lobby a joiner silent for the `[net] timeout` is let go the same way. A
  console that says hello to a host that is mid-game (its T_FIND gets
  T_HERE as in the lobby) joins the game under way (next), or when it
  can't gets `T_REJECT` "playing" and shows "The game has already
  started".
- **Joining mid-game** (net.c, "Joining mid-game"; protocol 6). The host
  welcomes a mid-game hello as in the lobby (the same build, sim settings,
  closed and full checks) into a seat no player has had in this session:
  online the room's place for it, if it is one. A seat whose player left
  stays empty for anyone new, because the session's log would write that
  player's saves over the new one's on the console catching up. Online, a
  player dropped by the timeout gets its own seat back (net_resume.h): every
  lobby hello carries a random 16-byte token, kept per room in the joiner's
  user folder (`rejoin-<room>.dat`), and a mid-game hello with the seat's
  token within five minutes of the drop reclaims it. A deliberate leave, a
  reclaim or a new session closes that window, and only the host that
  dropped the player knows it. `tools/scripts/net_reclaim.py` tests it. A
  joining console sends its characters
  (`T_CHARS`), then gets the saves the session started with plus the
  characters of every player who joined mid-game since (`T_BLOB`), and
  `T_LATE`: the session's first delay and players, the start saves' hash,
  rollback, difficulty and mode. It boots and plays the session's log
  from frame 0 as it comes (`T_LOG` chunks, answered by `T_LOGACK` with
  the bytes it has, the frame it plays and its last final frame),
  unpaced, silent (`gdl_audio_mute`) and undrawn in gameplay. Meanwhile
  the host sends its characters to every other joiner (`T_SEATRECS`,
  `T_SEATACK`). Each console, the host included, puts them in its saves
  as they arrive: nobody can read that seat's saves before its first
  frame, so the moment doesn't matter. Once its game is within 120 frames
  of the final ones and every joiner has its characters, the host picks
  the frame it joins at, 30 frames past the last final one plus the delay
  (`T_LATEGO`, resent until its first pads come). From there its port is
  in the merged pads (`Peer.join_frame`), and the frames it still lacks
  come in `T_MERGED` as any joiner's do. It runs unpaced until it reaches
  the final frames, then at the session's pace. Its log carries on from
  frame 0, so it could hand the game to the next one too. An older build
  gets the protocol refusal. `GDL_NET_LATE=0` refuses as before.
  Once it plays, the host pings it as the lobby does (20 `T_PING`s 100 ms
  apart, or 6 seconds) and picks the delay again from every player's round
  trip, as at the start (`repick_check`). A higher one goes in as a raise
  does (every `T_MERGED` carries it and its frame, so every console starts
  it at the same frame; the log says `a player joined: the delay goes to N
  frames at frame F`); a lower one is left, since the delay never goes
  down mid-session. Only a delay from the pings, and not with
  `GDL_NET_RAISE=0`. Checked through badnet with the first joiner straight
  to the host (delay 2) and a late one at a 150 ms round trip: raised to 4
  at the same frame on all three consoles, which MATCHed (the one-console
  reference, made at the first delay, can't).
- **Room settings** (Playing, above). The host keeps them in `room_set`;
  `T_ROSTER` ends with them (`NETW_ROOM_BYTES`: a serial, the flags, the
  most players, the difficulty, the shots and the name), and each change
  goes up the serial. A joiner's `T_READY` carries the serial it saw, and
  the host counts a ready for an older serial as not ready, so a start
  can't race a change. `T_START` carries the difficulty and shots; from
  then on they are the session's (`gdl_net_session_prefs`). The most
  players and Closed are checked on a hello (`T_REJECT` "full", or
  "locked", 7); online the server checks them too (docs/online.md).
- **Each player's own characters** (`src/platform/xdk/xapi/savestore.c`,
  `charrec.c`, `include/gdl_charrec.h`). A character crosses the network
  only as a fixed-size record: a 16-byte header (`GDLC`, version, seat,
  slot, size, FNV-1a of the body) and the game's own save record, the
  10,868-byte `P_SAVE` (numbers, flags and an 8-byte name; no pointers,
  paths or files). When the host lets a joiner in, the joiner reads its
  own saves (each one the game would load: its signature matches) and
  sends up to eight records, most recently saved first, in `T_CHARS`
  chunks (`T_CHARSACK` answers); the host's Start waits for them (15 s at
  most, then that player has none). At the start the host makes the set
  (`GDLS` version 2: the options, then every player's records, each with
  its seat and the save slot it came from; up to 32, about 350 KB) and
  sends it as `T_BLOB` chunks, as before. A console from before version 2
  refuses the set (netplay off), as it would another game version.
  Every console, the host too, checks every field of every record and of
  the options with the same clamp (`gdl_char_clamp`, `gdl_prefs_clamp`):
  each value the game uses as an index or count is held to its array
  (class 0 to 15 and unlocked, colour 0 to 3, powerups 0 to 32, control
  scheme 0 to 3, difficulty 0 to 2), the game's own limits hold (gold
  99,999, health 9,999, potions and keys 9, stat bonuses 999,
  experience and kill counts eight digits), the name keeps printable
  ASCII, and NaN, infinite or denormal floats become 0. Flags (shards,
  runes, legend items, level progress, help) stay as they are: the game
  only tests their bits. The clamp is integer work and float compares, so
  every platform makes the same bytes, and a record the game wrote passes
  unchanged (`xapi_charrec` fuzzes it). A console refuses a set (netplay
  off) that isn't whole, that gives its player anything but its own
  characters exactly as it sent them, each in the slot it came from, or
  that leaves one of them out (that slot would look Empty, and a new
  character saved there would go over it on the disk). In the session the
  game's `T:\` and `U:\` are that set, in memory (at most 128 files of
  64 KB), with a `U:\` for each player: finding, loading, saving and
  deleting work as on the disk, and a delete stays in the session.
  Character select (`src/game/patches.txt`: `PlayerLoadSaveFile`,
  `PlayerWriteSaveFile`, `setup_file_entries`) says whose `U:\` the store
  serves (`gdl_store_view`) around each player's list, load and save, and
  puts it back to the host's; a rollback barrier that goes back puts it
  back too. The game keeps one save list (`all_dirs`) with the menus
  pointing at its names, so in a session each player's list is read from
  empty into it and the names are kept per player (`gdl_store_list_name`);
  whether the player's slot holds a save comes from the store
  (`gdl_store_slot_level`), and two players may use the same slot number.
  A save in this console's own player's `U:\` is written to the same slot
  on its disk (crash-safe, as every save), unless that slot came Empty and
  a save has turned up there since (it then stays in the session); other
  players' saves stay in memory, and the host's options are saved by the
  host only. Every console holds every player's slots and sets the same
  `U:\` for the same player, so all decide the same, and a save is a
  rollback barrier as before. What a player can still do: bring a
  character edited up to the game's limits. What no one can: put a file, a
  path or anything but these values on another console, or save over
  another player's character.
- **Sim settings** (`src/platform/xdk/xapi/net_sim.c`). Each console
  works out a short text of the settings that change what the game
  computes, `movies=skip;start_wave=off;no_damage=0;video=1`, and logs it
  ("sim settings"); the session's goes into each line of
  `netplay-stats.txt`. A joiner sends its own in `T_HELLO`, after the
  build. Each key is the host's or must match: `movies` is the host's (it
  comes back in `T_WELCOME`, and `src/platform/movie/play.c` follows it);
  for the others the host answers a different value with `T_REJECT`
  "setting" (6) and `NAME=host's value`. Audited and left out, because the
  session already makes them the same or they change nothing the game
  computes: the decomp's tables (built in, checked against the XBE's
  SHA-1 at start), the build (the hello's build check), the saves and so
  the difficulty and characters (the session's set, above), the game's 4:3
  view tests (`GDL_WIDE_VIEW` is off in a session), 60 fps in-between
  frames, HD textures, the filter, aspect, volume, buttons and pad scripts
  (pads are the session's), and the boot path's `GDL_WARP` and `GDL_GOD`
  (gdlboot.exe can't take part). The game files on the disc beyond the XBE
  aren't compared: a changed disc would show as a desync.
- **Firewalls.** The host listens on its UDP port. A joiner never binds a
  port of its own before its first send, so a joiner's firewall lets the
  host's replies in. Since the mesh and host migration, joiners also hear
  from each other and a joiner can become the host, so Windows Firewall may
  ask once when a PC hosts or joins a LAN or online game; allow it on
  private networks.

## Quick chat

Five fixed phrases (`src/platform/xdk/xapi/net_chat.c`), never free text,
so nothing a stranger reads was typed by a player. A message is `T_CHAT`
(net_wire.h) with three bytes after the header: the game port of the
player who said it, that player's serial for it and the phrase (0-4). It
stays outside the game: the combo's buttons come out of this console's
pad before the pad goes into a frame (`local_pad`), so every console
plays the same pads with or without chat, and the message touches no
frame, pad, state hash, saved state or rollback slot. A console that
misses one plays on the same.

- **Paths.** The sender sends each message three times, 100 ms apart, to
  the host and, through the mesh, to every joiner it has a direct path to.
  The host passes each copy it hears on to every other joiner as its own
  packet. Online the host's links go direct or through the relay as the
  pads do, so a message reaches every console by the host whatever the
  paths are. A console shows a message once: a copy, or the same message
  by the other path, is dropped by its (port, serial) for five seconds.
- **Checks.** A joiner's message counts only for its own port; a packet
  with another session key, a port past 3 or a phrase past 4 is dropped.
  A player says one at most every 1.5 s.
- **Older builds.** Builds before quick chat drop a type they don't know
  (the host's session loop takes only `T_INPUT` from a joiner, a joiner's
  only `T_MERGED`, `T_PING`, `T_BYE` and the mesh's and migration's own),
  so `T_CHAT` needed no new protocol number. In practice they never meet:
  every console needs the same build (the hello's build check).
- **Drawing.** `src/game/quick_chat.c` keeps the last three and draws them
  in the game's text pass (`MBRenderText`, through `src/game/patches.txt`)
  after the game's own text, glyph by glyph to `DrawBlit` from a blit of
  its own, in the menu font. Only frames that are drawn draw them (a
  rollback's replays draw nothing), and nothing goes into the game's
  message list, which is game state. It reads the fonts' letter tables
  and the player's name and colour; it writes nothing of the game's.
- **Tests.** `xapi_net` checks the combos (and that the buttons stay out
  of the pad), the F keys, the rate limit, the bytes and the copies.
  `GDL_NET_CHAT_AT=frame:phrase[,frame:phrase...]` makes a console say
  those as if from its pad; ci.py's `chat_check` runs three consoles each
  saying one, wants every phrase shown once on each, and compares the state
  hashes with each other and with a one-console run with no chat.

## Host migration

Since protocol 5 the game goes on when its host leaves or goes quiet
(src/platform/xdk/xapi/net.c, "Host migration"; it needs the mesh, so a
rollback session; `GDL_NET_MESH=0` turns both off).

1. **Trigger.** The host says `T_BYE` "handed over" (BACK and START, the
   window closed, `GDL_NET_LEAVE_AT`), or a joiner hears nothing from it
   for 3 seconds. Each joiner that finds the host gone says so to the
   others (`T_MIGRATE` VOTE, every 100 ms, over the mesh's addresses;
   online straight where a punch made a direct path, else through the
   server). A joiner heard from lately that hasn't voted still hears the
   host, and nobody takes over while it does. A vote not said again for a
   second is withdrawn. A joiner that hears the host again before anyone
   took its place (a slow start, a short cut) calls its takeover off,
   its own claim short of answers too ("the host is back: no new host
   after all"), so a later takeover or handover finds every player still
   in.
2. **Claim.** The lowest-numbered player left claims the host's place with
   the next term number (CLAIM) and its last final frame.
3. **Catch up.** Each answers (ACK) with its last final frame and the merged
   frames past the claimant's: merged pads are the same everywhere, so
   whoever got furthest fills the gap (the ring keeps 256 frames).
4. **Quorum.** The claimant goes on only with the answers of more than half
   of the players left (on a tie, the half with the lowest-numbered one),
   so a network split never makes two games; a smaller part waits for the
   timeout. A claimant that goes quiet isn't chosen again but still counts.
5. **Take over.** The claimant is the host from S, the frame after the last
   final one any of them had. The old host, and a joiner that didn't
   answer within 2 seconds, are out from S, as a joiner the host drops is:
   the new host's merged pads leave their ports out from S, so every
   console runs the same frames. Its `T_MERGED` carry the term (in the
   raise byte's top half); a joiner that hears one with a newer term from
   another joiner takes that one as its host, the ack in it saying which of
   its pads to send again. Port presence changes only through those merged
   pads.
6. **The old host.** The new host sends it `T_BYE` "dropped" once a second
   for two minutes; an old host that comes back (a long cut) stops with
   "Connection lost", whether or not it had dropped the others itself.
7. **Online.** The new host sends PROMOTE (control version 2) and the
   server moves the room's host there (docs/online.md, "Host migration").
   With a version 1 server the takeover still runs over direct paths, but
   the room can't move: links through the server end with the old host.
   Back in its lobby after the game, a new host keeps the room and its code
   (`GDL_NET_KEEP_ROOM=code:handle:key:place`).

Everyone sees "The host left. Player N is the host now." (the new host:
"You are the host now.") for a few seconds. A host alone with nobody to
hand to ends as before, and a survivor left with nobody plays on alone
until it leaves.

**Best connection hosts** (the room setting, off by default; host only).
In a game the host pings each joiner once a second and each joiner reports
its round trips to the others in `T_INPUT`. When a player's worst round
trip to the others is at least 20 ms lower than the host's, and stays so
for 30 seconds of game time (882 frames), the host hands its place over at the next lockstep moment
(a frame that may not run ahead, such as a menu, or rollback's barrier at a
load, where every console waits for the real pads anyway; a level started
straight into play has only the barrier), at most once a stretch: it merges
nothing past its last final frame and says
`T_MIGRATE` HANDOFF; the chosen player, once it has every merged frame up
to there, is the host from the next one, and nobody is dropped. Its first
merged pads turn the old host into a joiner, which plays on; the others
follow as after a takeover (a joiner that heard the HANDOFF puts nobody
out, even mid-takeover). The old host merges nothing from the moment those
pads come: frames from S are the new host's alone. Merged pads it sent
before (it resends every 8 ms at the barrier) are an older term, which
the new host ignores. A joiner given a frame it has final, merged
otherwise, says "the merged history forked". Online only to a player the host has a direct
path to (PROMOTE takes the old host out of the server's room, so its
relayed links end). Everyone sees "Player N is the host now (better
connection)".

**Known dependency.** A port that leaves at S is predicted present on
frames run ahead of the merged pads, and that isn't counted as a
misprediction yet (rollback's presence fix). Most takeovers match; one
relayed-only online run with no peer pads came apart 34 frames after S
(the seed only). The fix belongs to rollback.c, not here.

## Session stats

Every session leaves a line in `netplay-stats.txt` in the user folder when
it ends (the console leaves, the host ends the game, or a desync stops it),
without `GDL_LOG`:

- the PC (gdl.exe, pc64): `%APPDATA%\gdl-port\gdl\netplay-stats.txt`;
- the Switch (gdl.nro): `sdmc:/switch/gdl/user/netplay-stats.txt`.

One line a session, on both the host and each joiner, added to the end
(the file starts again past 256 KB). A session cut short by a crash or by
closing the software from the HOME menu may leave none. For example:

```text
2026-11-26 21:40 <build> host: 5400 frames (185 s), delay 4 (auto) (raised), round trip 6 ms; waits 21 (3 over a frame, 546 ms in all, longest 118 ms); frame gaps p50 34 ms, p99 35 ms, longest 152 ms, 17 over 50 ms; time sync +0..+0 us; sound ran dry 5
```

- the date and time, the build (both consoles need the same), host or
  joiner;
- frames played and their real time;
- the delay at the end, `(auto)` when it came from the pings, `(raised)`
  when the host raised it (above); a joiner says `(the host's)`;
- the round trip the host measured in the lobby (worst joiner);
- waits: frames that waited over 1 ms for pads, how many of them over a
  frame (34 ms), their total and the longest: this is the jitter a player
  feels;
- frame gaps: the real time between frames, median and 99th percentile
  (34 ms when nothing waits), the longest, and how many were over 50 ms;
- the time sync's range of hold corrections;
- how often the sound ran dry (the audio cushion emptied).

The same line goes to the log as `session stats`, with a `stats so far`
line every 900 frames (30 s). To report a jittery session, send the last
line of each console's file, with what happened and when.

The game builds' frame end now also pumps the window's events
(`gdl_platform_end_frame_polls`): the game's own loop never called
`gdl_platform_poll`, so live pads, the keyboard, HOME handling and closing
the window didn't reach the port in `gdl.exe` and `gdl.nro`.

## Checking it headless

Two pc64 runs on one PC, with pad scripts for each console's player, and a
one-console reference run of the same pads:

```powershell
python tools/scripts/net_ref_pad.py --delay 2 tools/scripts/four_players_pad.txt tools/scripts/net_join_pad.txt > ref_pad.txt
```

Common settings for all three: `GDL_HEADLESS=1`, `GDL_DISC_DIR`, an empty
`GDL_USER_DIR` each, `GDL_STUBS=continue`, `GDL_STATEHASH=statehash.txt`,
`GDL_FRAMES=6000`, `GDL_NET_BIND=127.0.0.1`. Then:

- host: `GDL_NET=host`, `GDL_NET_PLAYERS=2`, `GDL_NET_PACE=0`,
  `GDL_PAD_SCRIPT=tools/scripts/four_players_pad.txt` (it plays its port 0);
- joiner: `GDL_NET=join`, `GDL_NET_ADDRESS=127.0.0.1`, `GDL_NET_PACE=0`,
  `GDL_PAD_SCRIPT=tools/scripts/net_join_pad.txt`;
- reference: `GDL_FRAME_US=34000`, `GDL_WAITS_FREE=1`,
  `GDL_PAD_SCRIPT=ref_pad.txt`, and the session's test settings (the
  host's `GDL_START_WAVE`, `GDL_NO_DAMAGE`, `GDL_MOVIES`).

`GDL_WAITS_FREE=1` matters: in a session the sound side's waits take no
game time (timer.c), and without it the reference's own sound-bank loads
turn its mixer's timing into ticks. The main loop seeds `rand` from the
tick count each frame, so the reference's seed left the session's at the
first such load (frame 803 with the default pads, 2026-11-28) and the
reference didn't even repeat itself run to run.

`statehash_diff.py` on any two of the three files says `MATCH`.

`tools/scripts/netrun.py <name>` does all of it (LAN or `--online`, one to
three joiners, `--pad <script>` once per console in order to give every
joiner its own player's pads instead of idling joiners 2 and 3, `--proxy
"<badnet args>"`, extra settings per console), runs
the reference at the delay the host picked, with free waits and the sim
settings the host logged, and prints the comparisons and
the session's net lines; output in `scratch/runs/<name>/`. With
`[net] delay` on auto, a reference needs that delay: the host logs it as
`delay N frames`.

On the Switch the same settings go after the NRO on nxlink's command line,
with the pad script copied to `sdmc:/switch/gdl/`. A joiner on another machine
leaves out `GDL_NET_BIND` and sets `GDL_NET_ADDRESS` to the host's address.
Only the host compares state hashes and counts the matches; a joiner logs
a desync when the host reports one.

### A bad network

`tools/scripts/badnet.py` is a UDP proxy for these tests: the joiner sends
to it as if it were the host, and it passes each console's packets on from
a port of its own, both ways, with latency, jitter, loss, duplicates,
reordering, timed outages and NAT-style port changes, all seeded:

```powershell
python tools/scripts/badnet.py --listen 127.0.0.1:47475 --to 127.0.0.1:47474 --rtt 100 --loss 5 --jitter 5 --dup 1 --reorder 2 --rebind 30 --outage 60:5 --stats badnet.json
```

Then the joiner sets `GDL_NET_ADDRESS=127.0.0.1:47475`. It prints its
counts every 10 seconds (the largest datagram each way included) and
writes them to `--stats` every second.

`--wifi` models a home Wi-Fi link on top of `--rtt`: 15% of packets
5 to 40 ms late, busy bursts 10 to 40 ms longer every ~6 s, and a 100 to
200 ms stall every ~15 s, all delivered in order (`--spike-pct`,
`--burst-every`, `--stall-every`, `--stall-ms` change them; `--calm S`
keeps the first S seconds quiet, as a lobby's pings would see them).

badnet.py used to time with `time.monotonic`, which ticks every 15.6 ms on
Windows and added about 20 ms to every round trip through it (a UDP echo
at `--rtt 4`: 25 ms, now 5.5 ms). It uses `perf_counter`,
`timeBeginPeriod(1)` and short sleeps now; badnet numbers in the Results
before 2026-11-26's jitter rows ran 20 to 25 ms high.

### Soak

`tools/scripts/gen_net_soak_pad.py` turns a console's route script into
hours of seeded walking, attacks and magic, held 60 to 300 frames at a time
so the script stays short. 212,000 frames are two hours at 34 ms a frame:

```powershell
python tools/scripts/gen_net_soak_pad.py --route tools/scripts/four_players_pad.txt --until 2150 --seed 1 --frames 212000 --out host_soak.txt
python tools/scripts/gen_net_soak_pad.py --route tools/scripts/net_join_pad.txt --until 1960 --seed 2 --frames 212000 --out join_soak.txt
```

Run them as above with `GDL_FRAMES=212000` and `GDL_STATEHASH_EVERY=300`;
with `GDL_NET_PACE=0` it takes about six minutes on the PC, without it the
two hours.

### Stress test

`tools/scripts/netstress.py` hunts desyncs with many short seeded trials.
Everything about a trial comes from one integer seed:

- the kind: a LAN session of pc64 consoles (70%), or one process with the
  rollback simulator (`GDL_ROLLBACK_SIM=L:J`, L 1-6, J 0-3) against the
  same pads without rollback;
- 2 to 4 players, a level from all 60 (`GDL_START_WAVE`, A1 to K5 and the
  secret levels), 1,500 to 3,000 frames of play after the route in;
- the network, through `tools/scripts/meshnet.py`: every link its own
  (host to each joiner, and each joiner pair for the mesh's peer pads),
  one-way delay 0-80 ms, jitter, loss, duplicates, reordering, or a
  joiner pair blocked (it lives on the host's merged pads); with `--wifi`
  (a tenth of the links) a badnet.py per joiner instead; the mesh off
  (`GDL_NET_MESH=0`) in a fifth of the trials;
- online in a fifth of the LAN-kind trials: a local gdl-relay
  (`--relay`, built from `server/`; without it those trials run as LAN),
  each console's link to it through badnet.py, and each console's paths
  punched, relayed only (`GDL_NET_RELAY_ONLY=1`) or never punched
  (`GDL_NET_DROP_PUNCH=1`, the 3 s fallback), mixed between consoles;
- events in a third of them, one or two: a console (the host or a joiner)
  leaves (`GDL_NET_LEAVE_AT`) or goes silent (`GDL_NET_CUT`) for a blip
  under 2 s, 2-3 s, or 3-8 s (past the link-lost 2 s and a host
  migration's 3 s);
- host migration (Host migration, above) in some: the host quits with
  BACK and START held in its pad script, or, with three or four players,
  the host leaves and then player 2 (who took its place) leaves or goes
  quiet: a second migration; Best connection hosts on in some
  (`GDL_NET_BEST_HOST=1`, the host counting its link to the last player
  40-120 ms slower with `GDL_NET_BEST_TEST`, `GDL_NET_BEST_HOLD` 3-6 s,
  and the host's pause menu every 400-700 frames), half of those in a
  secret level, whose timer's end loads the map screen (the handover waits
  for a lockstep frame); the mesh on in all of these;
- each console's rollback window, 2 or 4 (a Switch's among PCs'); paced or
  not; the delay fixed after the start (`GDL_NET_RAISE=0`) in four trials
  of five, so the one-console reference (net_ref_pad.py at the host's
  delay, `GDL_WAITS_FREE=1`) still holds;
- each player's pads: the four-player route in (another class sometimes),
  then walking, attacks, magic, the turbo attack, blocks, X, BLACK, WHITE,
  the triggers, BACK and the pause menu (START, then B twice: START doesn't
  close it), biased to keep moving; a quarter of the players change pads
  every few frames, which is what predictions get wrong.

Every console logs each frame's hash (`GDL_STATEHASH_EVERY=1`; with
rollback the last line for a frame is its final state), the pads rollback
used (`GDL_ROLLBACK_PADLOG=1`) and plays on after a desync
(`GDL_NET_DESYNC=log`, which still writes the desync reports). The final
hashes are compared between every two consoles and with the reference, up
to 60 frames before the earlier one's end (a console that left or crashed
ends early). Each console's drops (`player N ... (from frame S on)`) must
agree: consoles that drop a player at different frames are a split. The
reference pulls a dropped player's pad out at S (`UNPLUG`) and plays
nothing of theirs after it, and a console that dropped out is compared
only before its S. After a migration the players still in must end on
the same term (the `term N` of their logs); the new host's `player N is
out from frame S` counts as a drop. A console that crashes or hangs is
tagged CRASH or HANG; a frame that waited more than 6 s past the trial's
own cuts, STALL; a player dropped with nothing happening to it, DROPPED;
all triaged. The known rollback jitter bug is tagged by its signature
and not triaged: KNOWN-JITTER (a `can't go back before frame N` line, a
remote player first). Before #288 a split after a player dropped out was
the presence bug; since, it is NEW, noted "after a player dropped out".
`--trial <trial.json>` runs a saved trial exactly, since a
seed's draws change as the harness grows. Its UDP ports are in 60000-64899, apart from netrun.py's and
lobbyrun.py's; the games run below normal priority, at most `--jobs` (a
third of the cores) at once.

A split leaves `scratch/netstress/<seed>/`: `trial.json`, `repro.md` (the
rerun command, the conditions, the first frame apart and the parts that
went first, the consoles off the reference, the first pad that differs
and the first fields apart from the desync reports, or for the simulator
from a `GDL_STATEHASH_DUMP` of that frame), the pads, each console's
`env.json`, log and hashes, and `triage/`: the trial again with jitter 0
(same delays), with no loss, duplicates or reordering, with two players
and with no network sim, each kept only if it still splits. A split that
needs jitter, goes away at the same fixed delay and starts in a player the
wrong console only predicts is tagged LIKELY-KNOWN (the G3 jitter split
under `GDL_ROLLBACK_SIM=3:1`, docs/rollback.md); anything else NEW.

```powershell
python tools/scripts/netstress.py --smoke                        # 3 fixed short trials, about a minute
python tools/scripts/netstress.py --seed 1234                    # one trial again
python tools/scripts/netstress.py --trials 300 --first 1000 --hours 2
python tools/scripts/netstress.py --trials 50 --first 5000 --control   # LAN with no network sim
python tools/scripts/netstress.py --seed 1234 --set sim_jitter=0  # narrow one by hand
python tools/scripts/netstress.py --seed 1234 --env GDL_STATEHASH_DUMP=1550:1560   # fields, every console
```

`scratch/netstress/results.jsonl` has a line per trial. The smoke run
isn't in ci.py: ci.py's state step already runs a rollback session at
100 ms, and a LAN trial's timing isn't repeatable, so a stress split
belongs in a report, not a red build.

Campaigns (pc64 on the PC, 8 game processes at once, below normal
priority):

| Date | Build | Trials | Result |
| --- | --- | --- | --- |
| 2026-11-28 | main 1da6a92 | 68 (48 LAN through badnet, 20 simulator; 2-4 players, 41 levels) | 67 matched. One NEW: with rollback, a secret level's timer end crashed with 3-4 players (MBSetRomTexture, fread_s on a closed file), never without rollback; fixed by #280. |
| 2026-12-03 | main c375adb (#288) | 282: 236 seeded (126 LAN, 35 online through a local relay with direct, relayed and punch-fail paths, 75 simulator; 98 with 2 players, 94 with 3, 90 with 4; all 60 levels; 99 with leaves, cuts or quits, 48 with a host migration, 34 host quits, 49 Best connection hosts, 36 with the mesh off), and 46 LAN with no network sim | All 282 matched: no split, crash, hang, stall or player dropped unasked. The leave splits #288 fixed (seeds 1, 2036, 7000, 7003, 7040) matched 21 runs of 21. Best connection hosts never handed over (a candidate held, no lockstep frame came in host_frame; fixed by #291 and #293). |
| 2026-12-03 | the same | 12 trials: 3 players in S3, 4,500 frames, 6 straight, 6 with jitter | 10 matched; seeds 30002 and 30003 (straight) split at 2,381 and 2,688 with a console a frame off, 1 run in 3 (the sound queue across a snapshot: fixed by #292). |
| 2026-12-03 | main 08f40ce (#292, #293) | 46 in S3, 3 players, 4,500 frames: 30002 and 30003 again (6 each, 4 more of 30002), 24 new (8 straight, 8 jitter, 4 online all relayed, 4 Best connection hosts), 2 of the Best-hosts S3 case | All 46 matched. Every Best-hosts trial handed the host's place over at the load (frames 316-321) and matched. |

## Results

| Date | Run | Result |
| --- | --- | --- |
| 2026-11-21 | pc64 host and pc64 joiner on one PC, 6,000 frames, player 2 joining in the Tower from the second console | Host, joiner and the one-console reference MATCH at all 200 lines; the host logged 179 state checks matched. |
| 2026-11-21 | The same, the joiner with `GDL_START_WAVE=0x100` (a different game) | `DESYNC at frame 810` on both; with `GDL_NET_DESYNC=stop` the joiner exits 4. |
| 2026-11-21 | The joiner stops at frame 1,500 | The host logs `player 2 left at frame 1501` and plays on. |
| 2026-11-21 | The host with a save (2 files, 11 KB) | The joiner gets both files and the runs MATCH. |
| 2026-11-21 | Paced, 300 frames | 10.8 s with start-up: 34 ms a frame. |
| 2026-11-21 | The Switch (gdl.nro, hardware) hosting over Wi-Fi, a pc64 joiner on the PC as player 2, 6,000 frames, delay 2, paced | MATCH at frames 30 to 6,000; both reached 6,000 in about 206 s, no desync, 6 `state checks matched` lines on the Switch. The host's save sync wasn't exercised (its user folder was empty). |
| 2026-11-21 | Soak: two pc64 consoles, two hours of play (212,000 frames), unpaced, the joiner with a save of its own | MATCH at all 706 lines; the host logged 7,049 state checks matched and no desync, 375 s. The joiner's own save files were byte for byte unchanged. The play never reached a point where the game saves, so neither side wrote a save. |
| 2026-11-26 | Protocol 2, pc64 host and joiner, 6,000 frames, unpaced | MATCH host, joiner and reference. Largest datagrams: pads 90 bytes, merged pads 140. |
| 2026-11-26 | The same through badnet.py: 100 ms round trip, ±5 ms jitter, 5% loss each way | MATCH all three; about 1,300 datagrams lost each way; 237 s unpaced (the round trip is longer than the 2-frame delay). |
| 2026-11-26 | Through badnet.py with 1% duplicates, 2% reordered, the joiner moved to a new port at 30 s and 5 s with nothing getting through at 60 s, the host with 52 KB of saves | MATCH all three. The host followed the new port; both showed "Waiting for ..." at frame 1,443, logged the link lost, then back. Save chunks 1,025 bytes. |
| 2026-11-26 | A protocol 1 joiner (a script) | The host answered in protocol 1 (T_HERE, then T_REJECT "another build") and logged it; a protocol 2 packet with a wrong key got no answer. |
| 2026-11-26 | The joiner exits at frame 1,500 | The host logs `player 2 left: the player left (from frame 1503 on)` and plays on to 3,000. |
| 2026-11-26 | Paced, delay 4, the joiner's clock 0.7 ms a frame slow (`GDL_NET_SKEW_US=700`), 1,800 frames | Without the time sync its pads reached the host 0.9 frames late on average (the host waited every frame), 64.9 s; with it they arrived 1.2 to 2.5 frames early, 63.9 s. MATCH both. |
| 2026-11-26 | The delay from the pings (`tools/scripts/netrun.py`), pc64 host and joiner, 3,000 frames, unpaced | Straight on one PC: round trip 0.2 ms, delay 2. Through badnet.py at `--rtt 50`, `100` and `200` (±5 ms jitter, 2% loss): the host measured 73, 131 and 224 ms (badnet adds about 25 ms on Windows, one 15.6 ms timer tick each way: a plain UDP echo through it at `--rtt 100` measures 132 ms at the 90th percentile too) and picked 4, 6 and 8 frames. Host, joiner and the one-console reference at that delay MATCH in all four. |
| 2026-11-26 | `GDL_NET_REBIND` (a new socket, as after the Switch wakes) on the joiner at frame 1,500 and the host at 2,500, 4,000 frames | The host followed the joiner's new port; MATCH all three. |
| 2026-11-26 | Both lobbies busy 20 ms a pass (`GDL_NET_LOBBY_BUSY_MS=20`), straight and through badnet at `--rtt 100` | 0.3 ms and 131.5 ms, as without the busy lobbies (0.2 and 131); none of the 20 samples was read at once, so all were corrected. Delay 2 and 6, MATCH all three. |
| 2026-11-26 | pc64 host and the Switch Lite joiner over Wi-Fi | The host counted 386 "state checks matched" by frame 5,400, where 180 were due: a late or doubled T_INPUT brought an older hash again and was checked again. Only a newer hash is checked now. |
| 2026-11-26 | Jitter: pc64 host and joiner, paced, 5,400 frames (185 s), badnet `--rtt 4 --wifi` with a quiet 12 s lobby, the joiner `GDL_NET_BEAT_US=4500` (the Switch's 30/60 Hz beat), seed 3; waits from the `session stats` lines | Before (auto picks 2, no raise): host 119 waits, 2,565 ms in all; joiner 37, 1,642 ms. A fixed delay 3: host 17, 727 ms; joiner 19, 891 ms. With the raise (2, 3 at frame 429, 4 at 1,563): host 21, 546 ms; joiner 25, 602 ms. MATCH in all. |
| 2026-11-26 | The same, seed 5 | Before: host 35 waits, 1,194 ms; joiner 38, 1,215 ms. With the raise (2, 3 at 1,546, 4 at 4,404): host 34, 685 ms; joiner 25, 535 ms. MATCH. The waits left at delay 4 are the 100 to 200 ms stalls themselves. Time sync stayed within ±1 ms. |
| 2026-11-26 | A clean link (badnet without `--wifi`, the beat on) | No waits; the delay stays where the pings put it. |
| 2026-11-21 | Soak: the Switch hosting the same pads, a pc64 joiner, an hour of play | `DESYNC at frame 3390`: only one item, a pickup, differed (the RNG, players and enemies stayed the same). PowerupGot (items.40.c) picks the pickup's countdown by `item->opener == -1`, and `opener` is a plain `char`: -1 on the PC, 255 on the Switch's arm64, where `char` is unsigned, so the Switch counted from 15 instead of 8. The Switch build now takes `-fsigned-char`, as the Xbox's compiler had it. |
| 2026-11-27 | Four pc64 consoles on one PC, each playing its own player (`netrun.py --pad` x4), `GDL_START_WAVE=0x200`, `GDL_NO_DAMAGE=1`, delay 2, unpaced: four heroes fighting from frame 1,260 | Before: `DESYNC at frame 1290` in every run, only the seed different, on a different console each run (release/beta-1 the same). Particles in `MBDrawPsys` drew `rand()` on some consoles and not others: a missile's FX node flags held host pointer bits (`0x200000` stops a particle system's emission). switch_stubs.py had sized `WeapHoldFxTree` (`T *x[4][5]`) by its first dimension, 0x50 bytes, and players 3 and 4's rows overran `PlayerMissileTreeInfo` behind it; with ASLR the bits differ per process. Now every dimension counts (`FamiliarTree` and `shop_bg` grew too). After: 20,000 frames (11 minutes of play) in B1, A1 and C1 with three pad seeds, all four consoles MATCH at all 667 lines, 1,977 to 1,980 state checks matched, no desync; three consoles (1,320 checks) and two (659) MATCH too. |
| 2026-11-28 | `netrun.py` LAN, default pads, delay 2, unpaced, with the one-console reference (`ci.py` had passed `--no-ref` to every netrun) | Before: host and joiner MATCH, the reference DIFFER at frame 803 (seed first, then p0 and items): its sound-bank load's waits took game time, as only a session's don't (`GDL_WAITS_FREE`, #221). After (`GDL_WAITS_FREE=1` and the host's sim settings on the reference): host, joiner and reference MATCH through 6,000 frames; ci.py's paced `ci-rollback` session at 100 ms (1,500 frames from A1) MATCHes its reference too, 60 s with it. |
| 2026-11-28 | The mesh (protocol 4): pc64 host and two or three joiners, each console its own player (the route scripts, then seeded play), `netrun.py`, unpaced and paced, LAN straight, LAN through badnet at `--rtt 100 --jitter 5 --loss 2` (the joiners' pads to each other cross it once each way too), and online through a local relay | Every console and the one-console reference MATCH in all 13 sessions. Each joiner had the others' pads before the merged pads for 99.8% of frames, every one the same as the final pad. Round trips between joiners: 10 to 19 ms straight, 102 to 120 ms through badnet. Largest peer-pad packets: 102 to 174 bytes straight, 300 unpaced through badnet (16 frames unacknowledged), 156 paced. Rollbacks on the joiners, three joiners through badnet unpaced: 58, 58 and 58 with the mesh, 87, 87 and 88 without (the main build); paced at delay 3 the counts are small and vary run to run (seed 1: 16 in all with, 101 without; seed 2: 25 with, 3 without), as the host's own pad, which the mesh doesn't carry, decides most of them. Online every joiner pair punched a direct path; with `GDL_NET_DROP_PUNCH=1` on one joiner its pairs sent no peer pads ("its pads come with the host's") and the session still MATCHed. |
