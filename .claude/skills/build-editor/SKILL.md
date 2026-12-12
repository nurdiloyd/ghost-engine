---
name: build-editor
description: Build the engine's editor from the checkout you are in at the version version.txt already holds - dev.py build on Windows or export-debug.sh on a Mac, the bundle named for that number (a build never steps it; increase-version does, before), run in the background when it is a worktree's first (full) build, what it stopped and the number read from its output, the first error shown when it fails - and nothing else: no number stepped, no commit, no push, no editor opened. Used by new-version and merge-to-master for their build; use it directly when only a build is wanted ("derle", "build al", "editörü derle").
---

# Building the editor

One build of the checkout you are in, whatever branch it is on, at the
number `ghost-engine-source/version.txt` holds. What comes around it
(stepping the number first, committing it, pushing, opening the editor) is
the calling skill's. Talk to the user in Turkish.

## 1. Build

```bash
python ghost-engine-source/dev.py build      # Windows
./ghost-engine-source/export-debug.sh        # macOS
```

- **The number** is the one on `version.txt`'s first line: the build names
  the bundle for it and leaves the file as it was. A build at a number
  already built replaces the bundle that number named. A new number is the
  `increase-version` skill's, before this.
- **It closes** the checkout's editor, whoever is using it: a running
  program's files cannot be replaced on Windows. The windows `dev.py open`
  opened run copies of their own (since 2026-12-06) and are left running. Nothing is asked of any session first; a skill
  that must ask does so before calling this.
- **A worktree's first build** is a full one and takes many minutes: run it
  in the background and wait for it to end, never cutting it short.
- **The submodules** are not moved by it: it fetches only an empty
  `project-gui/`, and builds one that is not empty as its folder stands.

## 2. Read what it did

- Its first lines name every process it stopped (`Stopping ...`).
- Its last says the number, `-- Build version <n>` (`Build version <n>` on
  a Mac): the bundle is `GE <n> - Dev` in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) (`GE <n> - Dev
  (<name>)` from a worktree).
- Warnings (`warning`) and errors (`error`, `FAILED`) are read off it too.

## 3. When it fails

Show the user the first error, with its file and line. `version.txt` was
not touched by the build. Nothing is mended here: a fix is the work's own,
and what follows a failed build is the caller's.

## 4. Tell the user

In a line or two: the checkout and branch, the number `<n>` and its bundle
in the checkout's archive/releases (ghost-engine-workspace/export on a Mac), what it stopped, and any warning; or the first error.
