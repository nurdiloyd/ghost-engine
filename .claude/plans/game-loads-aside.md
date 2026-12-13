# A game's load beside the editor, not in its frame

**Status:** done (2026-12-13): merged into the engine's master (build 1287, module ABI 211) and project-sands' master (`853a1577`).

## Problem

The user (2026-12-13, "editor penceresini scale ederken takılıyor"): while
Desert Sweepers rebuilt, resizing the window left the tab's last picture
at its old size in a corner, and the tab strip called it "Home (not
responding)".

Measured in a window of its own (`dev.py open`, build 1285) on a copy of
Sands, the module cache cleared and `build` run, `/state` asked every
100 ms: no answer over 0.3 s while compiling, and one of 4.9 to 5.3 s,
three times out of three, the frame the built module came in. Its
sections: `editor: scene project` 4.9 to 5.2 s, `game: render` 3.9 s
(`CollectProjectBuild` runs inside it), `GameHost` 64 ms. A sampler of
the main thread's stacks (dbghelp's `StackWalk64` every few ms, the
module's own `.pdb` on the symbol path) put 727 of the 820 samples under
`GameHost::Reload` → `SandsGame::Load` in the dunes' future's `get()`: the
main thread waited for `Simulation::MakeTerrain` on its thread (S3 of
editor-performance.md M7 had made it a thread, but the load still waited
for it in the same frame). On a machine shared with other sessions'
editors and builds that wait was 4 to 5 s, which is the tab strip's
`kNotRespondingSeconds`. A resize only made it seen: the shell shows the
tab's last picture until the tab draws at the new size.

## Decisions

- D1 (the user, 2026-12-13, "editor görünümü build'ten etkilenmemeli,
  game görünümü henüz gelmediyse sadece no view yazsa yeterli"): the
  editor never waits for a game's load. A game may go on loading after
  `Load`, over frames (`IGame::ContinueLoading`, asked right after `Load`
  and once a frame until it answers true; the default answers true).
  While it loads, `GameHost` neither updates nor draws it, its commands
  are not registered, both views and the project map's Game card say "No
  view" ("no view" on the card), `get_state`'s `game.loading` is true, a
  picture waited for (`wait_for_assets`, a player's splash,
  `capture_frames`) is not whole, and a tab draws its frames without
  idling ("game loading" in `framesByPace`). What must meet a loaded game
  finishes the load at once (`GameHost::FinishLoading`): `Clear` (leaving
  the project, a rebuilt game replacing it, quitting) and a run's start (a
  player's `StartRun`, behind its splash). The editor's Play is not
  offered meanwhile (the button dimmed, the `play` command refused with
  why), so it never waits for a load in the editor's frame; going Home
  mid-load does, since a game's thread cannot be cut short. Module ABI
  211 (210 on the branch, taken by the Architect's removal on master
  meanwhile).

## Milestones

### M1. The engine (`claude/game-loads-aside`)

- `IGame::ContinueLoading` (`Runtime/Contexts/Game/IGame.h`), ABI 211
  (`GameModule.h`).
- `GameHost` (`GameHost.cpp`): `LoadGame` asks once after `Load`;
  `Update` asks each frame and returns while loading; `OnGameLoaded`
  registers the game's commands and logs how long the load went on when
  it took more than one ask; `FinishLoading` in `Clear` and `BeginRun`;
  `RenderActiveGame` draws nothing and notes a missing picture;
  `ActiveGameViewNotice` answers "No view"; the Scene view's framing waits
  for the load as it waits for the meshes.
- `get_state`'s `game.loading` (`GameHostCommands.cpp`); the Game card's
  picture (`EditorUIProjectSceneFlowMap.cpp`); the tab's pace
  (`TabService::WorkingReason`).

### M2. Sands (project-sands, `claude/game-loads-aside`)

`SandsGame::Load` starts the sounds and the dunes on their threads and
returns; `ContinueLoading` takes the dunes when they are made
(`MakeDunes`), then the sand and the sounds (`LoadSandAndSounds`), then
the run's objects (`MakeRunObjects`), a piece a frame, never waiting for
a thread.

## Acceptance

A rebuild of Desert Sweepers, the project open, leaves no `/state`
answer near a second, the views say "No view" until the world is in, and
then show it as before.

## Results

In this worktree's editor (build 1285), a copy of Sands at its branch,
the module cache cleared and `build` or `trust_code` run, `/state` asked
every 100 ms:

| | Longest `/state` | Longest frame of the load |
|---|---|---|
| Before (master) | 4.9 to 5.3 s, the frame the module came in | the same |
| After | 0.3 to 0.7 s, while the compiler held the cores; 0.08 s while the game loaded | 126 to 144 ms (`MakeDunes`' heights, `LaySand`) |

The load runs 4.8 to 7.7 s over 370 to 700 frames ("Sands loaded ... ms
after its Load" in the log). Before the Core's part of `MakeDunes` moved
to the dunes' thread its piece took 340 to 660 ms. The Scene view after
a load is the same, pixel for pixel, as after one with Sands' master
(which has no `ContinueLoading`: the default's path). While loading,
`game_state` is not a command, `play` is refused, and `go_home` waits for
the rest of the load (4.8 s) and goes Home.

## Log

- 2026-12-13: the hang found and measured (Problem); D1 decided; M1 and
  M2 made.
- 2026-12-13: verified (Results); committed in both repositories.
- 2026-12-13: merged, the engine first (ABI 211, since master's Architect
  removal took 210 meanwhile; build 1287), then Sands (its 455 tests pass;
  its module built in a window of master's build, loading over 1018 asks).
