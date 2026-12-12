---
name: update-space
description: Bring the checkout you are in up to its origin and get it ready for work - the main checkout on master or a worktree on its branch, the same way - what is not committed there and inside each of its submodules (project-gui) settled with the user (the project-workflow:check-space-changes skill), the branch pulled from its own origin, fast-forward only, and the submodules moved to what it records (one gone apart on purpose, a BendGUI change in progress, left and told), then the branch and its submodules checked against origin (the project-workflow:check-space skill), then the editor built from it at the number it holds (the build-editor skill: no number stepped, nothing committed or pushed), and what came and was done told, stopping where a step stops. Started by a new-version (the engine's, or a game's that follows it), it stops before that build, since its caller builds next. Use when the user asks to update, pull or get a checkout ready ("güncelle", "master'ı güncelle", "master'ı çek", "ilerlet", "worktree'yi güncelle", "update space"), when they ask whether it is up to date ("master güncel mi", "branch güncel mi"), or when Sands' `update-space` needs the engine's master first. Not the app's own updates (Sparkle, auto-update.md).
---

# Bringing a space up to its origin

Five steps, in the checkout you are in: the main checkout on master, or a
worktree on its branch, the same way. Merges are made on more than one
machine and pushed, so a checkout falls behind its origin; this brings it
forward with its submodules, checks that it is its origin's, and builds the
editor from it at the number it holds (the `build-editor` skill). Talk to
the user in Turkish; commits stay English.

## 0. The word

- "Güncel mi?" is a question: `git fetch origin`, then `git rev-list
  --left-right --count HEAD...@{u}` (ahead, behind) and `git log --oneline
  HEAD..@{u}`; answer, change nothing, and offer the update.
- "Güncelle", "çek", "ilerlet", or a skill that follows this one (the
  `new-version` skill's step 1) is the word for every step below: ask
  nothing it settles, but stop where a step says to.

## 1. What is not committed

Follow the `project-workflow:check-space-changes` skill: what is not committed in the
checkout and inside each of its submodules is shown, and the user says what
happens to each change: committed on its branch, set aside in a stash, left
as it is, or a stop. A stop there is a stop here. In the main checkout a
modified `ghost-engine-source/version.txt` is a build nobody counted: ask
whether to commit it as master's count or put it back.

## 2. Pull, and the submodules

1. `git branch --show-current` names the branch; a detached `HEAD` has
   none: stop and say so. `git rev-parse --abbrev-ref @{u}` names its
   upstream; a branch with none (never pushed) has nothing to pull: say so
   and go on to step 3, which reports it.
2. Note `git rev-parse HEAD` (the commit before) and, for each submodule,
   whether its folder stands at the commit the branch records (`git
   submodule status`: a space before the commit, not a `+`).
3. Pull:

   ```bash
   git fetch origin
   git pull --ff-only
   ```

   `--ff-only` refusing means the branch and its origin have gone apart:
   stop and show both sides (`git log --oneline @{u}..HEAD` and `git log
   --oneline HEAD..@{u}`). Merging them is the branch's own work.
4. The submodules:

   ```bash
   git submodule sync --recursive
   git submodule update --init --recursive
   ```

   only when every submodule stood at its recorded commit before the pull.
   `sync` carries a submodule's changed URL into the checkout's config (as
   `bend-gui` became `project-gui`); `update --init` fetches one the branch
   added and moves each to the commit the branch now records. A submodule
   that stood elsewhere (a BendGUI branch in progress in a worktree's
   `project-gui/`, CLAUDE.md "Repo map") is not moved: say so.
   `dev.py build` and `export-debug.sh` fetch only an EMPTY submodule: one
   whose commit moved is moved here, never by a build.
5. **A submodule the pull removed** (BendGUI's `bend-gui-source/`, when
   `project-gui/` replaced it) stays behind as an untracked folder. If `git
   -C <folder> status --short` and `git -C <folder> log --oneline --branches
   --not --remotes` both show nothing, it holds nothing of anyone's: say so,
   and delete it on the user's word. Anything there: show it and leave it.

## 3. Check the branch and its submodules against origin

Follow the `project-workflow:check-space` skill: is the branch exactly its origin's, and
has any submodule's folder gone apart from the commit the branch records?
It only says, and changes nothing. It succeeds when the branch is its
origin's (a branch never pushed when an origin branch stands at its very
commit) and no submodule has gone apart; commits not pushed yet, a branch
never pushed that no origin branch stands at, or a submodule left on a
branch of its own in step 2 make it fail, which is what a caller
(`new-version`) stops on, and step 4 too.

## 4. Build the editor

Only when step 3 succeeded, and only when no `new-version` started this:
the engine's `new-version` and a game's (Sands') follow this as their step
1 and build next themselves, so for them this stops after step 3, and a
game's folder never builds the engine's editor here.

Follow the `build-editor` skill: the editor built at the number
`version.txt` holds, which a pulled master already carries counted (its
merge stepped it). It closes this checkout's editor and its windows: ask
first, as the `merge-to-master` skill's step 2.3 does, when one may be
someone else's. No number is stepped, nothing is committed or pushed: a
new number is the `new-version` skill's. Then open the editor again when
it was open before (`dev.py run`).

## 5. Tell the user

In a few lines: what was done with what was not committed (a commit, a
stash to take back, what was left); the branch from which commit to which,
and what came (`git log --oneline --first-parent <before>..HEAD`); the
submodules moved, one left and why, and a removed one's folder; whether the
branch is now its origin's (step 3); the number step 4 built at and
what it stopped, or the first error, or that its caller builds next. Or where
it stopped and why. In the main checkout, a game's main folder
that follows this master is next: Sands' `update-space`.
