---
name: decrease-version
description: Step the engine's version back down by one in the checkout you are in - ghost-engine-source/next-version.py --back takes the number on version.txt's first line to the one before and writes the branch it is on below it (never below 0) - by writing the number, never by git restore, and without building, committing or pushing. Used by new-version and merge-to-master when a build at a number just stepped forward failed; use it directly when the user asks for the number to go down ("versiyonu azalt", "numarayı bir düşür", "decrease version").
---

# Stepping the version back down

The version is the number on the first line of
`ghost-engine-source/version.txt`, and below it `branch: <name>` (BUILD.md
"Version"). A number stepped forward for a build that then failed was never
built: this gives it back by writing the number one down, the way
`increase-version` wrote it one up. It never runs `git restore`, so nothing
else in the file or the checkout is thrown away. Talk to the user in
Turkish.

## 1. Step it down

```bash
python ghost-engine-source/next-version.py --back      # Windows
python3 ghost-engine-source/next-version.py --back     # macOS
```

It reads the first line, writes the number one below it and `branch:
<name>` (`git branch --show-current`; `detached at <commit>` for a detached
HEAD, `unknown` where git cannot read the checkout), LF and no BOM, and
prints `Version <n> on <branch>`. A first line that is not a whole number,
or one already at 0, stops it, naming why: show that to the user.

## 2. What it leaves

`version.txt` holding the number before. When that is what the last commit
holds, the file reads as committed (the branch line written back as it was,
on the same branch); otherwise it is changed and not committed, and what
happens to it is the caller's.

## 3. Tell the user

In a line: the number from and to, and the branch.
