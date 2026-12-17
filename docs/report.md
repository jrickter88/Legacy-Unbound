# Problem reports

A player who hits a problem picks **Report a problem** and the report
reaches the maintainers privately, with or without a GitHub issue. Nothing
is ever sent without the player choosing to send it.

| Part | Where |
| --- | --- |
| What a report holds, redaction, the bundle, the upload, the issue link, the QR code | `src/report/` (`include/gdl_report.h`), with Nayuki's qrcodegen (MIT) in `src/report/third_party/` |
| The steps and pages, shared by the game and the launcher | `launcher/ui_report.c` |
| The game's start screen entry and the crash prompt | `src/game/net_screen.c` |
| The launcher's button | `launcher/launcher_gui.c` |
| Where the run files go | `src/game/run_dir.c` (`include/gdl_run.h`) |
| The upload's HTTP | `gdl_http_post` in `src/update/update_http.c` (WinHTTP, libcurl, switch-curl) |
| The service | `server/report/` (Go), `server/deploy/` (units, Caddyfile, scripts) |
| The issue forms, the label workflow, CONTRIBUTING.md, SECURITY.md | `tools/publish/public/` (the public repository only) |

## For players

- **In the game**, on the start screen: the **X** button (the Switch's
  **Y**, by position; **C** on a keyboard). On the first start after a
  crash (a `crash-*.txt` or `fatal.txt` from the last 3 days that wasn't
  offered yet) the game asks "The last run crashed. Report it?" once.
  `GDL_REPORT_PROMPT=0` turns the question off.
- **In the launcher**, under the Play page's cards, for when the game won't
  start.

The steps are the same in both:

1. **What happened**, at most 2,000 characters. A keyboard types into it
   (SDL text input, so the Steam Deck's own keyboard, **STEAM + X**, works
   too); Enter goes on, Shift+Enter starts a new line, Escape cancels. On
   the Switch the system keyboard (swkbd) opens on the Xbox A's button. It
   takes at most 500 characters (it refuses a longer limit or a longer
   starting text), so up to 500 it edits the whole description and past
   that each opening adds a new line to it, up to 2,000.
   `GDL_REPORT_FILL=<n>` starts with n characters typed, for testing the
   limit.
2. **What will be sent**: each file and its size, and that the report is
   kept 30 days, read only by the maintainers, never made public, and never
   holds saves or game files.
3. **Send and open the issue form**, or **Send without GitHub**.
4. Sent: the report code. With the issue form, a QR code and the link
   to the bug form with the code, platform and version filled in (and in
   the launcher, the form opens in the browser with the description too).
   Without GitHub: that it was sent privately and the maintainers will read
   it.

If the service can't be reached, refuses it, or reports are off, the
bundle is saved as `legacy-unbound-report-<UTC time>.lur` with the run
files and the page says where.

## What a report holds

From the settings folder (and on the Switch also `/switch/gdl/`), only these
names, each checked against the same list the service has
(`gdl_report_name_allowed`):

| File | What |
| --- | --- |
| `report.txt` | The header: version, platform, OS and version, GPU, the time |
| `gdl.log` (`GDL_LOG`'s file, or the Switch's), `last-run.log` (the launcher's), `previous-run.log` | The log, and the run before's (kept at start so a report after a crash still has it) |
| `crash-*.txt` (the newest 2), `fatal.txt`, `missing.txt`, `exit-state.txt` | The run files |
| `desync-*.txt` (the newest 2), `netplay-stats.txt` | LAN and online play |
| `gdl.ini` | The settings |

Never saves (`user/`), the game's files, disc images or HD texture packs.

- **Redaction**: in every file, the home folder (either slash; any case on
  Windows and macOS; Git Bash's `/c/...` form of it too) and the user's name as a
  whole word become `<home>`. A name that could be hex, a number, or one of
  the words the game's lines start with (`gdl`, `crash`, `version`, ...) is
  left alone, so the version line, addresses and offsets in a crash report
  never change (tools/symbolize.py reads them). The description is the
  player's own words and isn't touched.
- **Text only**: invalid UTF-8 and control characters other than tab, CR
  and LF become `?`, as the service only takes plain text.
- **Size**: a log keeps its newest 1.5 MB (from a line's start), any other
  file its first 512 KB, 6 MB in all. If the packed bundle passes 2 MB the
  logs give up their oldest lines until it fits.
- **Where the run files are** (gdl_run.h): the Switch's `sdmc:/switch/gdl/`;
  elsewhere the settings folder with `gdl.ini`, `last-run.log` and the
  desync reports (`GDL_USER_DIR`, else SDL's pref path, `gdl-user/` in the
  working folder for headless runs). At start only the newest 5 crash and 5
  desync reports are kept.

## The bundle (.lur)

A format of its own, not a zip, so the service can check it without a general
archive reader:

```
"LUR1"                      4 bytes
manifest length             uint32, little-endian, at most 65,536
manifest                    UTF-8 JSON
each file, in the manifest's order, as one gzip member (RFC 1952)
```

```json
{"format": 1, "version": "1.0.0", "platform": "windows", "os": "Windows 10.0.26200",
 "gpu": "...", "description": "...",
 "files": [{"name": "report.txt", "size": 180, "gz": 151}, ...]}
```

`platform` is `windows`, `linux`, `steamdeck` (Linux with `SteamDeck=1`
or SteamOS), `mac` or `switch`. The gzip writer is `src/report/report_gz.c`
(deflate with the fixed codes); `tools/scripts/check_lur.py` reads a bundle
with Python's own gzip and json, as a second check in ctest.

## Sending

1. `GET <url>/v1/challenge` answers `{"challenge": "<32 hex>", "bits": 19,
   "expires": 120}`.
2. The proof of work: the first nonce from 0 whose SHA-256 of
   `<challenge>:<nonce>` (nonce in decimal) has `bits` leading zero bits.
   19 bits is about 520,000 hashes on average: about 0.13 s on the PC
   (4 million hashes a second) and 0.7 s on the Switch (the test Switch did about
   775,000 a second). Each solve varies a lot around the average: the test Switch's
   five sends took 0.09 to 1.43 s.
3. `POST <url>/v1/report` with `X-LU-Challenge`, `X-LU-Nonce` and the
   bundle answers `{"code": "LU-XXXXX-XXXXX"}`: 10 random characters from
   `0-9 A-Z` without I, L, O and U.

The URL is `GDL_REPORT_URL`, else `[report] url` in `gdl.ini`, else
`https://legacy-unbound.duckdns.org`; `off` never sends (the bundle is only
saved). A 503 `{"error":"reports are off"}` from the service counts as off.
Other refusals show the service's own words.

## The issue link

`https://github.com/trailerparktycoon/Legacy-Unbound/issues/new?template=bug.yml`
with `report`, `platform` (the form's name: Windows, Linux, Steam Deck,
Mac, Switch), `version`, `title` (the description's first line), `what` and,
after the crash prompt, `source=crash-prompt`. The ids are `bug.yml`'s. It
stays under 8,000 characters: a long description is cut and ends "(full
text in the report)". The QR code holds the short form, without the
description, so it stays small enough to scan from a TV.

## The issue forms and labels

`tools/publish/public/.github/` goes to the public repository with the
export: `ISSUE_TEMPLATE/bug.yml` (its `report`, `platform`, `version`,
`what` and `source` ids are the link's), `online.yml`, `idea.yml` and
`config.yml` (no blank issues), and `workflows/issue-labels.yml`. That
workflow runs on issues opened and edited, with only `issues: write`, and
uses no actions: it fetches `.github/scripts/issue_labels.py` from the
default branch with curl and runs it with the issue body in an environment
variable, read as text. It adds `platform: pc`, `platform: mac`,
`platform: linux-deck` or `platform: switch`; `area: <area>` from the bug
form's dropdown, `area: lan` or `area: online` from the online form;
`type: crash-report` for `source=crash-prompt`; `needs-logs` on a problem
form with no report code and nothing attached. A label the repository
doesn't have is skipped. `python .../issue_labels.py --self-test` runs in
ci.py's unit step. The forms add `type: bug` or `type: idea` themselves.

## Privacy: reports and save sync

Problem reports are above: nothing is sent without the player choosing to
send it. Cross-save (docs/cross-save.md) uses the same service:

> **Save sync.** When you pick Upload saves, the game sends your save slots
> (character names, classes, levels, stats and items, about 90 KB) to my
> server over HTTPS. Nothing else is sent: no account, no device name, no
> disc data. The server encrypts the saves with your code and keeps only a
> scrambled form of the code, so I can't read them without it. Anyone who
> has your code can download the saves until it expires, so share it only
> with yourself. Saves are deleted 3 days after upload, after 10 downloads,
> or when you pick Delete from server, whichever comes first. Encrypted
> copies can stay in server backups for up to 3 more weeks. Your network
> address is used only in memory to limit abuse and is never written to
> disk. Export saves and Import saves never use the network.
>
> **Sync key.** With Saves > Sync turned on, the game sends the same saves
> when it starts and closes, under a sync key it made and keeps in
> gdl.ini. The server stores them encrypted with that key, under a
> scrambled form of it, and cannot read them. Anyone with the key, or a
> pairing code while it lasts (10 minutes, once), can read and replace your
> saves, so keep the key private. The server's copy is deleted when you
> pick Turn off sync, or 90 days after the last sync from any device;
> encrypted copies can stay in server backups for up to 3 more weeks.

This matches what the report service already promises: no address logs,
Caddy writes no access log, the free tier only.

## The service

`server/report` (`gdl-report`), on the online server's VM next to the
relay, as its own binary, user and units; `server/deploy/README.md`, "The
report service", has the details.

- **Only** `GET /v1/challenge` and `POST /v1/report`. Nothing can list or
  read a report over the network.
- **HTTPS only**, through Caddy with a Let's Encrypt certificate for
  `legacy-unbound.duckdns.org`; the service listens on `127.0.0.1:8475`.
- **Limits**: 2 MB an upload, read with a hard limit; the manifest
  checked; only the names above; plain UTF-8 text only; unpacking stops at
  8 MB in all (a zip bomb); the description at most 2,000 characters; the
  version a released one (`dev` refused); the proof of work checked, each
  challenge used once and good for 120 s. 3 reports an hour and 10 a day
  per address, 200 a day in all, 8 uploads at once, short timeouts.
  Addresses are kept only in memory, for the limits.
- **Storage**: on the VM's own disk, 2 GB at most (then new reports are
  refused; old ones are never deleted to make room). Deleted after 9 days;
  the VM's weekly backups (kept 3 weeks) can't leave the folder out, so a
  report is gone everywhere within 30 days. Uploaded files are only stored,
  never parsed past the checks, shown or run.
- **Kill switch**: `"enabled": false` in `/etc/gdl-report/config.json`
  (or stopping the unit): both endpoints answer "reports are off" and the
  game saves the report instead.
- **Resources**: `MemoryMax=128M`, `CPUQuota=25%`, `TasksMax=64`, so the
  relay keeps its headroom. Always Free only: no new VM, volume, bucket or
  load balancer.

### Alerts

The same email as the relay's alarms: the Oracle Notifications topic
`gdl-relay-alerts`. The service writes each alert to an outbox folder;
`report_notify.py` (a timer, every minute) publishes them signed as the
instance.

- Sources: every report the service stores (with or without GitHub), and
  new issues on `trailerparktycoon/Legacy-Unbound`, from GitHub's public
  API every 10 minutes without a token (pull requests skipped; a missing or
  private repository is logged once and tried again later).
- The first item after a quiet spell mails at once (the issue's title and
  link, or the code, platform and version). After that, at most one digest
  per window (`digest_minutes`, 60), with the counts and the newest five; a
  window with nothing new sends nothing. The state is on disk, so a restart
  neither mails again nor loses what was waiting.
- More than 100 reports in a day (`abuse_per_day`) mails a warning at
  once, at most once a day.
- Mails name codes, platforms, versions, counts, issue titles and links:
  never addresses, descriptions or log contents.

### Reading a report

```sh
python server/deploy/report_get.py --list-recent
python server/deploy/report_get.py LU-XXXXX-XXXXX
```

Over the usual SSH path (vm_ssh.py's). It unpacks the report into
`scratch/reports/<code>/`, with the same name and size checks as the
service. Reports are private: never paste their contents into an issue or
PR. Delete the folder when you're done.

## Tests

- `test_report` (ctest `report_core`): names, redaction (a crash report's
  version line, addresses and offsets unchanged), what a collection takes
  and leaves (saves, packs, tokens), log cutting, the description's limit,
  packing read back by a small inflater, the issue link and its limit, the
  proof of work, the QR code. `report_bundle_py` reads its bundle with
  Python.
- The launcher's screenshots include `report-type`, `report-confirm`,
  `report-sent` and `report-saved`.
- `server/report`: every limit, malformed, oversized and zip-bomb input,
  the alerts' cooldown and the GitHub poller against a fake server, and a
  fuzz test of the bundle parser (`go test -fuzz FuzzParseBundle`).

### The game's own online features in CI

Every game build CI makes for a platform that ships configures with
`GDL_REQUIRE_HTTP=ON` (`src/update/CMakeLists.txt`): a build with no HTTP
(no switch-curl, no libcurl headers, a platform with no backend yet) stops
at its configure, rather than shipping with reports, cross-save codes,
sync and updates that all quietly fail. The configure prints the backend
(`gdl: HTTP: winhttp`, `libcurl`, `switch-curl` or `android-java`; a new
backend sets `GDL_HTTP_BACKEND` there). ci.py passes it for pc64, the Mac
and the Switch, `linux_sysroot.py` for the Linux release, the public
tree's Linux build too, and the Android app's `build.gradle` for every
APK.

`GDL_NETCHECK=<url>` (`src/game/netcheck.c`, off unless set) makes the game
build itself, before it needs the disc, send a report, upload saves for a
one-off code and redeem it, push, pull, pair and forget a sync key, and
check the release feed at `GDL_UPDATE_URL`, with the same calls as the
start screen's pages, then exit 0 or 1 with a line each:

```
gdl: netcheck: report: ok (mac 1.0.0, 1 files, 342 bytes: LU-ZPQ6N-4N42G)
```

It never sends to the project's service: everything goes to `<url>`, and
the update check is skipped without `GDL_UPDATE_URL`.
`tools/scripts/netcheck.py --exe <gdl>` runs it against
`tools/scripts/mock_report_server.py`, a standard-library stand-in for the
service that reads its rules (the platform list, the file names, the
version rule, the limits, the code alphabet) from `server/report`'s Go
source, so the two can't drift, and checks every request as the service
does; `--self-test` first checks that it refuses what the service refuses.
The feed is `tools/update_mock_server.py`'s. ci.py runs it after the pc64
build (WinHTTP) and the Mac build (libcurl), about 2 s each. On Android
the same driver runs on the emulator in ci.py's `android` step
(docs/android.md, "CI").
