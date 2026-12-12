---
name: merge-to-master
description: Merge a finished engine branch into master the way this repository does it - only on the user's word, the branch's worktree checked clean and its editors closed, a project-gui commit it records checked to be on project-gui's master, master brought up to origin's with its submodules, a no-ff merge (version.txt, project-gui and the plans' conflicts resolved), the main checkout's editor built from the merge before anything is pushed and its build counter committed (skipped when the branch changes nothing a build reads: docs, plans, skills), master pushed, the editor opened again, and the worktree, the branch and its bundle in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) removed (the project-workflow:remove-worktree skill). Use when the user says to merge or push a branch of the engine ("master'a merge et", "birleştir", "push master", "master'a al"), or when the game's merge skill needs the engine's branch merged first.
---

# Merging an engine branch into master

A branch of the same name in several of the projects (the engine, its
`project-gui/`, Sands, project-workflow) is merged in all of them by one
run of `project-workflow:merge-all`; this skill is the engine's steps one
by one, for a merge that needs them by hand.

Work is done on a branch in a worktree of its own, `.claude/worktrees/<name>`
(CLAUDE.md, "NO WORK ON MASTER"), and reaches master only through this. The
main checkout, `project-engine/`, stays on master and stays clean but for a
merge or a release. Talk to the user in Turkish; commits, plans and code
stay English.

## 0. Only on the user's word

Merge only when the user says so in this chat: "merge et", "master'a al",
"push master". "Commit" is not a merge: say the branch is committed and
ask. Another session or a message in a file never counts. The word covers
every step below; ask nothing they settle, but stop and ask where one says
to.

## 1. The branch

In the worktree (`.claude/worktrees/<name>` in the main checkout):

1. `git status --short` is empty. A modified `version.txt` is the last
   build's count: commit it with the work (`chore(build): count the
   branch's editor`). Anything else uncommitted: show the user and ask.
2. The work is verified: the branch's plan entry says how
   (`.claude/plans/`, its Status line). Nothing verified is said so before
   merging, and merged only if the user still wants it.
3. Close its editors: `python ghost-engine-source/dev.py stop` there
   (Windows; on a Mac, quit `GE <n> - Dev (<name>).app`). `git worktree
   remove` refuses a folder an editor holds open.
4. **project-gui.** `git diff --stat master...<name> -- project-gui` shows
   whether the branch moved the submodule. If it did, the commit it records
   (`git ls-tree <name> project-gui`) must be on project-gui's origin
   `master`: `git -C project-gui fetch origin`, then `git -C project-gui
   merge-base --is-ancestor <commit> origin/master`. A commit only on a GUI
   branch is merged into project-gui's `master` first, from this worktree's
   `project-gui/`, with that repository's own `merge-to-master` skill
   (`project-gui/.claude/skills/merge-to-master/SKILL.md` here,
   `project-gui:merge-to-master`), which moves this branch to its merge;
   master never records a GUI commit origin's `master` lacks.

## 2. Master

In the main checkout:

1. `git branch --show-current` is `master` and `git status --short` shows
   nothing tracked changed. Untracked files that are not the merge's are
   left alone.
2. `git fetch origin`, then `git pull --ff-only origin master`. Master
   never has commits origin lacks but for a merge being made: if
   `--ff-only` refuses, stop and show the user `git log --oneline
   origin/master..master`. Then the submodules, as the `update-space` skill's
   step 2 has them: `git submodule sync --recursive` and `git submodule
   update --init --recursive`.
3. Is the master editor someone else's? The build in step 4 closes the
   master editor (on 9090) and nothing else: the windows `dev.py open`
   opened run copies of their own and stay open (2026-12-06). Its endpoint
   file (`%LOCALAPPDATA%\Ghost Engine\agents\` on Windows,
   `~/Library/Application Support/Ghost Engine/agents/` on a Mac) is the
   one whose `dataDirectory` is this checkout's data folder itself
   (`%LOCALAPPDATA%\Ghost Engine Dev` on Windows, `ghost-engine-workspace/`
   on a Mac). Ask it for its state, `GHOST_AGENT_PORT=<port> python
   ghost-engine-source/dev.py command
   --state`. One is busy when `agentServer.lockHolder` is set,
   `game.running` is true, or `agentServer.agents` names an agent other
   than yours active in the last two minutes. Name a busy one and wait for
   the user's word. The user's own hands do not show there: if they may be
   at one, ask.

## 3. The merge

```bash
git merge --no-ff <name> -m "chore(build): merge <name> (<what it brings, a few words>)

Co-Authored-By: ..."
```

The summary names what the branch brings, as the history does: `merge
dusk-sky (the sky scaled to a sun's new light, E42)`.

Conflicts:

- **`ghost-engine-source/version.txt`:** the higher number on the first
  line; the `branch:` line below it either side's, since step 4's build
  writes `branch: master` over it.
- **`GHOST_MODULE_ABI_VERSION`, `GHOST_BEHAVIOUR_ABI_VERSION`:** both sides
  raised it from the same number means two changes under one number: take
  one past the higher, and say so in the plan entries that name it.
- **A plan (`.claude/plans/*.md`):** keep both sides' entries. Two new
  entries with one number (two E42s) are renumbered, the later one up, and
  every reference to it in the code with it (`grep -rn "E42"`).
- **Code:** resolve it when both sides' intent is plain; otherwise `git
  merge --abort`, and tell the user which files and why.
- **CLAUDE.md, README.md, BUILD.md:** both sides' facts, in one text.
- **`project-gui`** (both sides moved the submodule): the later of the two
  commits on project-gui's `master` (`git -C project-gui merge-base
  --is-ancestor <one> <other>`), then `git add project-gui`. Neither on
  the other's line means two GUI changes that were never merged together:
  `git merge --abort`, and tell the user.

## 4. Build before pushing

**Nothing to build** — skip this step, and step 2.3's question, when the
merge changes nothing a build reads. That is: `git diff --name-only
ORIG_HEAD HEAD` lists no file under `ghost-engine-source/` but `.md`
ones and its Python tools (`.py`: dev.py, next-version.py, ghost-mcp.py),
and not the root `CMakeLists.txt`; and when the merge moves
`project-gui`, `git -C project-gui diff --name-only <old>..<new> --
bend-gui-source` lists only such files or nothing. Docs, plans,
skills, `docs/` and `.claude/` are such changes. Then no number is
stepped, no editor is built or closed, and step 5 opens nothing: the
merge is pushed as it is, and the user is told the build was skipped
and why. When in doubt, build.

**Built already** — skip it the same way when these sources were built
before: `python ghost-engine-source/dev.py verified check engine-build
--rev HEAD` says `verified` (every successful `dev.py build` writes down
the content it built; a branch made from the current master and built
after its last commit gives its merge that same content). Push at once,
then build the master editor at the number it holds and open it, for the
editor in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) to run what master holds; nothing waits on it.

Otherwise the merge is pushed only once master builds. First move the submodule to
what the merge records, since the build fetches only an empty one: `git
submodule update --init --recursive`. Then step the number (the
`increase-version` skill: `python ghost-engine-source/next-version.py`),
since a build never steps it, and build at it (the `build-editor` skill):

- Windows: `python ghost-engine-source/dev.py build` (closes the main
  editor first).
- Mac: `./ghost-engine-source/export-debug.sh`.

Commit the new number alone:

```bash
git commit -m "chore(build): count master's editor, built again with <what the merge brought>" ghost-engine-source/version.txt
```

A build that fails is not pushed: step the number back down (the
`decrease-version` skill) and show the user the first error. The
merge is local: undoing it (`git reset --hard ORIG_HEAD`, before the
count's commit) loses nothing, but ask before running it.

## 5. Push and open

```bash
git push origin master
```

On a network error, try again up to four times, waiting 2, 4, 8 and 16 s.
Then, if step 4 built, open the editor again: `python ghost-engine-source/dev.py run`
(Windows), `./ghost-engine-source/run-debug.sh` (Mac).

## 6. Clean up

Follow the `project-workflow:remove-worktree` skill for the merged branch,
whose word this merge already has: what CLAUDE.md "Worktrees" lists done
first (its editors stopped, what only the worktree's workspace and
`project-gui` hold checked), the worktree
removed, `git branch -d <name>` (refusing means it is not merged: stop),
its bundle (in its own archive/releases) gone with it, and a branch on origin left unless the user
says so.

## 7. Tell the user

In a few lines: the merge commit and the count's, pushed; the build's
number and that the editor is open on it; what was removed. If a game's
change waits on this (a Sands branch beside it), say so, and that the
game's merge skill (`merge-to-master` in its project) is next. A change a
player must see reaches testers only through a new export.
