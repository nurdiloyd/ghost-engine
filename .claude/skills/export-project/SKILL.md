---
name: export-project
description: Export a Ghost Engine project as a game to hand out, through the running editor's commands - the editor checked as yours, the project opened, built and trusted, export_project for macOS or Windows (the prod export by default; the dev one, "<title> - Dev", with kind dev; the same but for what the project's manifest gives one of them in "exports"), then a short run of the export to see that it boots and quits cleanly, by run_export and stop_export when it has the agent server. Use when the user asks to export a project ("export al", "oyunu çıkar", "build to share"), to check an export runs, or when a project's own release skill says to follow this one.
---

# Exporting a project

The editor exports the project it has open, with the player and runtime
its own build carries (CLAUDE.md, "The Export button"). This skill takes
one export of one project and checks it runs. What a project adds around
an export (its version numbers, tags, release notes) is in that
project's own skill, which calls this one.

Commands go through the agent server: `python ghost-engine-source/dev.py
command <name> '<json>'` on Windows, `./ghost-engine-source/command-debug.sh
<name> '<json>'` on macOS, or `run_command` / `wait_for_command` when the
ghost-engine MCP tools are connected. Every raw request names its agent
(`X-Ghost-Agent`).

## 1. The editor

1. Always an editor of your own (CLAUDE.md, "ALWAYS AN EDITOR OF YOUR OWN"):
   one already open, the main checkout's on 9090 included, is never driven.
   Follow the `new-editor-window` skill (`dev.py open`, a new window from
   this checkout's build), or use your own space's editor (the `new-space`
   skill), and export from it.
2. Read its state (`dev.py command --state` with its port).
3. The export carries the editor's runtime and player. When master has
   commits the running editor was not built from that the game needs,
   build it first (`dev.py build`, `export-debug.sh`); that stops it.
4. `editor.exportPlatforms` says which platforms this editor can export
   for, and why not for the others.

## 2. The export

1. `open_project {"path": "<project directory>"}` unless `editor.project`
   is already it (`list_projects` names the known ones), then `build`.
   A build waiting on trust says so; `trust_code` builds it once the user
   has said the source is theirs (a project they made is).
2. `export_project`, with `platform` `"macos"` or `"windows"` (this
   machine's by default; `"windows"` from a Mac cross-builds) and `kind`,
   `"dev"` or `"prod"` (default prod wherever one can be made: every Windows
   editor; dev in a Mac's Debug editor, the only kind it makes for its own
   platform). The two hold the same files and module unless the project's
   manifest gives one of them something of its own in `"exports"`: the
   developers' code, the agent server (dev alone), an icon, a Steam app,
   paths left out (BUILD.md, "Dev and prod"). A Windows dev export's icon
   has the engine's red DEV ribbon by itself. What each holds is
   `show_export_popup`'s `kinds`. It takes minutes, longer than the scripts wait
   (70 s), so send it raw with a long timeout:

   ```bash
   curl -s --max-time 660 -H "X-Ghost-Agent: export" -H "Content-Type: application/json" \
     -d '{"name":"export_project","args":{"platform":"windows","kind":"prod"},"timeoutSeconds":600}' \
     http://127.0.0.1:<port>/command
   ```

   The port is the one `dev.py run` printed (9090 when it was free; on
   Windows any editor's endpoint file says it, and `dev.py command` finds this
   checkout's alone), the window's own for a `new-editor-window` window. A 202 answers an
   id: `curl -s --max-time 660 -H "X-Ghost-Agent: export"
   "http://127.0.0.1:<port>/command?id=<id>&timeoutSeconds=600"`.
3. `ok: false` says why: untrusted code, a failed build (its errors), a
   manifest whose `"exports"` an export does not understand (what it names is
   the project's to put right),
   "Close the running game first" when a player of the last export is open
   (ask the user to close it, then send it again), or `cancel_export`.
4. What it made, in `<project>/export/`, named `<title>` and then the
   manifest's `"version"` when it has one (`"version": 12` names it
   `<title> 12`), then ` - Dev` for a dev export. It replaces an
   export of the same name; one of another version stays beside it.
   - macOS: `<name>.app`, signed ad hoc; the answer says whether
     `codesign --verify` passed.
   - Windows: the folder `<name>/` (`<title>.exe`, the title alone, the
     runtime, Microsoft's C++ runtime DLLs, `PlugIns/`, `Resources/`).
     Made on a Mac it is zipped beside it as `<name>.zip`; made on Windows
     it is not zipped.

   The answer's `data` names the export as `path` with its `bytes`, its
   `kind`, whether it has the agent server (`agentServer`), and a
   zip as `archive` with its `archiveBytes`.

## 3. A short run

Nothing runs a Windows export on a Mac. An export with the agent server
(`agentServer` true: a dev one of a project that asks for it) runs this way:

1. `run_export {}` starts it beside the editor with a data folder of its
   own (`work/export-runs/<project id>/`, emptied first), never a player's
   saves. `ok: true` means it booted and its agent server listens; it
   answers its pid, port and log. `{"paused": true}` holds it from its
   first step, for an agent that `attach`es and steps it.
2. `stop_export {}` asks it to quit as its Quit does. Expect `exitCode` 0
   and `forced` false. Anything else: read the `lastLines` it answers and
   report them.

One without it, prod or dev, takes no commands and answers `run_export` with
that. Start its program by hand with `GHOST_DATA_DIR` naming an empty folder
of your own, so no player's saves are touched, `GHOST_MUTED=1` for silence,
and `GHOST_STEAM_RESTART=0` for a game on Steam, which would otherwise start
again inside Steam. Wait until its log (`logs/` in that folder) has no error
after the game came in, close its window (`CloseMainWindow` in PowerShell),
and expect exit code 0.

Leave the editor as you found it: go Home only if it was Home.

## Report

The export's path, its size (and the zip's, or the app's signature), and
the run's result. Say what was not done or not checked.
