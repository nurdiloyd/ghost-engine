---
name: new-space
description: Make a new space of your own to work in - always a new git worktree of the engine on a branch of its own, based on origin's master, with its own build (the build-editor skill, at the number master holds), workspace, agent port and editor, the editor left closed until the work needs it, with no choosing and nothing shared with another session. Use whenever work starts or an editor is needed that nobody else touches ("yeni alan aç", "new space", "kendine alan aç", "editör aç", "worktree aç").
---

# A new space of your own

A space is a git worktree with its own editor: its branch, build, bundle,
workspace (projects, log, Play saves) and agent port. Nobody else's session is
in it, so nothing needs looking at first and nothing you do there lands in
someone else's work. This always makes a new one: it never reuses the main
checkout's editor, a window, or a worktree already there.

## 1. Make it

Follow the `project-workflow:new-worktree` skill's step 1: from the main checkout the
worktree made from origin's master on a branch of its own.
`<name>` is a few words of what the work is; `git worktree list` first, and
a branch or folder of that name already there is someone's: pick another.

## 2. Build it

In the worktree, follow the `build-editor` skill: the editor built at the
number `version.txt` holds, master's (the first build is a full one, run in
the background). No number is stepped and nothing is committed or pushed:
a new number is the `new-version` skill's, when the work wants one. Its
editor is left closed: it is opened (`dev.py run`) only when the work
needs it.

- Once opened, its editor answers on the port `dev.py run` prints: on
  Windows 9090 when it was free and any port when not, as every editor
  takes one (`dev.py command` and the MCP tools find it by its endpoint
  file); on a Mac the one in `ghost-engine-workspace/work/agent-port`, from
  9091. Drive it with `python ghost-engine-source/dev.py command ...` from
  the worktree, `GHOST_AGENT_PORT=<port>`, or the MCP server's `attach`. Tell
  the user the folder, the branch and the port; the editor writes `<name>`
  beside its status dot, and its bundle is `GE <n> - Dev (<name>)`.

## 3. What it is

- Its first build (step 2) is a full one, and fetches the `project-gui`
  submodule into the empty folder, at the commit master records. From then
  on no skill moves it. A change to BendGUI is made there, since there is
  no checkout of project-gui on its own: a branch inside it from
  project-gui's origin, `git -C project-gui fetch origin` and `git -C
  project-gui checkout --no-track -b <name> origin/master`, pushed there
  for Ghost Todo to try it (`project-gui:merge-to-master` has the rest).
- A build lands in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) as `GE <n> - Dev (<name>)` (`.app` on
  macOS), and the editor writes `<name>` beside its status dot, so the
  developer can tell the windows apart.
- The first `run` copies the main checkout's API key into its data folder
  (`%LOCALAPPDATA%\Ghost Engine Dev (<name>)` on Windows). Its editor is your own: nobody else's session
  reaches that port unless sent there.
- Its workspace starts empty: no projects. Open one by path (`open_project`),
  for instance the main checkout's `ghost-engine-workspace/projects/<project>`.
  That is the developer's project on disk: what the worktree's editor saves
  (its scene, a turn of the Architect) lands there, so copy the project into
  the worktree's workspace first when you mean to change it. A game with a
  repository of its own (Sands) gets a worktree of its own inside its folder
  (`.claude/worktrees/<name>` there, its CLAUDE.md), opened here by path; the editor
  keeps its `project.json` `"id"` as it was. Its Play saves are kept apart
  (`Constants::KeepsGameSavesApart`).
- A Claude Code session started in the worktree's folder gets the MCP tools
  pointed at that editor (its `.mcp.json`); from elsewhere, `attach` it by pid
  or port (`list_targets`), or `GHOST_AGENT_PORT=<port>` for `dev.py command`.
- `dev.py build`, `run` and `stop` there touch only that worktree's editors.
- A build carries the number `version.txt` holds and never steps it: a new
  number is the `new-version` skill's (stepped, built and committed with
  the work). Expect `version.txt` to conflict when
  the branch is merged (take the higher number).
