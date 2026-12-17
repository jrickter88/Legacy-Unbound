#!/usr/bin/env python3
"""Guard for this repository: blocks personal details, game files, planning
notes and assistant tooling before they are committed, pushed or merged.

    python3 tools/hooks/guard.py staged          the index (pre-commit hook)
    python3 tools/hooks/guard.py msg FILE        a commit message (commit-msg hook)
    python3 tools/hooks/guard.py push            refs on stdin (pre-push hook)
    python3 tools/hooks/guard.py range REVS      every commit in a rev range
    python3 tools/hooks/guard.py tree [DIR|REV]  every file in a folder or commit
    python3 tools/hooks/guard.py ci              what a GitHub Actions run covers

Extra patterns (one regular expression per line, matched case-insensitively)
come from the untracked file .git/guard-patterns, from the GUARD_PATTERNS
environment variable (CI reads it from a repository secret) and from
--patterns FILE. Optional settings, from git config:

    guard.ident     "Name <email>": every commit must use this identity
    guard.mainOnly  true: refuse pushes to any branch but main

Standard library only, Python 3.8 or newer. Exit status 1 means a problem was
found; each one is printed as "guard: where: what".
"""

import json
import os
import re
import subprocess
import sys

MAX_BYTES = 5 * 1024 * 1024
ZERO = "0" * 40


def _w(*parts):
    """Join pattern pieces, so this file never matches its own word list."""
    return "".join(parts)


# Words that must not appear in any file, file name or commit message.
WORDS = [
    _w(r"c[l]", r"aude"),
    _w(r"anthr", r"[o]pic"),
    _w(r"o[l]", r"lama"),
    _w(r"match", r"[q]\b"),
    _w(r"tail", r"[s]cale"),
    _w(r"tail", r"[n]et\b"),
    _w(r"merge[ _-]", r"[d]esk"),
    _w(r"\bl[l]", r"ms?\b"),
    _w(r"\bchat", r"[g]pt\b"),
    _w(r"\bopen", r"[a]i\b"),
]

# The one exception: the README says which AI the project was built with, so
# that file's lines may name it (WORDS[0]). File names never may.
WORD_OK = {"README.md": {0}}
COMMIT_PREFIX = re.compile(r"^[0-9a-f]{7,40}:")

# Paths that must never be in the tree: assistant tooling, planning notes,
# local configuration and game files.
PATHS = [
    (_w(r"(^|/)c[l]", r"aude\.md$"), "assistant instructions"),
    (_w(r"(^|/)\.c[l]", r"aude(/|$)"), "assistant settings"),
    (r"(^|/)(agents|gemini|copilot-instructions)\.md$", "assistant instructions"),
    (r"(^|/)\.(cursor|windsurf|aider[^/]*|continue|codex|gemini)(/|$)", "assistant settings"),
    (r"(^|/)(lessons|prompts?|plans?|notes)/", "planning notes"),
    (r"(^|/)[^/]*prompt[^/]*\.(md|txt)$", "prompt file"),
    (r"(^|/)(handoff|todo|[^/]*[-_]plan|plan)\.md$", "planning notes"),
    (r"(^|/)[^/]*\.env$|(^|/)\.env(\.[^/]*)?$", "local environment file"),
    (r"(^|/)(pii|guard)-patterns$", "local pattern file"),
    (r"\.(xbe|pdb|dol|rel|elf|iso|xiso|gcm|rvz|ciso|wbfs|bin|cue|img|mdf|mds|chd|bik|xwb|xsb|xgs|xpr|xmv"
     r"|gtp|exe|dll|obj|lib|nro|nso|nsp|xci)$|\.nkit\.", "game or binary file type"),
]
PATH_OK = [r"(^|/)\.env\.example$", r"\.env\.example$"]

GAME_MAGIC = [b"XBEH", b"Microsoft C/C++ program database", b"Microsoft C/C++ MSF",
              b"\x7fELF", b"MZ", b"NRO0", b"PFS0"]

ALLOWED_EMAILS = re.compile(
    r"^(trailerparktycoon@gmail\.com|noreply@github\.com|[0-9]*\+?[A-Za-z0-9-]*@users\.noreply\.github\.com"
    r"|team@latofonts\.com|info@ndiscovered\.com|impallari@gmail\.com|gbrenda1987@gmail\.com"
    r"|hello@rfuenzalida\.com)$", re.I)
HOME_RE = re.compile(r"(/Users|/home|[A-Za-z]:[\\/]+Users)[\\/]+([A-Za-z0-9._-]+)")
HOME_OK = {"shared", "public", "default", "runner", "user", "username", "me", "you", "name", "<user>"}
IP_RE = re.compile(r"(?<![0-9.])(10\.[0-9]{1,3}|192\.168|172\.(1[6-9]|2[0-9]|3[01])"
                   r"|100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7]))\.[0-9]{1,3}\.[0-9]{1,3}(?![0-9.])")
# The one private address allowed: the Android emulator's fixed alias for
# the machine it runs on (its own networking, the same on every machine),
# which android_netplay_restart.py joins a host through. Not a LAN address.
IP_OK = {"10.0.2.2"}
TSNET_RE = re.compile(r"[A-Za-z0-9.-]+\.ts\.n" r"et\b", re.I)
MAC_RE = re.compile(r"(?<![0-9A-Fa-f:-])([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:-])")
EMAIL_RE = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
# The one file whose emails aren't checked: the verbatim notices of the
# libraries gdl.nro links statically (libnx, curl, Mesa, libdrm, zlib,
# newlib). Their licences require those copyright lines, contributors'
# addresses included, to go with every copy, unchanged. Every other check
# still runs on it. Exact path only, nothing else.
EMAIL_EXEMPT = {"src/platform/switch/THIRD_PARTY-switch.txt"}
BYLINE_RE = re.compile(_w(r"projects-(attri", r"bution)|github_(lo", r"gin)|Requested by [*_]"), re.I)
# An assistant named as co-author is fine in a commit message trailer; a
# session link is not.
TRAILER_OK = re.compile(_w(r"^co-authored-by: c[l]", r"aude[^<]*<noreply@anthr", r"[o]pic\.com>\s*$"), re.I)
# A contributor's sign-off (CONTRIBUTING.md) and a co-author line may carry
# any email, in a commit message trailer only; every other check still runs
# on the line.
TRAILER_EMAIL = re.compile(r"^(signed-off-by|co-authored-by):[^<>]*<[^<>@\s]+@[^<>\s]+>$", re.I)

problems = []


def bad(where, what):
    problems.append(f"{where}: {what}")


def git(*args, cwd=None, check=True, binary=False):
    p = subprocess.run(["git", *args], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if check and p.returncode:
        sys.exit("guard: git %s failed: %s" % (" ".join(args), p.stderr.decode(errors="replace").strip()))
    return p.stdout if binary else p.stdout.decode("utf-8", errors="replace")


def git_config(key):
    p = subprocess.run(["git", "config", "--get", key], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    return p.stdout.decode().strip() if p.returncode == 0 else ""


def load_patterns(files):
    lines = []
    common = subprocess.run(["git", "rev-parse", "--git-common-dir"], stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL).stdout.decode().strip()
    local = os.path.join(common, "guard-patterns") if common else None
    for path in ([local] if local else []) + list(files):
        if path and os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                lines += f.read().splitlines()
        elif path and path != local:
            sys.exit(f"guard: no pattern file {path}")
    lines += os.environ.get("GUARD_PATTERNS", "").splitlines()
    pats = []
    for line in lines:
        line = line.strip()
        if line and not line.startswith("#"):
            try:
                pats.append(re.compile(line, re.I))
            except re.error as e:
                sys.exit(f"guard: bad pattern {line!r}: {e}")
    return pats


WORD_RES = [re.compile(w, re.I) for w in WORDS]
PATH_RES = [(re.compile(p, re.I), why) for p, why in PATHS]
PATH_OK_RES = [re.compile(p, re.I) for p in PATH_OK]
EXTRA = []


def scan_line(where, line, trailer_ok=False, emails=True):
    if trailer_ok and TRAILER_OK.match(line.strip()):
        return
    if trailer_ok and TRAILER_EMAIL.match(line.strip()):
        emails = False
    # "README.md:12", or "<sha>:README.md:12" from scan_commit
    ok = WORD_OK.get(COMMIT_PREFIX.sub("", where).rsplit(":", 1)[0] if ":" in where else None, ())
    for i, r in enumerate(WORD_RES):
        m = r.search(line)
        if m and i not in ok:
            bad(where, f"forbidden word '{m.group(0)}'")
    for i, r in enumerate(EXTRA, 1):
        if r.search(line):
            bad(where, f"personal pattern #{i}")
    for m in HOME_RE.finditer(line):
        if m.group(2).lower() not in HOME_OK:
            bad(where, "home path")
    if any(m.group(0) not in IP_OK for m in IP_RE.finditer(line)):
        bad(where, "private IP")
    if TSNET_RE.search(line):
        bad(where, "private network host")
    if MAC_RE.search(line):
        bad(where, "MAC address")
    if BYLINE_RE.search(line):
        bad(where, "attribution byline")
    for e in EMAIL_RE.findall(line) if emails else ():
        if not ALLOWED_EMAILS.match(e):
            bad(where, f"email not on the allow list ({e.split('@')[1]})")


def scan_text(where, text, trailer_ok=False, numbered=True, emails=True):
    for n, line in enumerate(text.splitlines(), 1):
        scan_line(f"{where}:{n}" if numbered else where, line, trailer_ok, emails)


def scan_path(where, path):
    p = path.replace("\\", "/")
    if not any(r.search(p) for r in PATH_OK_RES):
        for r, why in PATH_RES:
            if r.search(p):
                bad(where, f"{why}: {p}")
    scan_line(where + " (file name)", p)


def scan_blob(path, data, rel=None):
    """data: the whole file's bytes. rel: the file's path in the tree when
    path names it otherwise (a commit's "<sha>:<path>")."""
    scan_path(path, path)
    if len(data) > MAX_BYTES:
        bad(path, f"{len(data)} bytes (limit 5 MB)")
    if any(data.startswith(m) for m in GAME_MAGIC):
        bad(path, "executable, symbol or package contents")
    if b"\0" in data[:8192]:
        return  # binary: names, size and magic only
    scan_text(path, data.decode("utf-8", errors="replace"), emails=(rel or path) not in EMAIL_EXEMPT)


def check_ident(where, who):
    want = git_config("guard.ident")
    if want and who != want:
        bad(where, f"identity is '{who}', expected '{want}'")


def scan_commit(c):
    s = c[:9]
    check_ident(f"{s} author", git("log", "-1", "--format=%an <%ae>", c).strip())
    check_ident(f"{s} committer", git("log", "-1", "--format=%cn <%ce>", c).strip())
    scan_text(f"{s} message", git("log", "-1", "--format=%B", c), trailer_ok=True)
    names = git("diff-tree", "--root", "-r", "-z", "--no-commit-id", "--name-only",
                "--diff-filter=ACMR", c).split("\0")
    for f in filter(None, names):
        if git("cat-file", "-t", f"{c}:{f}", check=False).strip() != "blob":
            continue
        scan_blob(f"{s}:{f}", git("cat-file", "blob", f"{c}:{f}", binary=True), rel=f)


def scan_rev_tree(rev):
    out = git("ls-tree", "-r", "-z", "--full-tree", rev)
    for entry in filter(None, out.split("\0")):
        meta, path = entry.split("\t", 1)
        mode, kind, sha = meta.split()
        if kind == "commit":
            bad(path, "submodule (the public tree has none)")
            continue
        scan_blob(path, git("cat-file", "blob", sha, binary=True))


def scan_dir(root):
    for dirpath, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d != ".git")
        for name in sorted(files):
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            if os.path.islink(full):
                bad(rel, "symbolic link")
                continue
            with open(full, "rb") as f:
                scan_blob(rel, f.read())


def scan_range(revs):
    for c in git("rev-list", "--no-merges", *revs).split():
        scan_commit(c)


def cmd_staged():
    who = git("var", "GIT_AUTHOR_IDENT").rsplit(" ", 2)[0]
    check_ident("author", who)
    check_ident("committer", git("var", "GIT_COMMITTER_IDENT").rsplit(" ", 2)[0])
    names = git("diff", "--cached", "-z", "--name-only", "--diff-filter=ACMR").split("\0")
    for f in filter(None, names):
        if git("cat-file", "-t", f":{f}", check=False).strip() != "blob":
            bad(f, "submodule (the public tree has none)")
            continue
        scan_blob(f, git("cat-file", "blob", f":{f}", binary=True))


def cmd_push(remote):
    main_only = git_config("guard.mainOnly").lower() == "true"
    for line in sys.stdin.read().splitlines():
        parts = line.split()
        if len(parts) != 4:
            continue
        local_ref, local_sha, remote_ref, remote_sha = parts
        if local_sha == ZERO:
            if main_only:
                bad(remote_ref, "deleting a branch is refused (guard.mainOnly)")
            continue
        if main_only and remote_ref != "refs/heads/main":
            bad(remote_ref, "only main may be pushed (guard.mainOnly)")
        if remote_sha != ZERO and git("cat-file", "-t", remote_sha, check=False).strip():
            scan_range([f"{remote_sha}..{local_sha}"])
        else:
            scan_range([local_sha, "--not", f"--remotes={remote}"] if remote else [local_sha])
        scan_rev_tree(local_sha)


def cmd_ci():
    event = os.environ.get("GITHUB_EVENT_NAME", "")
    payload = {}
    if os.environ.get("GITHUB_EVENT_PATH"):
        with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as f:
            payload = json.load(f)
    head = "HEAD"
    if event == "pull_request":
        base, head = payload["pull_request"]["base"]["sha"], payload["pull_request"]["head"]["sha"]
        scan_range([f"{base}..{head}"])
    elif event == "push" and payload.get("before", ZERO) != ZERO and \
            git("cat-file", "-t", payload["before"], check=False).strip():
        head = payload["after"]
        scan_range([f"{payload['before']}..{head}"])
    else:
        scan_range([head])  # first push, or a manual run: all of history
    scan_rev_tree(head)


def main(argv):
    pattern_files = []
    while "--patterns" in argv:
        i = argv.index("--patterns")
        pattern_files.append(argv[i + 1])
        del argv[i:i + 2]
    if not argv:
        print(__doc__)
        return 2
    EXTRA.extend(load_patterns(pattern_files))
    mode, rest = argv[0], argv[1:]
    if mode == "staged":
        cmd_staged()
    elif mode == "msg" and rest:
        with open(rest[0], encoding="utf-8", errors="replace") as f:
            text = "\n".join(l for l in f.read().splitlines() if not l.startswith("#"))
        scan_text("commit message", text, trailer_ok=True)
    elif mode == "push":
        cmd_push(rest[0] if rest else "")
    elif mode == "range" and rest:
        scan_range(rest)
    elif mode == "tree":
        target = rest[0] if rest else "HEAD"
        scan_dir(target) if os.path.isdir(target) else scan_rev_tree(target)
    elif mode == "ci":
        cmd_ci()
    else:
        print(__doc__)
        return 2
    seen = set()
    for p in problems:
        if p not in seen:
            seen.add(p)
            print("guard: " + p, file=sys.stderr)
    if problems:
        print(f"guard: {len(seen)} problem(s); nothing may go out until they are fixed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
