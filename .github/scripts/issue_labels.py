#!/usr/bin/env python3
"""Labels for a new or edited issue, from its form's answers
(.github/workflows/issue-labels.yml).

    python3 .github/scripts/issue_labels.py apply      # in the workflow
    python3 .github/scripts/issue_labels.py --self-test

The workflow passes the issue body in ISSUE_BODY and the number in ISSUE;
GH_TOKEN and GH_REPO let gh add the labels. The body is only read as text:
nothing in it is run. A label the repository doesn't have is skipped.
Labels are only added, never taken away.

- Platform: Windows to "platform: pc", Mac to "platform: mac", Linux and
  Steam Deck to "platform: linux-deck", Switch to "platform: switch",
  Android to "platform: android".
- The Android device (bug form) or devices (online form) to
  "device: <family>", such as "device: ayn-odin".
- The bug form's area to "area: <area>" (not "other"); the online form's
  "LAN or online" to "area: lan" or "area: online".
- "type: crash-report" when the game filled in source = crash-prompt.
- "needs-logs" on a problem form with no report code and nothing attached.
"""
import json
import os
import re
import subprocess
import sys

PLATFORMS = {
    "windows": "platform: pc",
    "mac": "platform: mac",
    "linux": "platform: linux-deck",
    "steam deck": "platform: linux-deck",
    "switch": "platform: switch",
    "android": "platform: android",
}
# The forms' Android device choices, matched by their start in lower case.
DEVICES = (
    ("ayn odin", "device: ayn-odin"),
    ("ayn thor", "device: ayn-thor"),
    ("retroid pocket", "device: retroid-pocket"),
    ("anbernic", "device: anbernic"),
    ("ayaneo", "device: ayaneo"),
    ("logitech g cloud", "device: logitech-g-cloud"),
    ("another handheld", "device: other-handheld"),
    ("samsung galaxy", "device: samsung-galaxy"),
    ("google pixel", "device: pixel"),
    ("another phone", "device: other-phone"),
    ("another tablet", "device: tablet"),
    ("android tv", "device: android-tv"),
)
AREAS = {"graphics", "audio", "input", "saves", "launcher", "updater", "crash", "online", "lan"}
CODE = re.compile(r"\bLU-[0-9A-Z]{5}-[0-9A-Z]{5}\b")
# Files GitHub stores for an issue, and links to them.
ATTACHMENT = re.compile(r"https://github\.com/(user-attachments/|[^/\s]+/[^/\s]+/files/)")


def sections(body):
    """The form's answers: {heading in lower case: answer text}."""
    out, head, lines = {}, None, []
    for line in (body or "").replace("\r\n", "\n").split("\n"):
        m = re.match(r"^###\s+(.+?)\s*$", line)
        if m:
            if head is not None:
                out[head] = "\n".join(lines).strip()
            head, lines = m.group(1).strip().lower(), []
        elif head is not None:
            lines.append(line)
    if head is not None:
        out[head] = "\n".join(lines).strip()
    return {k: ("" if v == "_No response_" else v) for k, v in out.items()}


def find(answers, *starts):
    """The first answer whose heading starts with one of starts."""
    for k, v in answers.items():
        if any(k.startswith(s) for s in starts):
            return v
    return ""


def labels_for(body):
    answers = sections(body)
    want = []

    def add(label):
        if label not in want:
            want.append(label)

    # The bug form's platform, or the online form's platforms (a list).
    for part in re.split(r"[,\n]", find(answers, "platform", "every player's platform", "platforms")):
        p = part.strip().strip("-* ").lower()
        if p in PLATFORMS:
            add(PLATFORMS[p])
    # One device, or a list from the online form (choices have no commas).
    for part in re.split(r"[,\n]", find(answers, "android device")):
        p = part.strip().strip("-* ").lower()
        for start, label in DEVICES:
            if p.startswith(start):
                add(label)
    area = find(answers, "area").strip().lower()
    if area in AREAS:
        add("area: " + area)
    mode = find(answers, "lan or online").strip().lower()
    if mode.startswith("lan"):
        add("area: lan")
    elif mode.startswith("online"):
        add("area: online")
    if "crash-prompt" in find(answers, "started from", "source").lower():
        add("type: crash-report")
    # Problem forms only (an idea needs no logs).
    problem = any(k.startswith(("what happened", "every player's version")) for k in answers)
    if problem and not CODE.search(body or "") and not ATTACHMENT.search(body or ""):
        add("needs-logs")
    return want


def gh(*args):
    return subprocess.run(["gh"] + list(args), check=True, capture_output=True, text=True).stdout


def apply():
    body = os.environ.get("ISSUE_BODY", "")
    number = os.environ.get("ISSUE", "")
    if not number.isdigit():
        sys.exit("issue_labels: no issue number")
    want = labels_for(body)
    have = {x["name"] for x in json.loads(gh("label", "list", "--limit", "500", "--json", "name"))}
    add = [x for x in want if x in have]
    skipped = [x for x in want if x not in have]
    if skipped:
        print("issue_labels: not on this repository, skipped: " + ", ".join(skipped))
    if add:
        gh("issue", "edit", number, "--add-label", ",".join(add))
    print("issue_labels: #%s: %s" % (number, ", ".join(add) or "nothing to add"))
    return 0


BUG = """### Report code

LU-7K3FQ-9M2XA

### Platform

Steam Deck

### Version

1.4.0

### How did you start the game?

Launcher

### Area

Graphics

### Level or menu

Castle Courtyard

### What happened?

The fence flickered.

### Started from

crash-prompt

### Checks

- [X] I didn't attach game files or disc data
- [X] I'm using my own copy of the US Xbox game
"""

BUG_BARE = """### Report code

_No response_

### Platform

Windows

### Area

Other

### What happened?

It crashed.

### Started from

_No response_
"""

BUG_ATTACHED = BUG_BARE.replace("It crashed.", "It crashed.\n\n[gdl.log](https://github.com/user-attachments/files/123/gdl.log)")

ONLINE = """### LAN or online

Online

### Every player's platform

Windows, Switch

### Every player's version and report code

P1 1.4.0 LU-AAAAA-BBBBB
P2 1.4.0 none
"""

UNKNOWN = """### Platform

Amiga

### Area

weather

### What happened?

x
"""

BUG_DEVICE = BUG_BARE.replace("Windows", "Android").replace(
    "### Area", "### Android device\n\nAYN Odin (Odin 2 / 2 Mini / 2 Portal / 3)\n\n### Area")

ONLINE_DEVICES = ONLINE.replace("Windows, Switch", "Android, Switch").replace(
    "### Every player's version", "### Android devices\n\nAYN Thor, Android TV or Google TV box, Nokia\n\n### Every player's version")

IDEA = """### The idea

Let me pick the character's colour.
"""


def self_test():
    fails = []

    def check(name, got, want):
        if got != want:
            fails.append("%s: got %s, want %s" % (name, got, want))

    check("bug", labels_for(BUG), ["platform: linux-deck", "area: graphics", "type: crash-report"])
    check("bug, no code", labels_for(BUG_BARE), ["platform: pc", "needs-logs"])
    check("bug, attached", labels_for(BUG_ATTACHED), ["platform: pc"])
    check("bug, android", labels_for(BUG_BARE.replace("Windows", "Android")), ["platform: android", "needs-logs"])
    check("bug, device", labels_for(BUG_DEVICE), ["platform: android", "device: ayn-odin", "needs-logs"])
    check("bug, no device", labels_for(BUG_DEVICE.replace("AYN Odin (Odin 2 / 2 Mini / 2 Portal / 3)", "_No response_")),
          ["platform: android", "needs-logs"])
    check("online, devices", labels_for(ONLINE_DEVICES),
          ["platform: android", "platform: switch", "device: ayn-thor", "device: android-tv", "area: online"])
    check("online", labels_for(ONLINE), ["platform: pc", "platform: switch", "area: online"])
    check("lan", labels_for(ONLINE.replace("Online", "LAN")), ["platform: pc", "platform: switch", "area: lan"])
    check("idea", labels_for(IDEA), [])
    check("empty", labels_for(""), [])
    check("online, no codes", labels_for(ONLINE.replace("LU-AAAAA-BBBBB", "none")),
          ["platform: pc", "platform: switch", "area: online", "needs-logs"])
    check("crlf", labels_for(BUG.replace("\n", "\r\n")), ["platform: linux-deck", "area: graphics", "type: crash-report"])
    # An answer that isn't one of the form's choices adds nothing.
    check("unknown", labels_for(UNKNOWN), ["needs-logs"])
    for f in fails:
        print("FAIL " + f)
    print("issue_labels: " + ("FAIL" if fails else "PASS"))
    return 1 if fails else 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    if sys.argv[1:] == ["apply"]:
        sys.exit(apply())
    sys.exit(__doc__)
