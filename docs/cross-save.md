# Cross-save: moving saves between devices

A player's saves are the same bytes on every platform (PC, Mac, Linux, the
Switch, Android): eight slots, each `U/0000000000<3s>/Game.xsv` in the user
folder (a 20-byte SHA-1 of the body, then the game's P_SAVE record, 0x2A74
bytes) and `SaveMeta.xbx` (UTF-16 `Name=`). Cross-save moves all eight at
once as one `.lus` file.

## Where

- **The game's start screen** (`src/game/net_screen.c`): the last item,
  **Saves**, opens Export saves, Import saves, Restore a backup, Upload
  saves, Download saves and Sync, every page usable with a pad. The start screen is never up during a LAN or
  online game, and an import refuses while a netplay session or its saves
  store is active (`gdl_xapi_save_io`'s busy check).
- **The launcher** (`launcher/launcher_gui.c`): Export saves, Import saves,
  Restore a backup and Open saves folder on the Play page, next to Report a
  problem. The first three open the same pages over the window
  (`launcher/ui_saves.c`, shared with the game); Back from any of them
  reaches the menu with Upload, Download and Sync too.
  `gdl-launcher --cli saves ...` does each without a window (status,
  export, import, upload, download, delete, sync-on, join, sync, push,
  sync-off).

## Export, import, backups

- **Export saves** writes `saves-YYYYMMDD-HHMMSS.lus` into the user folder
  (on the Switch, `sdmc:/switch/gdl/user/`). The player copies it to the
  other device.
- **Import saves** lists the `.lus` files in the user folder and, on a PC,
  Mac or Linux, in `~/Downloads`, newest first. Picking one shows this
  device's slots beside the file's: each slot's name, class, level and last
  save, the slots that differ marked, and "Slot N on this device is newer"
  where a save here was made after the one coming in. **Replace all** (A)
  makes every slot the file's: an empty slot in the file removes the slot
  here. **Cancel** (B) changes nothing.
- **Every import backs up first.** Before anything changes, the saves here
  now are written as `<user>/backups/saves-YYYYMMDD-HHMMSS.lus`, and only
  the newest ten backups are kept. If that backup can't be written, the
  import stops with nothing changed. If a slot can't be written, the old
  saves are put back from the backup.
- **Restore a backup** lists the backups and works the same way (so it
  backs up the saves it replaces too).

In the game the slots are written through `gdl_save_put_real` (crash-safe:
a `.tmp`, then in place with the old copy as `.bak`, and signed) and removed
through `XDeleteSaveGame` (the folder kept as `<folder>.old`), so the game's
list of saves and its file caches see the change at once
(`gdl_xapi_saves_generation`). The launcher, with no game running, writes
the same files the same way with the C library.

**Android:** the files stay in the app's internal folder (export writes
there, import reads there), which file managers and a USB cable can't
reach, and the system's save and open dialogs aren't used yet. So move saves
to or from an Android device with Upload and Download saves or Sync; Export
and Restore a backup still work on the device itself.

## The .lus format

All little-endian (`include/gdl_savebundle.h`):

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `LUSV` |
| 4 | 2 | version, 1 |
| 6 | 1 | records that follow, 0 to 8 |
| 7 | 1 | flags: bit 0, the options are included (never set yet: saves only); other bits 0 |
| 8 | 4 | FNV-1a (32-bit) of everything after these 16 bytes |
| 12 | 4 | zero |
| 16 | 32 | the options (`T/GameOptions.opt`), zero without bit 0 |
| 48 | 8 x 8 | each slot's last save, Unix seconds; 0 unknown and for an empty slot |
| 112 | n x 10,884 | character records (`include/gdl_charrec.h`, the netplay record): seat 0, the slot, each slot once |

A file is refused, with nothing changed, when it is shorter or longer than
its header says (or than 112 + 8 records), has another magic or version, a
check that doesn't match, an unknown flag, non-zero padding or options
without their flag, a time for an empty slot, or a record that isn't whole
(its own FNV), from another seat, or in a slot twice. Every record is read
through `gdl_char_unpack`, which clamps it to what the game itself can
produce, as a character from another console in a netplay session is.

## Online: a one-off code

Through the report service (`server/report/sync.go`; its URL is `[sync]
url` in gdl.ini or `GDL_SYNC_URL`, empty for the project's, `off` for
never), over the updater's HTTP (`gdl_http_request`: WinHTTP on Windows,
libcurl elsewhere, switch-curl on the Switch). The requests are
`src/report/sync_net.c` (`include/gdl_sync.h`).

- **Upload saves** packs the saves as a `.lus`, solves the reports' proof
  of work and posts it. The page shows the code large (`K7QM-3XRA`: 8 of
  the report alphabet, 40 bits), with "Your code is K7QM-3XRA. Type it on
  your other device within 3 days. Anyone with the code can download these
  saves.", when it expires, and **Delete from server** (X).
- **Download saves** takes the code on the room-code style entry: up and
  down pick each symbol, left and right move, or type it (case, dashes, and
  O for 0 or I and L for 1 don't matter). Then the same confirm page as an
  import ("Downloaded with code K7QM-3XRA"), and the same backup first.
- A code lasts 72 hours or 10 downloads. The server stores the bundle
  AES-256-GCM-encrypted under a key derived from the code and named by a
  hash of it, so it can't read it, and never stores the code.

## Online: a sync key

**Saves > Sync** keeps devices in step (`launcher/saves_sync.c`).

- **Turn on sync** makes a random 20-symbol sync key (100 bits), keeps it
  in gdl.ini (`[sync] key`), pushes this device's saves under it and shows
  a **pairing code**: 8 symbols, good once within 10 minutes. The page shows
  the key too, for typing by hand.
- **Join sync** on the other device takes the pairing code (or, with X,
  the key itself). A device with no saves of its own takes the server's; a
  device with other saves is asked which set to keep.
- **When the start screen opens** the game pulls on a thread while the
  menu shows (a note bottom right says what happened); Play and the other
  items wait for it. **When the game exits** it pushes, if this device's
  saves changed. **Sync now** does a pull and push on demand; **Pair another
  device** shows a new pairing code; **Turn off sync** deletes the server's
  copy and forgets the key here (the saves on each device stay).
- **Which way.** `<user>/sync-state.txt` holds the server revision this
  device last synced and a hash of its saves then (`gdl_lus_hash`: which
  slots hold a character and their records, not the times). From that, the
  server's revision and hash, and this device's hash now
  (`gdl_sync_decide`): nothing; push (only this device changed); take (only
  the server's changed: a backup first, as an import); or, when both
  changed, **ask**: both sets side by side, **Keep this device's** (the
  other device's set goes to backups, then a push over the server's
  revision) or **Use the other device's** (this device's to backups, as an
  import). A push is `PUT` with `If-Match: <revision>`; a stale one gets 409
  and the server's set, so two devices can never overwrite each other
  unseen. At exit nothing is taken or asked: a conflict waits for the next
  start. **Decide later** leaves it for then too.
- A key's saves last 90 days from its last push or pull. A key the server
  no longer has (turned off elsewhere, or expired) turns sync off here,
  with a note.

## Tests

`xapi_savebundle` (`src/platform/xdk/xapi/tests/test_savebundle.c`, run by
ctest and so `tools/ci.py`): a bundle round-trips; damaged, cut, long,
wrong-version and hand-broken files are refused, and random changes never
get past the checks unread; a record past the game's limits is clamped;
an import refuses during a session, aborts with nothing changed when the
backup can't be written, puts the old saves back when a slot can't be
written, backs up before replacing, and the game's own save list sees the
new slots at once; the backups are pruned to the newest ten. The launcher's
`saves-menu`, `saves-pick`, `saves-confirm`, `saves-done`, `saves-code`,
`saves-entry`, `saves-sync`, `saves-pair` and `saves-ask` screenshots
render the pages headless (`launcher_screenshots`).

`report_sync` (`src/report/tests/test_sync.c`): typed codes and keys read
as the service reads them, new keys, the state file, and every case of the
decision.

`launcher_sync_e2e` (`tools/scripts/sync_e2e.py`, run by ctest wherever Go
is installed): builds `server/report`, runs it on a loopback port with its
state in a temporary folder, and drives three made-up devices with their
own user folders through `gdl-launcher --cli saves`: upload, download,
delete; turn on, pair (a pairing code works once); push and pull; both
sides changed, with each choice; a key typed by hand on a device with no
saves; turn off, and the other device finding it gone. Made-up characters
only. Run it by hand with `python tools/scripts/sync_e2e.py`.
