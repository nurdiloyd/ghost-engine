---
name: new-version
description: Build a new version of the engine's editor from the checkout you are in, whichever it is and whatever branch it is on - the checkout got ready first (the update-space skill: what is not committed, there and in its submodules, asked about, the branch pulled from its own origin with its submodules, and the branch and its submodules checked against origin) and a stop if that step failed (the project-workflow:continue-if-succeeded skill), the number stepped forward (the increase-version skill), the editor built at it (the build-editor skill: dev.py build on Windows, export-debug.sh on a Mac), the number stepped back down after the build whatever it did (the decrease-version skill), a stop unless the build succeeded (project-workflow:continue-if-succeeded), the last build's number written into version.txt, every change in the checkout committed on its branch, the new number among them (the project-workflow:commit-changes skill), the branch pushed to its own origin, and the number, what the build stopped and anything it warned of told. Use when the user asks for a new version of the engine ("yeni sürüm", "new version", "engine'i derle"), or when a change needs an editor built from it under a number of its own.
---

# A new version of the editor

The engine's version is the number on the first line of
`ghost-engine-source/version.txt`, and the bundle in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) is named for
it, `GE <n> - Dev` (`GE <n> - Dev (<name>)` from a worktree; BUILD.md
"Version"). A build carries the number it finds there and never steps it;
a new version is the number stepped forward, then a build at it. This does
both in the checkout you are in, the same way whichever checkout and branch
that is: the new number is in the checkout's archive/releases (ghost-engine-workspace/export on a Mac). Talk to the user in Turkish;
commits stay English.

## 1. Get the checkout ready

The checkout is the one you are in, whatever branch it is on. Before
anything else, follow the `update-space` skill: what is not committed,
in the checkout and inside its submodules, is settled with the user
(`project-workflow:check-space-changes`), the branch is pulled from its own origin,
fast-forward only, with its submodules, and the branch and its submodules
are checked against origin (`project-workflow:check-space`). Started by this, it stops after
its step 3 and does not build: this builds next. Where it stops, this stops
too. A change left as it is goes into the
build, and step 8 commits it with `version.txt`; one set aside is taken
back once the build is done: say so in step 10.

## 2. Go on only if step 1 succeeded

Follow the `project-workflow:continue-if-succeeded` skill for step 1. When step 1 failed,
this stops here: nothing is stepped or built. Step 1 failed when any of its
`update-space` steps did: the user chose a stop for what is not
committed (`project-workflow:check-space-changes`), the pull was refused (the branch and
its origin gone apart), or `project-workflow:check-space` did not succeed (commits not
pushed, commits on origin not here, the two gone apart, a
branch never pushed that no origin branch stands at, or a submodule gone
apart). Tell the user (step 10)
where it stopped and why.

## 3. Step the number

Follow the `increase-version` skill: `version.txt` goes from `<n>` to
`<n + 1>`, and below it `branch: <name>`, the branch this is on.

## 4. Build

Follow the `build-editor` skill: `dev.py build` on Windows,
`export-debug.sh` on a Mac, closing the checkout's editor and its windows
whoever is using them, and naming what it builds with the number step 3
took. Whether it worked or failed, step 5 follows.

## 5. Step the number back down

Whatever the build did, follow the `decrease-version` skill: `version.txt`
goes back from `<n + 1>` to `<n>`. The number is written again in step 7,
and only for a build that worked.

## 6. Go on only if step 4 succeeded

Follow the `project-workflow:continue-if-succeeded` skill for step 4, whose success is the
build having worked. When it failed, this stops here: `version.txt` is back
at `<n>` (step 5), and nothing is committed. Tell the user (step 10) the
first error and that the number is back at `<n>`.

## 7. Write the last build's number

Take the number the last build that worked carried from step 4's build
output alone: its `Build version <n + 1>` line (`-- Build version <n + 1>`
on Windows). Nothing else is asked, the bundles in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) included. Write
it into `version.txt`, with the branch below it:

```bash
python ghost-engine-source/next-version.py --set <n + 1>      # Windows
python3 ghost-engine-source/next-version.py --set <n + 1>     # macOS
```

## 8. Commit it

Follow the `project-workflow:commit-changes` skill: every change in the checkout goes into
one commit on its branch, `version.txt`'s new number among them, with the
message `chore(build): count the editor, built again on <branch>` (and a
body naming what else went in, when a change left in step 1 is there too).

## 9. Push it

Push the branch to its own origin, the upstream step 2 found it exactly
equal to, so origin holds the count too:

```bash
git push
```

On a network error, try again up to four times, waiting 2, 4, 8 and 16 s.
A push refused (origin moved since step 1) is not forced: stop and tell
the user what differs (`git log --oneline HEAD..@{u}`); the commit stays
here. The submodules are not pushed.

## 10. Tell the user

In a few lines: the checkout and branch, what was done with what was not
committed (and a stash to take back), whether the branch was its origin's
and its submodules where it records (and what differed, if it stopped
there), the version `<n>` and its bundle in the checkout's archive/releases (ghost-engine-workspace/export on a Mac), what the build
stopped, and the count's commit and whether it was pushed; or the first error.
