---
name: increase-version
description: Step the engine's version forward by one in the checkout you are in - ghost-engine-source/next-version.py takes the number on version.txt's first line to the next and writes the branch it is on below it - without building, committing or pushing (the calling skill builds at the new number and commits it). A build never steps the number, so this comes before any build that should carry a new one. Used by new-version and merge-to-master before their build; use it directly when the user asks for the number to go up ("versiyonu artır", "numarayı bir artır", "increase version").
---

# Stepping the version forward

The version is the number on the first line of
`ghost-engine-source/version.txt`, and below it `branch: <name>`, the branch
the number was taken on (BUILD.md "Version"). A build carries the number it
finds and never steps it. This steps it, and only that. Talk to the user in
Turkish.

## 1. Step it

```bash
python ghost-engine-source/next-version.py      # Windows
python3 ghost-engine-source/next-version.py     # macOS
```

It reads the first line, writes the next number and `branch: <name>` below
it (`git branch --show-current`; `detached at <commit>` for a detached
HEAD, `unknown` where git cannot read the checkout), LF and no BOM, and
prints `Version <n> on <branch>`. A first line that is not a whole number
stops it, naming what it found: show that to the user.

## 2. What it leaves

`version.txt` changed and not committed. What follows is the caller's: a
build at the new number (`build-editor`), then a commit of `version.txt`
alone. A number stepped and never built is stepped back down (the
`decrease-version` skill); one stepped twice before a build skips a
number, which harms nothing.

## 3. Tell the user

In a line: the number from and to, and the branch it was taken on.
