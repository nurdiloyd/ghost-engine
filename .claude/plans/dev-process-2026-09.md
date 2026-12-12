# Development process for agent-driven work (audit of 2026-09-18)

**Status:** closed (2026-09-19): Phase 0 done, Phases 1–3 dropped and kept as a backlog.

Produced by an 18-agent audit (six surveys → merge → one adversarial verifier per
finding, none refuted → synthesis). The question was how to make development of
`ghost-engine-source` and `bend-gui-source` with AI agents smoother and more
organised over the long term.

## Diagnosis

The code is sound. What was missing is the layer that lets an agent start correct
and finish provably: the files Claude Code auto-loads did not exist, the tracked
agent docs described a deleted "Spark Engine", and the only proof of a change was
"it linked and a screenshot looked right".

## Phase 0 — truthful starting point (DONE 2026-09-19)

- [x] Root `CLAUDE.md`: build/run/verify recipe, frame order, data flow, threading
      contract, decisions we will not re-litigate, conventions.
- [x] `.claude/settings.json`: permission allowlist for the routine commands and a
      PreToolUse hook (`.claude/hooks/guard-vendored.sh`) that blocks edits under
      `Plugins/` and `stb/`.
- [x] Stale files untracked: `.agents/**` (Spark Engine docs), `.agignore`,
      `.vscode/launch.json` (dead bundle path), `RemotePlay.html` (unreferenced),
      `.idea/`, `ghost-engine-source/.cache/` (clangd index of deleted sources).
      `.gitignore` pruned to entries that match something. The three real lessons
      from `development_history.md` moved into `bend-gui-source/ARCHITECTURE.md`.
- [x] Doc drifts fixed: Constants.h bundle-name comment, BUILD.md "cache variable",
      README bundle example / `update(entity, dt)` / ghost-scene-edit mention, prompt
      prose `mesh`/`color`/`collider` to match the JSON the parser reads.
      `ghost-engine-source/ARCHITECTURE.md` reduced to a pointer stub until Phase 2.
- [x] `Status:` headers on the four existing plans; roadmap bug list marked (3 fixed,
      1/2/4/5 open); stale paths and session references removed.

## Phase 1 — make the build tell the truth (one or two sessions)

- [ ] `option(GHOST_ENGINE_BUMP_VERSION ... OFF)` in `ghost-engine-source/CMakeLists.txt`
      wrapping the bump post-build step; keep the Debug bundle at the fixed name
      `Ghost Engine - Debug.app` when off (run-debug.sh loses its highest-number scan);
      move the increment into `export.sh` next to where it reads `version.txt`.
      Update BUILD.md "Version", the configure line, the output table, CLAUDE.md.
- [ ] Root CMakeLists: `CMAKE_EXPORT_COMPILE_COMMANDS ON`; pin sol2 to the SHA the
      cache already resolved (c1f95a7) instead of `main`.
- [ ] `CONFIGURE_DEPENDS` on both `file(GLOB)` calls; delete the reconfigure
      paragraphs in BUILD.md and the line in CLAUDE.md.
- [ ] `target_compile_options(... -Wall -Wextra -Wshadow -Wno-unused-parameter)` for
      GhostEngine and bend-gui; vendored include dirs as SYSTEM; fix first-party
      warnings once. No `-Werror`.
- [ ] Root `.clang-format` (LLVM, Allman, ColumnLimit 0, PointerAlignment Left,
      ReferenceAlignment Left, AccessModifierOffset -4, SortIncludes Never, IndentWidth 4)
      and `.editorconfig`; one `style:` commit over both `src/` trees excluding
      `Plugins/` and `stb/`, rebuild, hash into `.git-blame-ignore-revs`; PostToolUse
      hook running `xcrun clang-format -i` on edited `.cpp/.h/.mm`.
- [ ] Rewrite `rules.md`: Allman + full braces everywhere (now mechanical), descriptive
      names with two stated exceptions (BendGUI geometry `x/y/w/h`, Lua-facing `dt`);
      fill the two placeholder module sections with the real rules.
- [ ] Fix the four open AIService.cpp bugs: `/apikey` intercept before the
      push_back/Save; `--max-time 60 --connect-timeout 10` on both curl argv vectors;
      read `stop_reason` and surface `max_tokens` truncation; inspect the child exit
      status after `waitpid`. Tick them off in `roadmap-2026-07.md`.

## Phase 2 — a pass/fail signal agents can run (about two weeks)

- [ ] `Contexts/Game/SceneSchema.h` with the JSON keys as `constexpr const char*`, used
      by both parse paths and `SerializeSpec`; `ghost-engine-source/SCENE-CONTRACT.md`
      (~50 lines) listing the sync points.
- [ ] `g_isPlaying` → `SceneService::IsPlaying()/SetPlaying()`; delete dead
      `g_backupState`; `Infrastructure/MainThread.h` with a Debug-only
      `GHOST_ASSERT_MAIN_THREAD()` at the entry of SceneService/SceneRenderer/
      AIService::ProcessRequests/ProjectService mutators; ProjectService fields
      private behind a locked API; SceneSpec.h "POD" comment reworded to
      "no entt/sol includes, value types only".
- [ ] `ghost-engine-source/tests/` plain-assert executable over SceneParser, Input and
      an extracted `PhysicsStep.h`; `enable_testing` + `add_test`; a `check` custom
      target = ctest then smoke.sh; documented as the one command before "done".
- [ ] `ghost-engine-source/tools/agent.sh` (curl wrappers with `--max-time`),
      `GET /state`, reset `remoteInputActive` on a real cursor move, Debug-only
      `GHOST_ENGINE_SKIP_KEY_CHECK=1` so scripts get past Home offline,
      `ghost-engine-source/smoke.sh` (boot, screenshot magic + size, log grep, click
      Play, assert toggle line, kill). BUILD.md "Verifying a build without clicking"
      gets the full recipe.
- [ ] Rewrite `ghost-engine-source/ARCHITECTURE.md` (~60 lines, data flow and frame
      order, "last verified against commit"); extend the BendGUI one with the API list,
      coordinate contract and "drawing 3D inside a frame".

## Phase 3 — context-window ergonomics (as it hurts)

- [ ] Split `BendGUI.cpp` into Render/Text/Input with an internal header for the shared
      `s_*` state; de-duplicate `IsWordChar`, super-key checks, scroll-rect hit test.
      Pure-move commit first, de-dup commit second.
- [ ] Extract from `AIService.cpp`: `ArchitectPrompt.h`, `AgentServer.cpp`,
      `Infrastructure/ProcessRunner.cpp`; move the BendGUI key replay into UIService so
      AIService stops including BendGUI.h. Extract the chat panel and viewport code
      from `EditorUIProjectScene.cpp`.

## Deliberately not doing

GitHub Actions CI (billed macOS minutes, 380 MB dependency cache; the local `check`
target gives the same signal until a second machine or collaborator appears), an ADR
directory (rationale already sits in code comments; CLAUDE.md holds the list), a
reviewer subagent and build/smoke/export skills, a tracked git-hooks directory,
`-Werror`, a DEVLOG, `.gitmessage` and `.mailmap`.

## Log

### Status until 2026-11-15

> **Status: CLOSED** — Phase 0 done 2026-09-19. Phases 1–3 were dropped by the
> user's decision the same day ("bu kadar yeter"); they stay here as a vetted
> backlog to pick from, not as scheduled work.
