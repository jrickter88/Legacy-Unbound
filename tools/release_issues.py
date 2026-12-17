#!/usr/bin/env python3
"""The public issues a release fixes and the pull requests it brought in,
with a draft reply for each (docs/release-checklist.md, "After
publishing"; docs/release.md, "Issues and pull requests").

    python3 tools/release_issues.py --version X [--since vA.B.C] [--out DIR]
    python3 tools/release_issues.py --self-test

Commits name what they close on the public repository with a line of
their message (docs/release.md has the convention):

    Legacy-Unbound issue #N      an issue this commit fixes
    Legacy-Unbound PR #N         a pull request import_pr.py brought in

(the older "(issue #N)" in a subject and "Legacy-Unbound issue N" count
too). Every commit since the previous release's tag (git describe) is
read. For each issue and pull request it fetches, from the public API
(read-only, page by page), the title, the body and every comment (for a
pull request its review comments and reviews too), and writes
<out>/issue-N.md or pr-N.md (default build/release-replies/<version>):

  - the reply to post, first person: a point-by-point checklist, one line
    for each point of the body and of every comment, "TODO what I did /
    why not" for the writer to fill in, the release page and the public
    commits that fixed it;
  - below it, in a collapsed reference section that isn't posted, the
    body and each comment under its author and date.

A draft that is already there is kept as it is (it may have been edited)
and checked for TODO. Prints one line each, "TODO left" or "ready". It
never posts, comments or closes anything.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PUBLIC = "trailerparktycoon/Legacy-Unbound"
OWNER = PUBLIC.split("/")[0]  # the maintainer's own comments are context, not points to answer
REFS = (("issue", re.compile(r"Legacy-Unbound issue #?(\d+)", re.I)),
        ("issue", re.compile(r"\(issue #(\d+)\)")),
        ("pr", re.compile(r"Legacy-Unbound PR #(\d+)", re.I)))


def git(*args, root=ROOT):
    p = subprocess.run(["git", "-C", root] + list(args), capture_output=True, text=True)
    return p.stdout if p.returncode == 0 else None


def previous_tag(version, root=ROOT):
    """The newest v* tag behind HEAD that isn't this version's."""
    for ref in ("HEAD", "HEAD^"):
        t = (git("describe", "--tags", "--abbrev=0", "--match", "v*", ref, root=root) or "").strip()
        if t and t != "v" + version:
            return t
    return None


def referenced(since, root=ROOT):
    """{(kind, N): [(commit, subject), ...]} named since..HEAD."""
    out = {}
    log = git("log", "--format=%H%x00%s%x00%B%x1e", "%s..HEAD" % since if since else "HEAD", root=root) or ""
    for rec in log.split("\x1e"):
        parts = rec.strip("\n").split("\x00")
        if len(parts) < 3:
            continue
        sha, subject, body = parts
        for kind, rx in REFS:
            for n in rx.findall(body):
                out.setdefault((kind, int(n)), [])
                if (sha, subject) not in out[(kind, int(n))]:
                    out[(kind, int(n))].append((sha, subject))
    return out


def fetch(path):
    """GET a public API path, every page (100 a page, by page number)."""
    items, page = [], 1
    while True:
        sep = "&" if "?" in path else "?"
        url = "https://api.github.com/repos/%s/%s%sper_page=100&page=%d" % (PUBLIC, path, sep, page)
        req = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json",
                                                   "User-Agent": "gdl-port-release-issues"})
        with urllib.request.urlopen(req, timeout=60) as r:
            got = json.load(r)
        if not isinstance(got, list):
            return got
        items += got
        if len(got) < 100:
            return items
        page += 1


def thread(kind, n, get=fetch):
    """(title, url, [(author, date, text)]): the body first, then every
    comment in order."""
    head = get("issues/%d" % n)
    posts = [(head["user"]["login"], head["created_at"][:10], head.get("body") or "")]
    extra = []
    extra += [(c["user"]["login"], c["created_at"], c.get("body") or "") for c in get("issues/%d/comments" % n)]
    if kind == "pr":
        extra += [(c["user"]["login"], c["created_at"], "(on %s) %s" % (c.get("path", ""), c.get("body") or ""))
                  for c in get("pulls/%d/comments" % n)]
        extra += [(c["user"]["login"], c.get("submitted_at") or "", c.get("body") or "")
                  for c in get("pulls/%d/reviews" % n) if (c.get("body") or "").strip()]
    posts += [(a, d[:10], t) for a, d, t in sorted(extra, key=lambda x: x[1])]
    return head["title"], head["html_url"], posts


def points(text):
    """The separate points of a post: its paragraphs and list items, not
    quotes, code, headings or the issue form's empty answers."""
    out, block, in_code = [], [], False

    def flush():
        if block:
            p = " ".join(block).strip()
            if p and p.lower() not in ("_no response_", "no response"):
                out.append(p)
            block.clear()
    for line in text.replace("\r", "").split("\n"):
        s = line.strip()
        if s.startswith("```"):
            in_code = not in_code
            flush()
            continue
        if in_code or s.startswith(">") or s.startswith("<!--"):
            continue
        if not s or s.startswith("#"):
            flush()
            continue
        if re.match(r"^[-*+]\s+\[[ xX]\]", s):  # the form's confirmations
            flush()
            continue
        if re.match(r"^(<img\b[^>]*>|!\[[^]]*\]\([^)]*\)|https?://\S+)$", s):  # a picture or a bare link
            flush()
            continue
        if re.match(r"^([-*+]|\d+[.)])\s+", s):
            flush()
            s = re.sub(r"^([-*+]|\d+[.)])\s+", "", s)
        block.append(s)
    flush()
    # The form's one-word answers (platform, version, where) aren't points.
    return [p for p in out if len(p.split()) >= 4]


def short(s, n=120):
    s = " ".join(s.split())
    return s if len(s) <= n else s[:n - 3].rstrip() + "..."


def draft(kind, n, title, url, posts, commits, version):
    rel = "https://github.com/%s/releases/tag/v%s" % (PUBLIC, version)
    what = "issue" if kind == "issue" else "pull request"
    lines = ["<!-- Draft reply to Legacy-Unbound %s #%d: %s (%s). Fill in every TODO, in first person (I, never "
             "we); post the part above the reference section, then close the %s. -->" % (what, n, title, url, what),
             ""]
    if kind == "issue":
        lines.append("Thanks for reporting this. It's fixed in [v%s](%s)." % (version, rel))
    else:
        lines.append("Thanks for this pull request. I brought it into [v%s](%s), with you credited on the "
                     "commit." % (version, rel))
    lines += ["", "Point by point:", ""]
    for author, date, text in posts:
        if author == OWNER:
            continue
        for p in points(text):
            lines.append("- %s (%s, %s): TODO what I did / why not" % (short(p), author, date))
    lines += ["", "The changes: " + ", ".join("%s (%s)" % (s, c[:10]) for c, s in commits) + ".",
              "TODO link the public commit with the fix once it's exported (Legacy-Unbound's commits since the "
              "release before).", "",
              "I'm closing this; if anything is still off in v%s, reply here and I'll reopen it." % version, "",
              "<details><summary>Reference, not for posting: the %s and every comment</summary>" % what, ""]
    for author, date, text in posts:
        lines += ["#### %s, %s" % (author, date), "", text.strip() or "(empty)", ""]
    lines.append("</details>")
    return "\n".join(lines) + "\n"


def run(version, since, out, root=ROOT, get=fetch):
    """Writes the drafts; returns [(name, state)] for the summary."""
    refs = referenced(since, root)
    os.makedirs(out, exist_ok=True)
    rows = []
    for (kind, n), commits in sorted(refs.items()):
        name = "%s-%d.md" % (kind, n)
        path = os.path.join(out, name)
        if not os.path.exists(path):
            try:
                title, url, posts = thread(kind, n, get)
            except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
                rows.append((name, "not drafted: the public API didn't answer (%s)" % e))
                continue
            with open(path, "w", encoding="utf-8") as f:
                f.write(draft(kind, n, title, url, posts, commits, version))
        with open(path, encoding="utf-8") as f:
            todo = f.read().count("TODO")
        rows.append((name, "TODO left (%d)" % todo if todo else "ready"))
    return rows


def summary(version, since, out, root=ROOT, get=fetch):
    """release.py's lines: the replies to post after publishing."""
    rows = run(version, since, out, root, get)
    if not rows:
        return ["replies: no public issue or pull request named since %s" % (since or "the start")]
    lines = ["replies to post and close after publishing (%s, docs/release-checklist.md):" % out]
    lines += ["  %-14s %s" % r for r in rows]
    if any(s.startswith("TODO") for _, s in rows):
        lines.append("  drafts with TODO aren't ready: answer every point first")
    return lines


def self_test():
    tmp = tempfile.mkdtemp(prefix="release-issues-test-")
    try:
        def g(*a):
            subprocess.run(["git", "-C", tmp] + list(a), check=True, capture_output=True,
                           env=dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="noreply@github.com",
                                    GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="noreply@github.com"))
        g("init", "-q")
        for msg in ("Start", "Old fix\n\nLegacy-Unbound issue #1"):
            g("commit", "-q", "--allow-empty", "-m", msg)
        g("tag", "v1.0.0")
        for msg in ("Android: HTTP (issue #5) (#343)", "Black screen\n\nLegacy-Unbound issue #4",
                    "Fix\n\nLegacy-Unbound PR #9\n\nCo-authored-by: x <1+x@users.noreply.github.com>"):
            g("commit", "-q", "--allow-empty", "-m", msg)
        assert previous_tag("1.1.0", tmp) == "v1.0.0"
        refs = referenced("v1.0.0", tmp)
        assert sorted(refs) == [("issue", 4), ("issue", 5), ("pr", 9)], sorted(refs)

        def fake(path):
            n = int(re.search(r"/(\d+)", "/" + path.split("/", 1)[1]).group(1))
            if path.endswith("comments") and path.startswith("issues"):
                return [{"user": {"login": "dev"}, "created_at": "2026-12-02T00:00:00Z",
                         "body": "> quoted\nAlso the sound cuts out."}]
            if path.startswith("pulls"):
                return [{"user": {"login": "rev"}, "created_at": "2026-12-03T00:00:00Z", "path": "a.c",
                         "body": "Rename this."}] if path.endswith("comments") else []
            return {"title": "Thing %d" % n, "html_url": "https://example.invalid/%d" % n,
                    "user": {"login": "reporter"}, "created_at": "2026-12-01T00:00:00Z",
                    "body": "### What happened\n\nThe screen goes black on resume.\n\n### Device\n\n_No response_"
                            "\n\nAndroid\n\n- it stutters a lot\n- there is no sound\n- [x] I didn't attach game files"
                            "\n\n<img src=x>"}
        out = os.path.join(tmp, "replies")
        lines = summary("1.1.0", "v1.0.0", out, tmp, fake)
        assert any("issue-4.md" in l and "TODO left" in l for l in lines), lines
        text = open(os.path.join(out, "issue-4.md")).read()
        for want in ("The screen goes black on resume. (reporter, 2026-12-01): TODO", "it stutters a lot (reporter",
                     "there is no sound (reporter",
                     "Also the sound cuts out. (dev, 2026-12-02): TODO", "releases/tag/v1.1.0", "<details>",
                     "#### dev, 2026-12-02"):
            assert want in text, want
        for no in ("_No response_ (", "quoted", "- Android (", "attach game files (", "<img src=x> ("):
            assert no not in text.split("<details>")[0], no
        assert "Rename this." in open(os.path.join(out, "pr-9.md")).read()
        # An edited draft is kept, and ready once no TODO is left.
        with open(os.path.join(out, "issue-4.md"), "w") as f:
            f.write("I fixed it.\n")
        lines = summary("1.1.0", "v1.0.0", out, tmp, fake)
        assert any("issue-4.md" in l and "ready" in l for l in lines), lines
        print("release_issues self-test: PASS")
        return 0
    except AssertionError as e:
        print("release_issues self-test: FAIL %s" % e)
        return 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--version")
    ap.add_argument("--since", help="the previous release's tag (default: git describe)")
    ap.add_argument("--out", help="default build/release-replies/<version>")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if not a.version:
        ap.error("--version")
    v = re.sub(r"^[vV]", "", a.version)
    for l in summary(v, a.since or previous_tag(v), a.out or os.path.join(ROOT, "build", "release-replies", v)):
        print(l)
    return 0


if __name__ == "__main__":
    sys.exit(main())
