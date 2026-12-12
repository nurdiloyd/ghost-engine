# A project's skills for the agents that drive its editor and its exports

**Status:** active (2026-12-09): M1 to M3, the bridge's own data folder, Sands' first player skill and an agent's player in a window on master; `list_objects` filtered for an agent on the branch; next a Claude Code session approving an export's `.mcp.json`, and a run on a second machine.

## Goal

A game's own Claude Code skills live in the game's repository alone
(Sands: `project-sands/.claude/skills/`), and so far only a Claude Code session
opened in that folder sees them. An agent that drives the game through the
engine must see and use them too:

- an agent attached to an EDITOR (ghost-mcp.py) that has the project open,
  whatever folder its own session was opened in;
- an agent attached to a DEVELOPMENT EXPORT's player, on this machine or on
  any other the export is sent to, where there is no engine checkout, no
  Python and no game repository.

## Decisions

- **D1 (the user, 2026-12-08): the skills stay in the project's repository.**
  The engine carries none of a game's. An editor reads them from the open
  project's folder as they are; an export is a generated copy, made at
  export time, never edited.
- **D2 (the user, 2026-12-08): only development exports.** A shipping export
  carries no agent server (drive-exports.md D1), so it carries no skills and
  no bridge either.
- **D3 (the user, 2026-12-08): the bridge is the engine's own program, not
  Python.** A development export carries `ghost-agent.exe`, an MCP server over
  stdio written in C++ that finds the export's running player by its endpoint
  file (port and token), starts it when none runs, and hands its commands,
  its input, its screenshots and its skills to the agent. `ghost-mcp.py` stays
  the engine checkout's. The bridge is a console program of its own because
  the player is a GUI-subsystem one and should not load a game to answer stdio.
- **D4: which skills go where, by the skill's own frontmatter.**
  `ghost-targets: [editor, player]` (a YAML list, or one word). A skill with
  none is the editor's only: everything Sands has now (modelling, versions,
  merges) names repository paths and buckets, and must not leave with a game.
  The export copies only skills naming `player`, each whole folder, and warns
  of a file a skill names outside its own folder.
- **D5: where an export puts them.** At the export folder's root:
  `.claude/skills/<name>/`, `.claude/ghost-agent.exe`, `.mcp.json` naming the
  bridge, and a `CLAUDE.md` that says what the folder is. A Claude Code session
  opened in the export folder sees the skills as its own and has the bridge's
  tools; an agent elsewhere reads them through the tools. Windows only for now
  (the export there is a folder; a Mac export is a bundle).

## Milestones

### M1: the editor's skills through ghost-mcp.py

`ghost-mcp.py`: `list_project_skills` and `read_project_skill`. The skills
folder is the attached target's: an editor's `project.directory` +
`/.claude/skills` (its endpoint file has it, `TabService::PublishEndpointDetails`),
a player's `skills.directory`. `read_project_skill`'s description lists the
skills offered now, and the tool list is announced again when they change.

### M2: a development export carries its player skills and the bridge

`EditorUIExportScene::StartModuleExport`: for a Windows development export,
the skills naming `player`, the bridge, `.mcp.json`, `CLAUDE.md`. The player
writes `skills.directory` and `executable` into its endpoint file
(`PlayerMain.cpp`).

### M3: `ghost-agent.exe`

`src/AgentBridge/AgentBridgeMain.cpp`, a console target built in the Windows
kit beside GhostPlayer and carried in `windows-x64/development-tools/`.

## Acceptance

- In an engine session attached to an editor with Sands open, the Sands skills
  marked for the editor are listed and read.
- A Windows development export of a project with a player skill has the
  layout of D5; a Claude Code session opened in it lists the skill, and the
  bridge starts the game, plays it (keys, a click, a screenshot) and releases.
- A shipping export has none of it.

## Log

- 2026-12-08: planned with the user (D1 to D5).
- 2026-12-08: M1 to M3 built (Windows Debug, build 1247). Verified with a
  probe project "Skills Probe" (three skills: `play-test` marked player,
  `both` marked editor and player, `edit-only` unmarked) and an MCP client
  written for it in Python over stdio:
  - ghost-mcp.py against the worktree's editor (port 9098): offered `both`
    and `edit-only`, read `edit-only`, refused `play-test`;
    `read_project_skill`'s description listed the two.
  - `export_project {"development": true, "platform": "windows"}` laid out
    `.claude/ghost-agent.exe`, `.claude/ghost-agent.json`,
    `.claude/skills/{both,play-test}` (`checklist.txt` with it), `.mcp.json`
    and `CLAUDE.md`; `edit-only` stayed out; the log warned of `both`'s "../".
  - The export copied to a folder outside the workspace, ghost-agent.exe run
    from there: 15 tools; the skills listed and read, `edit-only` refused;
    `screenshot` with no game said to start it; `start_game` started it (its
    token used); `get_state` (a command by name), `press_keys`, `click`,
    `screenshot` (3840x2161 PNG saved) and `release` worked, the tools'
    list_changed came once the game listened; `stop_game` closed it with its
    save.
  - Not verified: Claude Code spawning `.claude/ghost-agent.exe` from
    `.mcp.json` (`claude mcp list` in the folder lists it "pending approval";
    the CLI could not run a prompt on this account), and a Mac-made Windows
    export (the cross-built kit builds the bridge too).
- 2026-12-08: merged into master (0017526c, counted 1248). A Sands player
  skill, `ilk-dakikalar-testi` (project-sands, branch
  `first-minutes-player-skill`), run step by step through a development
  export's `ghost-agent.exe` showed three faults, mended on this branch:
  - The game ran on the tester's own data folder
    (`%LOCALAPPDATA%\desert-sweepers-dev`): a run rewrote its
    `settings.json` (put back from a copy). `start_game` now takes `data`:
    `agent` (the default) gives the player `GHOST_DATA_DIR` =
    `%LOCALAPPDATA%\Ghost Engine\agent-runs\<project id>`, `fresh` the
    same emptied first, `player` the export's own folder, only when asked.
    The export's `CLAUDE.md` says so.
  - `screenshot` returned the window's PNG, 18 MB at 4K, too big for a
    client: it now asks `/frame?view=game` for a JPEG at most `width`
    (1568) across, 27 to 75 KB; `path` still saves the whole PNG.
  - The input lock outlived the bridge by the server's 120 s, so a session
    that restarted its tools was shut out by its own old name: the bridge
    lets the lock go when its stdin ends, if an answer showed it holding it.
  Verified on the export (Sands 46, Windows Debug): `start_game {"data":
  "fresh"}` played in `agent-runs\project-sands` (its `slot1.save`), the
  title, New game and slot 1, the sweep to memo 1 (80 cr), 146 kg weighed
  in at the Collection Point (credits 385.8, memo 2 done), the counter
  opened and closed, `release`, `stop_game` with its save; the screenshots
  JPEGs 960 across (the game's frame); after a bridge's exit the player's
  `lockHolder` was empty; the tester's saves and settings the same, file
  by file (md5), as before.
- 2026-12-09: the user: an agent that drives a player plays it in a window
  unless it needs the whole display. The player reads `GHOST_WINDOW_MODE`
  (borderless, fullscreen, windowed) in `WindowService::UseWindowForGame`
  as that session's mode, never kept (display.json is not written, a
  resized window's size not saved); the bridge's `start_game` and the
  editor's `run_export` take `window` (windowed, the default, borderless,
  fullscreen, saved). Sands' `ilk-dakikalar-testi` says to stay windowed.
  Verified on a Windows Debug development export of Sands 46: `start_game`
  with no `window` opened a 1280x720 window (the log's "GHOST_WINDOW_MODE
  asks for windowed"), `borderless` and `saved` the whole display
  (3840x2161), display.json never written in the agent's folder;
  `run_export {}` windowed the same, `run_export {"window": "tiny"}`
  refused.
- 2026-12-09: the user's list of an agent's plain moves in a game. The
  engine's part: `list_objects` (a runtime command, so an editor's and a
  player's, and an export's bridge tool) takes `contains`, `near` [x, z]
  with `radius` (nearest first, each with its `distance`) and `limit`, with
  `total` matched; no argument still lists every object. Sands' part is its
  own (`game_walk`, `game_carry`, `game_ui`, `game_teleport`'s `object`,
  the skill `temel-hareket`). Verified in a worktree editor and on a
  Windows Debug development export of Sands 46 through ghost-agent.exe:
  `contains "collection point"` 5 of 16, `near [-30, -40]` radius 12 the
  office's five nearest first, `contains "zzzz"` none.
