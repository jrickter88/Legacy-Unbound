# Hotfix releases

A hotfix is a release made from a release branch (`release/beta-1` for
0.9.0), not from main, with only the fixes it needs. The fixes land on main
first, as every change does, and are then cherry-picked onto a
`hotfix/<version>` branch, so nothing has to be merged back afterwards.

`tools/hotfix.py` does the git side and prints the rest. It never pushes,
tags or publishes.

## The version

No file in the tree holds the version. Each build takes it on its
configure line, `-DGDL_VERSION=0.9.1` (CMakeLists.txt; `dev` when it's not
set). It goes into every binary as `GDL_VERSION=0.9.1` and into gdl.nro's
NACP, and `tools/release.py` refuses a binary or build folder from another
version. So the version bump for a hotfix is configuring fresh build
folders with the new version. `hotfix.py finish` prints those lines with
the version filled in.

## Steps

```powershell
python tools/hotfix.py start --from release/beta-1 --version 0.9.1 --worktree C:\repos\gdl-port-wt\hotfix-0.9.1
```

This fetches origin, then makes `hotfix/0.9.1` from `origin/release/beta-1`
in a new worktree (one per thread). Without `--worktree` it switches this
checkout, which must be clean. It refuses a version that is already tagged
or is not above the last `v*` tag, and a branch that already exists. It
notes the release branch and its commit in the repository's git config
(`branch.hotfix/0.9.1.hotfixbase`).

From the hotfix worktree:

```powershell
python tools/hotfix.py pick 1a2b3c4 5d6e7f8
```

Each commit is cherry-picked with `-x`, so its message ends `(cherry picked
from commit ...)`. `pick` refuses merge commits (main squash-merges, so a
PR is one commit), commits that aren't on `origin/main`, and commits
already on the branch or already picked. On a conflict it stops: resolve
it, `git cherry-pick --continue` (the `-x` line stays), and pick the next
one. A pick that moves the decomp pin says so: run `git submodule update`
before building.

```powershell
python tools/hotfix.py finish
```

It checks that the tree is clean, that no cherry-pick is in progress, that
the decomp submodule is at the branch's pin, and that the version isn't
tagged. Then it runs the merge-back check: every commit since the release
branch must be on main, either the same patch (`git cherry`) or a commit
whose `-x` line names a main commit. A commit made only on the hotfix branch
is refused: land it on main first and pick it from there. Then it prints:

- the commits in the hotfix;
- the PC, Switch and Linux configure and build lines for `build/pc64-0.9.1`,
  `build/nx-0.9.1` and `~/gdl-linux/build-0.9.1`, with `-DGDL_VERSION=0.9.1`
  and `-DGDL_DATA_AT_RUNTIME=ON`;
- the `tools/release.py --version 0.9.1 ...` dry run for those folders,
  which also keeps the symbols (docs/symbols.md);
- the push of the branch. Pushing a branch is routine under the standing
  approval, but publishing the draft release (`release.py --publish`, then
  publishing it by hand on GitHub) and any tag stay the owner's steps.

A hotfix goes through the same release-candidate gate as any release
(docs/release.md, "6. The release-candidate gate") and the whole of
[release-checklist.md](release-checklist.md): the docs review, the release
notes' format, the clean or `gdl_gen`-first Ninja builds and the device
checks.

## Test

`hotfix_selftest` (ctest, `hotfix.py --self-test`) runs on a throwaway
repository. It checks that a bad version, a missing release branch, a
version not above the last tag and a second start are refused; that a merge
commit, a commit not on main and a second pick of one commit are refused;
that good picks carry the `-x` line and leave out the commits that weren't
picked; that `finish` passes; that it refuses once a commit is made only on
the hotfix branch; and that `pick` refuses off a hotfix branch.
