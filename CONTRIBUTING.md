# Contributing

Thanks for wanting to help. The project takes issues and pull requests.

## Reporting a problem

1. **In the game:** on the start screen press **X** (the Switch's **Y**,
   keyboard **C**) for **Report a problem**. After a crash the game asks by
   itself the next time it starts.
2. **In the launcher**, when the game won't start at all: **Report a
   problem** on the Play page.

Either way you type what happened, see exactly which files will be sent,
and pick **Send and open the issue form** (you get a code and the bug form
on GitHub, filled in) or **Send without GitHub** (only the maintainers see
it). Nothing is sent unless you choose to send it. The README's "Reporting
a problem" says what a report holds and where the files are if you'd rather
attach them yourself.

Played together and it went wrong? Use the **LAN or online game** form and
ask every player for their report code.

Ideas are welcome too, through the **An idea** form.

Security problems (the online server, the report service, online play): see
[SECURITY.md](SECURITY.md). Please don't open an issue for those.

## Pull requests

### What I take

- Bug fixes and platform fixes (Windows, Linux and the Steam Deck, the Mac,
  the Switch, Android).
- Performance work.
- The launcher.
- Accessibility.
- Documentation.

A big feature, or anything that changes online play (the network code, the
relay server, the protocol), needs an issue first, so you and I can
agree on the shape before you spend the time. The CI and the repository's own setup
(`.github/`, `tools/hooks/`), the licence files, the updater's release
download and the network protocol version are changed by the maintainers
only; open an issue for those.

### How a pull request lands

I don't press Merge on GitHub. This repository is published from the
maintainers' tree, so an accepted pull request is brought in there, tested
on the platforms I have, and shows up on `main` in the next update, with
you credited as co-author of that commit. Your pull request is then closed
with a link to it. Until then I may ask questions or for changes on the
pull request, as usual.

If `main` moves on and your change no longer applies, I'll ask you to
rebase it.

### Before you open one

- **Sign off every commit** (`git commit -s`). The `Signed-off-by:` line
  says you wrote the change, or otherwise have the right to submit it
  under the project's licence: the
  [Developer Certificate of Origin](https://developercertificate.org/).
  Your GitHub noreply address (`<id>+<login>@users.noreply.github.com`) is
  fine for it. Forgot? `git rebase --signoff main`, then force-push your
  branch.
- **Enable the hooks** once per clone (`sh tools/hooks/install.sh`). They
  run the same guard as the CI on your commits.
- **Build and test** on what you have, and say which platforms you tried
  in the pull request.
- **Keep the names of AI tools out** of code, comments and commit
  messages: the guard refuses them. Using such tools is fine; the README
  says the project was built with them.

The checks on a pull request are the guard, a contribution check
(sign-off, no binary files, nothing under `assets/`, none of the
maintainer-only paths) and a Linux build with its tests. None of them has
the game's files, so tests that need the disc run on my side after the
change is brought in.

## The rules

These keep the project legal and are not negotiable:

- **Bring your own disc.** The port needs your own copy of the US Xbox
  game. Never post, attach or link game files: no disc images, executables,
  extracted assets, textures, sounds, movies, saves made from them or data
  tables taken from the game.
- **No game data in code.** Don't copy tables, constants or dumps from the
  game's files into source. Say in the pull request where any numbers in
  your change came from (measured, worked out, from a document you link).
  The port gets the game's data by reading the player's own copy at run
  time.
- **No leaked or unreleased code.** Never use leaked or unreleased XDKs,
  compilers, SDK samples or source code, and don't base anything on them.
- **The licence covers the code only.** The port's own code is MIT
  ([NOTICE.md](NOTICE.md)); it gives you no rights to the game itself. By
  signing off you agree your contribution goes out under the same licence.

## Building it yourself

- Windows and the Switch: [docs/build.md](docs/build.md).
- Linux and the Steam Deck: [docs/linux.md](docs/linux.md).

Builds you make yourself say `dev` as their version. Please say so in a
report, since the report service only takes reports from released builds.
