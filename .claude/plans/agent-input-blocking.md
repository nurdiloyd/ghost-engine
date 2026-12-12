# Agent input blocking: nothing of the user's while an agent drives, but a double Escape

**Status:** active (2026-12-09): built and checked on branch claude/agent-input-blocking-8db0f3; waiting on the user's word to merge.

## Goal

The user's word, 2026-12-09: "editor'ü veya player'ı bir agent sürerken
user'ın hiç bir input'u kabul edilmemeli. sadece çift "esc" ile
devralınabilmeli". While an agent drives the editor or a player, none of the
user's input is taken; the user takes the app back with a double Escape.

## Decisions

- D1 (the user, 2026-12-09): while an agent drives (`AgentServer::IsDriving`:
  it holds the lock or sent input, a prompt or a command that changes
  something in the last 1.5 s, reads not counted since 2026-12-12; in the editor also
  the Architect playing the game, `AIService::IsDrivingGame`), the user's
  keys, characters, wheel, clicks, hover, window drag (`IsWindowCaption`) and
  gamepad are refused everywhere, the chat's layer included. This replaces
  input-layers.md's rule that the chat layer stays the user's while an agent
  drives. A key's release still goes through, so nothing held stays down.
- D2 (the user, 2026-12-09; the hold's shape chosen by the session): the one
  input taken is a double Escape, two presses within 0.5 s
  (`AgentServer::DoubleEscape`, never a repeat). It hands the lock to the user
  (`AgentServer::TakeOver`, holder `user`, a name no request may take): an
  agent's `/input`, `/exec` and changing commands get 423 with holder `user`,
  reads still work and do not count as driving, the Architect lets go of the
  game (`AIService::YieldGameToUser`) and its input and changing commands are
  refused. The user's own input keeps the hold (`KeepUserHold`); it lapses
  after 60 s without any (`UserHoldSeconds`), and the agent may drive again.
- D3 (the session): the shell's tab strip and the window's own buttons stay
  the user's while only a tab behind them is driven: a tab is an editor of
  its own, and the strip switches tabs without touching the driven one.
  Everything under the strip is the tab's, which refuses it and counts the
  Escapes itself. A shell an agent drives refuses its strip the same way.

## Milestones

- M1: `AgentServer` (`TakeOver`, `IsUserHolding`, `KeepUserHold`,
  `DoubleEscape`, the user's lease in `IsLeaseLive`, 423 hints by
  `LockedHint`, the device gamepad at rest in `PublishGamepad`), the editor
  (`EditorUI.cpp`: `IsAnAgentDriving`, `RefuseUserKey`, the parked pointer
  of both layers), the Architect (`AIService`: `YieldGameToUser`,
  `DescribeHolder`), the player (`PlayerMain.cpp`), and the MCP answers
  (`ghost-mcp.py`, `AgentBridgeMain.cpp`). Verified: see Log.

## Acceptance

- With an agent holding the lock, the user's typing, clicks (chat included)
  and wheel do nothing; one Escape does nothing.
- Two Escapes take it over: `get_state` says `lockHolder: "user"`, the agent's
  `/input` gets 423 holder `user`, the user's input works at once.
- 60 s with no input of the user's, and the agent drives again.

## Log

- 2026-12-09: written and built at the user's request (see Goal), build 1257
  on Windows. Checked in the worktree's own editor (port 9092) with the
  `X-Ghost-As-User` hook: an agent's pointer move took the lock; one Escape
  of the user's left it; a double Escape made `lockHolder` `user` and logged
  `[AgentServer] The user took over with a double Escape from takeover-test`;
  then the agent's `/input`, `toggle_chat` and `/release` got 423 holder
  `user`, `get_state` ran, an agent named `user` got 400; the hold lapsed
  after 60 s of no input. With a project open: the user's Ctrl+L and
  characters ("BLOCKED") reached nothing while the agent held the lock, and
  after a double Escape Ctrl+L opened the chat and "TAKEN" was typed into it
  (screenshots compared). First run found the hold kept alive by the cursor
  moving over other applications: a pointer now keeps it only over the
  window while it is in front. Not run: a player (its path compiled and
  mirrors the editor's), a gamepad, the Architect's game drive, a Mac.
- 2026-12-12 (branch claude/meshrenderer-input-fields-freeze-1f40c0): the
  user found typing in the Inspector's fields late, and characters lost.
  Their editor had 12 Claude sessions' MCP servers attached, and every read
  of theirs (`/state`, `/screenshot`, a command that only reads) made the
  editor driven for 1.5 s, dropping the user's characters and keys. Driving
  is now only an `/input`, an `/exec` or a command that is not `readsOnly`
  (`AgentServer::lastDrivingNanoseconds`). Checked in a window of the
  worktree's own (build 1262), five characters typed through the shell's
  `/input` into Desert's tilingX while another agent read `/state` every
  0.5 s: before, 1 of 8 arrived ("5"); after, all 5, also at every 0.2 s;
  with `set_gizmo_mode` (a changing command) every 0.5 s instead, 1 of 5
  arrived, as D1 means.
