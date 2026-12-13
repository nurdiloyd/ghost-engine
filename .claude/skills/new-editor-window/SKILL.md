---
name: new-editor-window
description: Open a new Ghost Engine editor window of your own from a copy of the checkout's build, with its own data folder and agent port (dev.py open; always a new one, never one already open), drive it by its port, and close it - since an editor already open is never driven, whoever's it is (the user's, another session's, the main checkout's on 9090). Use whenever a session needs an editor to open a project, build, play or send input in and has no space of its own (new-space), or when the user asks for "a new window" or "ayrı bir pencere".
---

# A new editor window of your own

One checkout's editor answers on one port (9090 in the main checkout), and every
session that reaches it shares it: its open project, its run, its camera, its log
and its Play saves. A command sent to it lands in whatever someone else is doing,
and the user's own hands never show in its state. So an editor already open is
never driven, whoever's it is (CLAUDE.md, "ALWAYS AN EDITOR OF YOUR OWN"): every
session opens its own, a new window here, or a whole space of its own with
other code (the `new-space` skill).

Reads (`--state`, `/screenshot`, a command with `readsOnly`) are fine on any
editor; anything that changes something is sent only to your own.

## Open one (Windows)

```bash
python ghost-engine-source/dev.py open [<name>] [--project <directory>]
```

- It runs a COPY of this checkout's newest build (`archive\releases\GE <n> - Dev`),
  made in the window's own folder, `ghost-engine-workspace/editors/<name>/editor/`
  (about 600 MB, a few seconds; kept while it is that build), so that a build
  of the checkout's editor never closes it: work on a branch or in a worktree
  never runs the master editor's program (the user's rule, 2026-12-06). It
  runs it as a second
  process with `GHOST_DATA_DIR=ghost-engine-workspace/editors/<name>/` and
  `GHOST_AGENT_PORT` set to a free port from 9100, which it keeps in that
  folder's `work/agent-port`. It waits until the window answers, then says its
  pid and port.
- Always a new window. `<name>` defaults to `GHOST_AGENT`'s, else `beside`,
  and to `<name>-2` and on when that one is open. A name given whose window
  is open is refused: it is someone's, even your own from before, whose port
  you already have. A name whose window is closed opens its folder again,
  with its projects, built modules and trust.
- Beside its status dot, as every development editor does, it writes the branch
  and the title of the Claude chat using it, `master · <chat>`: yours once you
  drive it through ghost-mcp.py or dev.py, so the developer can tell whose
  window is whose.
- `--project` opens a project by path in it. Its code waits on trust there as in
  any new workspace: `trust_code` (or the user's "Build it") builds it.
- Drive it by its port: `GHOST_AGENT_PORT=<port> python ghost-engine-source/dev.py
  command ...`, `curl -H "X-Ghost-Agent: <you>" http://127.0.0.1:<port>/...`, or
  the MCP server's `attach <pid>` (`list_targets` lists it).

## What a window is and is not

- **Its own:** log (`editors/<name>/work/logs/`), project list, module cache,
  trust, theme and Play's saves (`work/game-saves/<project>/` under it, since
  `GHOST_DATA_DIR` keeps them apart, `Constants::KeepsGameSavesApart`). So Play
  there never touches the saves the master editor's Play keeps, which are the
  developer's in `~/Library/Application Support/<title>-dev/saves/`.
- **A worktree's project:** the editor names a project by its folder
  (`LocalDataService::LoadProject`), not by its manifest's `id`, which keeps
  its saves apart from the main checkout's, and writes the manifest's own
  `id` back as it was (`SaveProjectToDisk`).
- **Shared:** the build. `dev.py build`, `run` and `stop` close every editor of
  this checkout, windows included, since a running program's files cannot be
  replaced on Windows.
- **The first build** of a project in a new window compiles what its own object
  store lacks; later ones are as quick as anywhere.

## Tabs

Every window is a group of tabs in a window its shell owns
(editor-tabs-shell.md). The process `dev.py open` starts is that shell, and
the port it prints is the shell's: it draws Home, and a tab on Home is no
process (D10). `open_project` or `new_project` there opens the project in a
tab of its own, a whole editor process on a port of its own, and answers
with its pid and port (`followAgentPort`, which the MCP tools follow and
`dev.py open --project` prints); `go_home` in that tab ends it and leaves
Home to the shell. `new_tab {"background": true, "project": <dir>}` gives
you another project's editor behind the one in front (the answer's
`agentPort`; `attach` its pid), and `list_tabs` lists them. A tab's points and its `/screenshot`
begin under the strip, at its own top. The shell has an agent server of its
own (the endpoint file marked `shell`, `list_targets` says so): its
`/screenshot` is the whole window, strip and all, and `/input` to it is the
user's hand on the window. `dev.py close <name>` closes every tab of the
window and its shell. A second `dev.py open` of a name whose window is open
is refused, as before; a launch of the same build on that folder by hand
becomes a tab of it.

## Close it when done

```bash
python ghost-engine-source/dev.py close <name>
```

It closes the way the window's close button does, every tab of it (each going
Home first writes back what it holds), and ends any after 15 s if it has not
gone. The folder
stays, so the next `open <name>` is quick; delete `ghost-engine-workspace/editors/<name>/`
to forget it.

## macOS

`dev.py` is the Windows loop and `run-debug.sh` has no such command yet. By hand
(not yet tried), from the checkout:

```bash
mkdir -p ghost-engine-workspace/editors/<name>
open -n --env GHOST_DATA_DIR="$PWD/ghost-engine-workspace/editors/<name>" \
     --env GHOST_AGENT_PORT=<port> "$(ls -d ghost-engine-workspace/export/GE\ *\ -\ Dev.app | sort -V | tail -1)"
```

## Rules

- Never `dev.py run` to get a window: it closes the running editor first.
- Never open a project, build, press Play, move objects or send `/input` in an
  editor you did not open; open a window instead. If you already did, say so
  to the user: what you sent, and that Stop puts a run's world back.
- Never start a second editor on the same data folder without
  `GHOST_DATA_DIR` to get a window of your own: it shares the other editor's
  projects, trust and module cache, takes a port the system gives (not the
  one `work/agent-port` names) and writes `engine_execution-<pid>.log`, so
  scripts that read the folder's port or log reach the other editor.
