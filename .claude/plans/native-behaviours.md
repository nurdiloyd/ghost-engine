# Behaviours in C++ — the AI writes native code, the editor compiles it

**Status:** done (2026-09-27).

## Problem

An AI scene's behaviour is per-entity Lua: the `script` string of an entity
(`EntitySpec::script`, `SceneSpec.h`) defines `update(entity, dt)` and
optionally `onCollision(entity, otherName)`, compiled lazily by
`SceneService::InitializeScripts` into a `sol::environment` and called from
`SceneService::RunScripts` once per physics substep. Lua was in the first commit
(`d97f79b`); no plan records why. What it bought was behaviour that arrives as
text and runs without a compiler, inside a base + math sandbox.

What it costs:

- A second language in an engine that is otherwise C++ throughout, and a binding
  that has to be kept in step with every component (`SceneService::Bind`
  registers Transform, Physics and Render by member pointer; rotation needed its
  own table conversion, `MakeRotationTable` / `ReadLuaRotation`).
- sol2 in `Components.h` (`ScriptComponent` holds `sol::environment` and two
  `sol::function`s), so every game module that includes the components through
  `ghost-engine-api` compiles sol2's headers, and `ghost-engine-api` exports
  Lua's include directory.
- Threading and lifetime rules that exist only for Lua: `sol::state lua` before
  `entt::registry registry` (CLAUDE.md), no Lua userdata across `ApplyScene`,
  the `dt` naming exception to `rules.md`.
- It is used very little. Of the four scenes in the development workspace, one
  has a script. (Recounted 2026-09-27: nine scenes, three with scripts — the
  "add a blue sphere" chat and the rotation plan's fixtures `rotation-lua` and
  `rotation-pick`. D7 deletes all three.)

The ability to change behaviour DURING a run is not needed (decided with the
user, 2026-09-26), and it was already impossible: scene apply is frozen while
Play is on (`SceneService::Step`). So behaviour can be fixed at edit time,
which is what makes compiling it an option.

## Goal

An entity's behaviour is C++ the AI writes into the scene, compiled by the
editor into a dylib next to the project and loaded by `AiSceneGame` when the
scene is applied. It can do what a Lua script does today: move and push its
own entity, change its colour, read the keyboard, cast a ray, and react once
when it begins touching another entity. A compile error goes back to the AI
as a repair turn, and the user sees a sentence about it, not a wall of clang
output. The exported player carries the compiled dylib and needs no compiler.
When this is done, Lua and sol2 are out of the build.

What does NOT change: the scene is still data. `scene.json` holds the source
and is the thing saved, diffed and shown to the AI; the dylib is a cache built
from it. Native-game projects (Cities) are untouched — they already are C++.

## What we are giving up, written down so it is not rediscovered

These came up while choosing and were accepted. None of them has a fix inside
this plan; they are the price.

1. **There is no sandbox.** Lua opened `base` and `math` and nothing else, so a
   script could not reach files, the network or a process. A C++ behaviour runs
   with the user's own rights inside the editor. Nothing done at compile time
   closes that: code can always declare `extern "C" int system(const char*)`.
   The lint in D6 catches the model's accidents and is not a security boundary.
2. **A behaviour can take the editor down.** A null dereference or an
   out-of-bounds write in AI code is a crash of the whole editor, and a loop that
   never ends is a hang; Lua reported both as an error and disabled the script.
   D5 limits what is lost; it does not stop the crash.
3. **A shared project is now executable.** A project directory opened by path
   used to be data unless its manifest named a module. After this, its
   `scene.json` is source that gets compiled and run on open. D6 gates that.
4. **The editor needs a toolchain on the machine that runs it.** Clang and a
   macOS SDK, via Xcode or the Command Line Tools. The development machine has
   them. A person given the release editor may not.
5. **Each reply that touches behaviour costs a compile.** Measured on
   2026-09-26 (Apple clang 17, Xcode 26 SDK): a small behaviour file compiled
   and linked into a dylib in ~0.1 s when it includes only the standard library,
   and ~0.8 s when it includes `SceneService.h` (EnTT, sol2, glm). That is why
   D2 keeps the header behaviours see self-contained.

## Decisions to take first

**D1 — what does the AI write, and where does it live?**
Recommended: an entity gets a `behaviour` string in the scene JSON, replacing
`script`. It holds C++ that defines one struct named `Behaviour` deriving from
`ghost::Behaviour`, and may define helper functions and constants around it:

```cpp
struct Behaviour : ghost::Behaviour
{
    float speed = 5.0f;

    void Update(ghost::Entity& entity, float deltaTime) override
    {
        entity.transform.x += ghost::Input::Axis(ghost::Axis::Horizontal) * speed * deltaTime;
        entity.transform.z -= ghost::Input::Axis(ghost::Axis::Vertical) * speed * deltaTime;
    }

    void OnCollision(ghost::Entity& entity, const std::string& otherName) override
    {
        entity.render.color = "#FF3333";
    }
};
```

The editor wraps each entity's source in its own namespace
(`namespace ghost_entity_<index> { #line 1 "<entity name>" ... }`), so two
entities can each have a `Behaviour` and a helper called `Clamp`, and clang
reports an error as `Player:7:9: error: ...`. It then generates one
translation unit for the whole scene with a table from entity name to factory.
Struct members are the entity's persistent state. That is the same thing the
prompt teaches today with a `local t = 0` outside `update`, and like the Lua
state it is reset when Stop re-applies the scene.

The source stays in `scene.json`, so edit ops, `SceneParser::ApplyEdits`, hand
edits and the AI's view of the scene all keep working unchanged. Alternatives
considered: whole `.cpp` files beside `scene.json`, which gives the AI a second
channel and the edit ops a second format; or bare function bodies, which leave
no place for state or helpers.

*Decided 2026-09-27: the `behaviour` string and the `Behaviour` struct as
recommended, with the table keyed by SOURCE rather than by entity name.* As
first written, the table went from entity name to factory while the hash (D4)
covered only the sources, so renaming an entity kept the hash and loaded a
dylib whose table still carried the old name: the renamed entity lost its
behaviour. Instead each DISTINCT source gets one namespace
(`ghost_behaviour_<n>`) and the table maps a hash of the source text to its
factory; an entity finds its factory by hashing its own `behaviour`. So
renaming, reordering or duplicating entities never recompiles, two entities the
model gave one name cannot swap behaviours, and identical sources compile once.
`#line 1 "<entity name>"` names the first entity using the source, and a
diagnostic says which others share it.

**D2 — what can a behaviour see?**
Recommended: one self-contained header, `GhostBehaviour.h`, that includes only
the standard library (`<string>`, `<cmath>`, `<algorithm>`, `<array>`,
`<vector>`) and defines value types:

- `ghost::Transform` (`x y z`, `scaleX scaleY scaleZ`, `rotation` as the
  quaternion `rotation.md` settled on)
- `ghost::Physics` (`velocityX/Y/Z`, `mass`, `isStatic`, `restitution`)
- `ghost::Render` (`color` as a hex string)
- `ghost::Entity`, which holds those three plus `const std::string& name`
- `ghost::Behaviour`, with virtual `Update` and `OnCollision`
- `ghost::Input` (`IsDown`, `Pressed`, `Released`, `Axis`, and a `ghost::Key`
  enum in place of the string names)
- `ghost::Scene::Raycast`, `ghost::Scene::RotationAboutAxis`,
  `ghost::Scene::RotationFromEuler`

The runtime copies an entity's components INTO an `Entity` before each call and
copies the fields a behaviour may write back OUT after it. It checks them on the
way out, for example that the colour parses. Nothing in the header shares layout
with `Components.h`, so a component can change without the header changing, and
a behaviour still reaches only its own entity. The copying costs a few dozen
floats per entity per substep. The functions (`Input::*`, `Scene::*`) are
defined in `ghost-engine-runtime` and resolved when the dylib is loaded, through
`-undefined dynamic_lookup`, the way `cities.dylib` resolves its 176.

The header gets its own `GHOST_BEHAVIOUR_ABI_VERSION`. The dylib exports it,
the loader checks it, and it is part of the cache key (D4).

*Decided 2026-09-27: the header as recommended, but its functions reach the
engine through a TABLE the loader hands the module, not through
`-undefined dynamic_lookup`.* `GhostBehaviour.h` declares a plain struct of
function pointers (`ghost::HostApi`) and inline wrappers (`Input::IsDown`,
`Scene::Raycast`, ...) that call through it; the generated translation unit
exports `GhostBindBehaviourHost(const ghost::HostApi*)`, which `BehaviourModule`
calls before creating anything. The dylib is built with `-fvisibility=hidden`
and linked with undefined symbols as errors, so a helper the AI declares and
never defines is a LINK error at compile time — a diagnostic for the repair turn
— rather than a `dlopen` failure at load with a mangled name. The table's layout
is covered by `GHOST_BEHAVIOUR_ABI_VERSION`, and the dylib names no engine
symbol, so the runtime exports nothing new for it.

**D3 — where does the compiler come from?**
Recommended: `xcrun clang++`, with the SDK found the way `macos-sdk.sh` finds
it: `xcodebuild -version -sdk macosx Path`, then `xcrun --show-sdk-path`. The
CommandLineTools SDK's `tapi ... arm64e.x1` error is about linking frameworks,
and a behaviour dylib links none, so the Command Line Tools should be enough.
M0 checks that. `GhostBehaviour.h` is copied into the editor bundle's
`Resources/behaviour-sdk/` by a POST_BUILD step that runs BEFORE
`bump-version.sh` (the order is load-bearing, CLAUDE.md). The development build
and the release build both compile against the copy in their own bundle, never
against the source tree.

With no toolchain, a scene still loads and draws, but its entities have no
behaviour. The chat says so once, naming what to install, and the prompt is not
changed: the AI keeps writing behaviours the user can run once the toolchain is
there.

*Decided 2026-09-27: as recommended, plus two things found while reading.*
Detection asks `xcode-select -p` BEFORE running `xcrun` or `clang++`: on a
machine with neither Xcode nor the Command Line Tools, `/usr/bin/xcrun` and the
other shims open Apple's "install the developer tools" dialog, which the editor
must never do at boot. A clang that refuses to run (an Xcode licence not yet
accepted) counts as no toolchain. Detection runs on the compiler's worker, not
the main thread, because `xcodebuild -version -sdk` is slow. The development
machine has both Xcode and the Command Line Tools, so M0 tests the latter with
`DEVELOPER_DIR=/Library/Developer/CommandLineTools` in the compiler's
environment rather than by switching `xcode-select`.

**D4 — how is the dylib named, cached, loaded and let go?**
Recommended: name it by content.
`<project>/.behaviours/<hash>.dylib`, where the hash covers every entity's
source in scene order, `GHOST_BEHAVIOUR_ABI_VERSION`, the compiler flags and the
clang version string.

- An unchanged scene is never recompiled, including when the project is opened
  again.
- A new build never has the same path as a loaded one, which sidesteps both
  dyld's image cache and `GameLoader`'s per-path cache. Neither lets go of a
  path once it has seen it.
- Old files are pruned, keeping the newest few.

Loading is a new runtime class, `BehaviourModule`, not `GameLoader`, whose
"open once, never close" policy is right for a game and wrong here. On each
apply:

1. Destroy every instance through the module's own `GhostDestroyBehaviour`.
2. `dlclose` the old module.
3. `dlopen` the new one `RTLD_NOW | RTLD_LOCAL`.
4. Check the ABI.
5. Create an instance per entity from the name table.

macOS may keep a closed image mapped, which only leaks memory; the content
naming is what keeps it correct. This adds a rule beside the existing one:
**nothing may hold a pointer into a behaviour module across `ApplyScene`**,
just as nothing may hold an `entt::entity`.

*Decided 2026-09-27: content naming and `BehaviourModule` as recommended, but
the cache lives in the USER DATA directory, not in the project:
`Constants::UserDataDir()/behaviour-cache/<hash>.dylib`.* A dylib beside the
project could arrive with the project — zipped, or checked into git by someone
else — and its name matching the hash of its source proves nothing about what
it contains, so trusting the source (D6) would not be trusting the binary. With
the cache outside every project, the editor only ever loads a dylib it compiled
itself, and no project directory gains build output. The hash covers the
distinct sources (D1) in a fixed order, `GHOST_BEHAVIOUR_ABI_VERSION`, the
flags and the clang version string, so an unchanged scene — reopened, or in
another project — is never recompiled. Pruning keeps the newest files across
the whole cache; one pruned away is recompiled the next time it is wanted. An
apply whose hash is the loaded module's keeps the module and only recreates the
instances (Stop's re-apply is one). The exported player carries its dylib
inside its own bundle (M4) and loads it from there.

**D5 — what happens when a behaviour misbehaves?**
Recommended:

- A C++ exception thrown out of `Update` or `OnCollision` is caught at the call,
  logged with the entity's name, and disables that one instance. This is what
  `RunScripts` does for a Lua error today.
- A crash cannot be caught. What we can do is make it cheap: Play writes the
  project to disk before the run starts, so a crash during a run loses nothing
  the user made. M1 checks whether `StartUndoableRun` already guarantees this.
- A hang is left alone: no watchdog in this plan. A loop that never ends is
  easy to spot and to ask the AI to fix, and interrupting a thread safely is
  its own project.
- Compiling with sanitizers is not the default, but it is one flag if a crash
  needs chasing.

*Decided 2026-09-27: as recommended — instances are created when the scene is
applied (and when a compile lands for the applied scene), as M1 describes.*
Loading only when Play starts was offered and declined. What that accepts, in
writing: `dlopen` runs a behaviour's namespace-scope initialisers and creating
an instance runs its constructor, so AI code runs on every apply — opening a
project, every AI reply, Stop — not only during a run. A behaviour whose
constructor crashes therefore crashes the editor every time its project is
opened, and the way out is to fix `scene.json` by hand (or to open the project
with its code declined, D6, where the prompt offers that). `Update` and
`OnCollision` still run only while playing, as Lua's did.

**D6 — which sources are compiled at all?**
Recommended: two layers.

- **A lint before compiling**, a cheap text pass that rejects a source using
  any of these:
  - `#include` of anything but `GhostBehaviour.h` and the allowed standard
    headers
  - `extern`
  - `asm`
  - `#pragma`
  - `__attribute__`
  - names from a short list: `system`, `popen`, `fork`, `exec*`, `dlopen`,
    `fopen`, `std::thread`, `std::filesystem`, `getenv`

  A rejected source becomes a repair turn, the same as a compile error. It keeps
  the model honest; it does not stop a determined author, and the docs say so.
- **Trust per project.** A project the editor created is trusted. A project
  opened by path whose `scene.json` has behaviours is loaded WITHOUT them and
  shows one line: "This project has code. Run it?" The answer is kept in
  `Constants::KnownProjectsFile()` beside the path, and "no" leaves the scene
  inert but still editable.

*Decided 2026-09-27: both layers, with the lint made stricter and trust given
to the CODE rather than to the folder.*

- The lint rejects every preprocessor directive except `#include` of the
  allowed headers — no `#define`, `#if`, `#pragma` — and splices
  backslash-newline continuations before it scans, the way the compiler's first
  phase does. The plan's list let `#define` through, and token pasting in a
  macro assembles a banned name the scan never sees. It is still not a security
  boundary, and the docs say so; it keeps the model honest. What it does close:
  without it, `#include "/Users/<you>/.ssh/id_rsa"` would put that file's lines
  into clang's error, and the repair turn (M2) sends diagnostics to Anthropic.
- Trust is a record of the code approved, not of the path. For a project opened
  by path, the known-projects file keeps, beside the path, the hash (D4) of the
  behaviour sources the user said yes to — and every hash this editor itself
  produced for it, from an AI reply or an edit, since that code was written in
  the user's own session. Opening the project runs its code only when the
  current hash is on record; code that changed outside the editor (a `git
  pull`, another tool) asks again. Under per-path trust, one "yes" let a folder
  run whatever its `scene.json` said from then on. Projects under
  `Constants::ProjectsDir()` stay trusted outright, which includes a folder
  someone copies in there by hand — noted, accepted. The known-projects file
  moves from an array of paths to an array of `{path, trustedHashes}`, and an
  old array of strings still reads.

**D7 — what happens to Lua scenes?**
Recommended: none are converted automatically. In M1, `script` and `behaviour`
both work. In M3, `SceneParser::TryParseJson` stops reading `script` and logs,
once per entity, that the script was dropped. The one saved scene with a script
is rewritten by asking the AI to do it before M3 lands.

*Decided 2026-09-27: nothing is converted — the three projects whose scenes
still hold Lua (`add a blue sphere_2026-07-14_01-56-18`, `rotation-lua`,
`rotation-pick`, all in the development workspace and untracked) are deleted,
moved to the Trash so they can still be recovered.* The rotation fixtures'
checks come back as behaviour fixtures written for M1 (their expected numbers —
the Prober's `x = 73` when every check passes, a probe's `z = 20 + distance` —
are arithmetic, not a Lua run to compare with). `script` still parses until M3
and is dropped there with the log line above, for any Lua scene that turns up
from elsewhere.

## Milestones

### M0 — the compiler and the header, with nothing loaded

- `GhostBehaviour.h` in `ghost-engine-source/src/Runtime/Behaviour/`, as D2.
  - It needs a `static_assert`-style check that compiles it on its own, so it
    cannot quietly grow an engine include: a CMake target that compiles a `.cpp`
    containing only the include.
  - POST_BUILD copies it into `Resources/behaviour-sdk/` before `bump-version.sh`.
- `BehaviourCompiler`, an editor service registered through
  `Contexts::AppServices()`.
  - It finds the toolchain at boot (D3).
  - It builds the translation unit from a `SceneSpec` (D1).
  - It runs the lint (D6).
  - It compiles on a joinable worker thread, joined in `Shutdown`.
  - It hands back `{hash, dylibPath, diagnostics}` under a mutex.
  - It spawns clang with an argv through the same kind of helper as
    `RunProcessCaptureStdout` (AIService.cpp) and `RunStreaming`
    (EditorUIExportScene.cpp). Those two already overlap, so they merge into one
    `Process` helper in the runtime here, rather than a third copy being added.
  - Diagnostics are kept whole, not cut to the last line the way the export
    build's are.
- Acceptance:
  - A scene with one hand-written behaviour produces
    `behaviour-cache/<hash>.dylib` in the user data directory (D4), and the
    log prints the compile time.
  - A lint rejection (a `#define`, an `#include` of a file) produces a
    diagnostic naming the entity, and clang is never run for it.
  - Applying the same scene again compiles nothing.
  - A source with a syntax error produces a diagnostic that names the entity
    and its line.
  - The same with the Command Line Tools selected instead of Xcode
    (`DEVELOPER_DIR`, D3), or a note in BUILD.md saying why that does not work.

**Landed as** (2026-09-27, build 149, `GHOST_MODULE_ABI_VERSION` 25):

- `src/Runtime/Behaviour/GhostBehaviour.h` — the D2 header, `GHOST_BEHAVIOUR_ABI_VERSION` 1:
  value types, `ghost::Behaviour`, `ghost::Key` / `ghost::Axis`, and `Input` /
  `Scene` as inline wrappers over `ghost::HostApi` (the function table, D2's
  decision); `ghost::detail::host` is declared there and defined by the generated
  unit. `src/BehaviourSdkCheck/GhostBehaviourStandsAlone.cpp` is the
  `ghost-behaviour-sdk-check` OBJECT target the editor depends on; the POST_BUILD
  copy into `Resources/behaviour-sdk/` sits in the first POST_BUILD block, before
  `bump-version.sh`.
- `src/Runtime/Behaviour/BehaviourSource.{h,cpp}` — `Hash` (64-bit FNV-1a, 16 hex
  digits) and `IsPresent`, in the runtime because M1's loader finds an entity's
  factory by the same hash.
- `src/Runtime/Infrastructure/Process.{h,cpp}` — `RunStreaming` / `RunCapture`,
  replacing `RunProcessCaptureStdout` (AIService.cpp) and `RunStreaming`
  (EditorUIExportScene.cpp). Lines are no longer cut at 512 bytes, and the exit
  code comes back rather than the raw wait status.
- `src/Editor/Contexts/Editor/Behaviour/BehaviourLint.{h,cpp}` — D6's lint as
  decided; it also refuses digraphs (`%:` is `#`), unbalanced brackets (a source
  could otherwise close the namespace it is wrapped in) and a source with no
  top-level `struct Behaviour`, and it reports the allowed headers a source
  includes, which the generated unit hoists to its top.
- `src/Editor/Contexts/Editor/Behaviour/BehaviourCompiler.{h,cpp}` — the service
  (registered after AIService). One joinable worker finds the toolchain, then
  takes the newest `Request`; the main thread's `Update` logs what it queued.
  Hash inputs: generator version, header ABI, a hash of the bundle's
  `GhostBehaviour.h`, compiler path and version line, every flag, and each
  distinct source in hash order. Built in `behaviour-cache/building/<hash>-<pid>/`
  and renamed into place with its `.cpp` and `.dSYM`; the newest 16 are kept.
- Two things moved EARLIER than written: `EntitySpec::behaviour` /
  `EntityEditSpec::behaviour` and their read, merge and write in SceneParser.cpp
  (listed under M1) landed here, because the compiler builds from a `SceneSpec`
  and the acceptance compiles a scene — and with them the ABI bump. The prompt
  still says nothing about the field; that stays M2, as planned.
- The trigger is `SceneService::SetSceneAppliedHandler`, called at the end of
  every `ApplyScene` — a project opening, an AI reply, Stop — rather than a
  call from `AIService::ProcessRequests`, so no apply path can be missed. M1
  attaches from `BehaviourCompiler::Update`, where results arrive.
- Not yet: D6's trust gate (M1). M0 compiles the scene of any project opened,
  but loads nothing.

**Verified** (build 148, then 149 with two cosmetic fixes; fixtures
`behaviour-compile`, `behaviour-error`, `behaviour-lint` in the workspace):

- Boot: `[Behaviours] Compiler: Apple clang version 17.0.0 ... SDK .../MacOSX26.0.sdk`.
- `behaviour-compile` (Mover and Twin Mover sharing one source): `Compiled 1
  behaviour into e88fc66f0754ca13.dylib in 0.35 s`. The dylib exports exactly
  the four entry points and links only libc++ and libSystem, `minos 13.0`. A
  scratch host (dlopen, ABI check, bind a table, create by the hash of each
  entity's parsed `behaviour`, 60 `Update`s of 1/60 s) moved both cubes by
  2.0000 — the source's speed of 2 — and an unknown hash gave null.
- Play then Stop (Stop re-applies), and Home then reopening: `1 behaviour already
  compiled as e88fc66f0754ca13.dylib; nothing to compile` each time.
- `behaviour-error`: `Broken:5:47: error: expected ';' after expression`, with
  clang's caret, in 0.23 s; nothing left in the cache.
- `behaviour-lint`: `Loud:1:1: error: #define is not allowed ...` and
  `Loud:6:14: error: system is not allowed ...`, and no compile ran.
- Command Line Tools: the same bundle launched with
  `open --env DEVELOPER_DIR=/Library/Developer/CommandLineTools` found clang 21
  and the CLT's SDK, compiled the same scene as a different module
  (`1678e5b0cae0ac1d`, sdk 27.0) in 0.25 s, and the scratch host ran it
  identically. BUILD.md "Behaviours" records it.
- Also: the self-containment target fails the build when the header is given an
  engine include (`fatal error: 'Contexts/Game/SceneSpec.h' file not found`) and
  passes once it is removed; a scratch test of the lint (30 cases, including
  splices, raw strings, digit separators, digraphs and names inside strings and
  comments) and of `Process` (working directory, merged and separate stderr, a
  3000-byte line, a last line with no newline, stopping, a missing program)
  both pass; the editor's own rewrite of a fixture's `scene.json` on the way
  Home keeps its `behaviour`s; the API key still validates through `Process`
  at boot. Cities rebuilt against ABI 25: `run-tests.sh` 155 checks, 0 failed;
  it opens and unloads in the editor, and its `city.json` is byte-identical
  after.

### M1 — behaviours run, beside Lua

- `EntitySpec::behaviour` and `EntityEditSpec::behaviour` in `SceneSpec.h`,
  read, merged and serialised in `SceneParser.cpp` next to `script`.
- `BehaviourModule` in the runtime, as D4.
- `BehaviourComponent { ghost::Behaviour* instance; }`, created in
  `SceneService::ApplyScene` from the module attached for that scene's hash.
- Dispatch in `SceneService::StepPhysics` at the same point as `RunScripts`:
  before `ScenePhysics::Step` in each substep, so a velocity set in `Update` is
  integrated in the same substep.
- `OnCollision` from `DispatchCollisionBegins` and `CallCollision`, keeping
  their latch: called once per begin, keyed by `bodyId`, after the solver.
- `scriptEntity` becomes the entity whose behaviour is running, so
  `Scene::Raycast` still skips the asker.
- The editor applies a scene straight away and attaches behaviours when the
  compile lands, through `SceneService::AttachBehaviours(hash, path)`, called on
  the main thread from `AIService::ProcessRequests`'s drain.
- Play waits for a compile that is in flight: the button reads "Compiling…"
  and does nothing until it lands. That is usually under a second (Problem, 5).
- Opening a project compiles if its hash is not cached, behind D6's trust
  gate.
- Play writes the project first (D5).
- Bump `GHOST_MODULE_ABI_VERSION` (components and a runtime service changed).
- Acceptance:
  - A hand-written `scene.json` with a behaviour that moves a cube: `/objects`
    shows the cube's `x` rising at the rate the source says while Play is on,
    and back where it started after Stop.
  - A behaviour that sets `render.color` in `OnCollision`, dropped onto a
    static block: the pixel under it changes once, sampled with
    `pixels-debug.py`, and the log shows exactly one `OnCollision`.
  - A behaviour that throws: that entity stops, and every other entity keeps
    running.
  - A project opened by path from outside the workspace asks before compiling;
    after a yes it opens without asking; after its `scene.json`'s behaviour is
    changed on disk it asks again (D6).

**Landed as** (2026-09-27, build 153, `GHOST_MODULE_ABI_VERSION` 26,
`GHOST_BEHAVIOUR_ABI_VERSION` 2):

- `src/Runtime/Behaviour/BehaviourModule.{h,cpp}` — `Load` (dlopen `RTLD_NOW |
  RTLD_LOCAL`, the five entry points, the ABI check, `GhostBindBehaviourHost`),
  `Unload`, `CallbacksOf`, `Create`, `Destroy`. `GameLoader` is untouched.
- `BehaviourComponent` in `Components.h` (a forward-declared `ghost::Behaviour*`,
  the source hash, the callback bits, `isDisabled`), emplaced by `ApplyScene`
  for every entity with a `behaviour`.
- `SceneService`: the `ghost::HostApi` table (Input, `RaycastForBehaviour`,
  the rotation helpers); `AttachBehaviours(path)` / `DetachBehaviours()`;
  instances made in `ApplyScene` from the attached module and again when a
  compile lands (D5 as decided), destroyed through the module before
  `registry.clear()` and before `dlclose`; `RunBehaviours` right after
  `RunScripts` in each substep; `OnCollision` from `CallCollision`, inside the
  existing latch; `scriptEntity` is the asker for both. `InvokeBehaviour` copies
  in, calls, and copies back only finite numbers, a positive mass and a colour
  that parses as `#RRGGBB`, logging a refused write once per instance; an
  exception out of `Update`, `OnCollision` or the constructor is caught, logged
  with the entity's name and turns that instance off. A module that lands during
  a run waits for Stop. `AiSceneGame::Unload` detaches, so no project's code
  outlives it. The messages use `LogService::Log`: `LogService::Error` writes
  only to stderr, which the log file never sees (true of the Lua errors too).
- Found on the way: the generated unit now also exports
  `GhostBehaviourCallbacks` (generator 2, header ABI 2), read off the type with
  `ghost::detail::CallbacksOf`, so only the callbacks a behaviour defines are
  called — and only its `OnCollision` is logged. And the module hash left out the
  header's directory, which sits inside the bundle and carried its build number:
  every editor build recompiled every scene once.
- `BehaviourCompiler`: every `Request` takes a generation; `Update` attaches a
  successful result only if it answers the newest, and `IsBusy()` is the two
  generations disagreeing. `EditorUIProjectScene::PlayClicked` refuses while busy
  (`Play waits: the behaviours are still compiling.`) and the top bar shows
  `Compiling...` beside Play.
- D6: `ProjectService::IsActiveCodeTrusted` / `TrustActiveCode` over the
  known-projects file, now `[{"path", "trustedCode": [...]}]` (a bare string still
  reads as a path trusted with nothing; an older build reading the new file would
  skip its entries). Trust is recorded per SOURCE hash rather than for the scene
  as one: an AI reply carries every old source forward, so trusting "the scene
  the AI produced" would trust code the user had declined. The prompt, "This
  project has code. Run it?" with Run it / Not now, sits in the top bar between
  Play and Export, off the viewport so a click on it picks nothing. Not now lasts
  for the visit (`OnProjectOpened` from `EditorUIHomeScene::EnterProject`), and
  Stop's re-apply does not ask again. Left for M2, with the prompt that makes the
  AI write behaviours: recording the sources an AI reply ADDS as trusted.
- "Play writes the project first" needed no code: every path that changes the
  authored scene already writes it — `CommitTransformEdit` (a drag, a closed
  field, undo, redo) and an AI reply's own save in the worker — and Play closes
  an open field before it starts. `PlayClicked` says so.

**Verified** (fixtures `behaviour-compile` + a `Lua Mover`, `behaviour-collide`,
`behaviour-throw`, `behaviour-slow`, and `outside-behaviours` in the session's
scratchpad, opened by path; numbers from `/objects` against the wall clock):

- Motion: during Play, Mover and Twin Mover (source speed 2) moved at 1.990 m/s
  and the Lua Mover (1) at 0.995 m/s over 2.29 s — the same 0.5 % below for all
  three is the wall clock, the ratio is 2:1 — and Stop put all three back at
  their starting x. Lua still runs beside behaviours.
- Collision: Faller (restitution 0) came to rest at y 1.395 on Block's top
  (1.4); the pixel on its face read rgb(37, 76, 195) before Play and
  rgb(195, 37, 37) after the landing and 30 frames later — #3366FF and #FF3333
  under the same light — and the log has exactly one `OnCollision: Faller
  touched Block`.
- Throwing: Thrower moved 29 steps of 2/60 (0.967) and stopped at x −2.033 on
  the step its timer passed 0.5 s (`threw in Update: the thrower gave up`);
  Steady kept 1 m/s to −1.017 at 1.98 s; Bad Start, whose constructor throws,
  was never made (`threw while it was being made`) and never moved; Scribbler's
  NaN `y` and "red" were refused (logged once) while its `z` moved at 1 m/s.
- Play waits: clicked 0.04 s after opening the slow fixture, Play logged `Play
  waits` and did not start; the compile took 2.65 s; the next click ran it. The
  top bar read `Compiling...` meanwhile.
- Trust: opened by path, the project logged `Not compiling 1 behaviour ...
  Asking.` with nothing compiled; a Play then left its cube at x −2.000; Run it
  wrote the source's hash under `trustedCode`, attached, and a Play moved the
  cube to 0.067 in a second; reopening did not ask; after its source was changed
  on disk with the project closed it asked again; Not now logged `Declined`, a
  Play left the cube still, no `.cpp` in the cache holds the new source, and
  Stop did not ask a second time.
- Across builds: build 153 found build 152's `d67a7287e20c3406.dylib` for the
  same scene and compiled nothing.
- Cities rebuilt against ABI 26: 155 checks, 0 failed; it opens in the editor
  and its `city.json` is byte-identical after.

### M2 — the AI writes it

- `kArchitectSystemPrompt` (AIService.cpp) loses its Lua sections (lines
  ~115–144 today: script field, onCollision, the sandbox paragraph, INPUT API,
  SCENE QUERY and the worked example) and gains the same ground in C++:
  - the `behaviour` field and the `Behaviour` struct shape
  - what may be written back
  - `Input` and `ghost::Key`
  - `Scene::Raycast`
  - the one-time `OnCollision`
  - "state is a member"
  - the allowed headers
  - a worked example (D1's)

  It also gains what C++ needs that Lua did not: no raw pointers kept across
  calls, no `new` without a matching owner, and no loops without a bound. This
  is a scene-contract change, so every sync point moves in the same commit
  (CLAUDE.md).
- The repair turn: a lint rejection or compile error goes back to the AI as a
  follow-up message holding the diagnostics mapped to entity names, at most
  twice per user message. Then the chat shows one plain sentence ("The
  Player's behaviour didn't compile") and the scene runs without it.
- Acceptance, through `/exec`, `/input` and `/objects`:
  - "a cube I steer with the arrow keys that turns red when it hits the wall":
    right arrow held for one second moves it by about the speed its source
    names, and it turns red on contact.
  - "make a ball that bounces higher every time it lands": `/objects` shows
    successive peaks rising.
  - A prompt engineered to produce a compile error on the first try (for
    example by asking for a library the header does not offer) ends in a scene
    that runs, after at most two repair turns, with the turns visible in the log.

**Landed as** (2026-09-27, build 158; no ABI change — `IGame`, the components
and `GhostBehaviour.h` are as M1 left them):

- `kArchitectSystemPrompt`: the component line, the schema's example field and
  every Lua section (the script and onCollision bullets, the sandbox paragraph,
  the isStatic advice, INPUT API, SCENE QUERY, the worked example) are replaced
  by a BEHAVIOURS section — the field and the struct, `Update` before physics,
  the one-time `OnCollision`, state as members, what may be written back and what
  is refused, pushing versus placing, the keyboard and `ghost::Key`,
  `Scene::Raycast` and the rotation helpers, the allowed headers, writing it
  safely (no kept pointers, no new/delete, bounded loops, checked divisors and
  indices), the house style, the repair turn — and D1's worked example. Every
  behaviour the prompt shows passes the lint and compiles (checked from the
  source). Two sentences were added because the live checks below failed
  without them: how to notice a landing (the ground calls no `OnCollision`, so
  keep last step's `velocityY` as a member), and gravity's 9.8 with setting
  `velocityY` to `sqrt(19.6 * height)` for a height rather than adding to it. The
  other sync points: SceneSpec and SceneParser have read `behaviour` since M0;
  `script` still parses and the Lua binding still runs until M3.
- The repair turn, in the reply worker (`AIService.cpp`: `AskArchitect`,
  `ParseReplyScene`, `RepairRequest`, `CompileFailureSentence`): a reply's scene is
  compiled on the worker through the new `BehaviourCompiler::CompileNow` before it
  is handed over; a lint or compile failure goes back as a follow-up user message
  holding the diagnostics, at most `kRepairTurnLimit` (2) times; after that the
  chat gets one sentence ("The behaviour of Player didn't compile, so this scene's
  behaviours are off until they do.") and the scene is applied as it came. A
  repair's edit block is applied on top of the FAILED reply's scene, not CURRENT
  SCENE — found live: applied on CURRENT SCENE, the model's "update Hopper" hit a
  scene where Hopper had never been applied and the project was left empty. No
  compiler at all is said in the chat once per run. The worker logs through
  `AIService::QueueLog`, drained by `ProcessRequests`, since the log's tee buffer
  is not thread-safe; its own compile results are logged too.
- D6's deferred part: the sources a reply ADDS (not in the scene it was asked
  against) are recorded as trusted for the project it was written in,
  `ProjectService::TrustCode(directory, …)`, before the scene is handed over;
  carried sources keep their standing, and the worker never hands clang code the
  project has not trusted. The known-projects file is now read and written under
  a lock of its own, since two threads touch it.
- `CompileNow` shares `Compile` with the worker; build folders are
  `<hash>-<pid>-<n>` so the worker and `CompileNow` never build into one.
- Found on the way, older than this plan: no `Pressed` or `Released` edge reached
  a substep — Lua's `input.pressed` included — since `c9a3625`, because
  `GameHost::Update` runs `Input::BeginGameFrame` for every game, which emptied
  the latches the AI scene's `BeginScriptStep` then promoted. `BeginGameFrame`
  now also keeps the frame's edges, while a game is being played, for the first
  substep that runs (`Input.cpp`); a native game's per-frame edges are
  unchanged.
- D7 needed no AI rewrite: the one chat scene with Lua was deleted.

**Verified** (real Claude calls through `/exec`; numbers from `/objects`, the
log and pixel counts):

- Steering ("a cube I steer with the arrow keys that turns red when it hits the
  wall", build 154): a 7 s reply with a Player at speed 5 and a static Wall at
  z −8; during Play, Right held 1.00 s moved it from x 0 to 5.000; Up held 1.40 s
  took it to z −7.000, the log has one `OnCollision: Player touched Wall`, and
  the frame went from 40655 bluish and 0 reddish sampled pixels to 0 and 9498.
  Stop put it back at the origin.
- Bouncing higher: on build 154 the model boosted the ball only within 0.05 of
  the floor while falling, which the physics bounce skips past — flight peaks
  8.1, 3.2, 1.4, 1.9, 4.6, 10.3, 4.0; on 155, told how to notice a landing, it
  added a fixed 2 m/s, which a restitution of 0.6 turns into a fixed point —
  peaks settled at 1.7; on 156, told the height formula, it raised a target
  height by 1.5 per bounce and set the speed from it — peaks 6.41, 7.90, 9.39,
  10.88, 12.38, each higher than the last.
- Repair: asked for `<chrono>`, the model declined by itself (the prompt doing its
  job, but not a first-try error); asked to paste user code with a missing
  semicolon verbatim, build 157 logged `The reply's behaviours did not compile
  (Hopper:1:176: error: expected ';' after expression); repair turn 1 of 2.`, then
  `compiles (compiled in 330 ms)` and `compile after 1 repair turn`, and applied
  Hopper with its behaviour; the chat shows one line of prose. On 158, a Space
  tap while stopped did not carry into the run, one tap lifted Hopper by exactly
  1.000, and a tap held for 20 frames by exactly one more.
- Giving up after two repairs was not reached live: told to resend broken code
  unchanged, the model fixed it instead. The sentence builder was run offline
  on five diagnostic shapes (one entity, two, the "making its Behaviour" line, a
  link error naming none, three).
- AI-added trust: in the outside project, with its source declined, "add a
  second cube named Spinner … that spins" recorded Spinner's source
  (`ffa3056066ea4743`) and not the declined one (`3427623396fb4bfa`), so the
  apply still asked; Run it recorded both, compiled 2 in 0.33 s and made both.

### M3 — Lua leaves

- Delete from `SceneService`:
  - `ScriptComponent`
  - `InitializeScripts`
  - `RunScripts`
  - `BuildEntityTable`
  - `Bind`'s usertypes
  - `RegisterInputApi`
  - `RegisterSceneApi`
  - `MakeRotationTable` and `ReadLuaRotation`
  - the `sol::state lua` member and its ordering comment
- Drop `lua` and `sol2::sol2` from `ghost-engine-runtime` and
  `ghost-engine-api`, their `FetchContent` blocks in the root `CMakeLists.txt`,
  and `lua_src:LUA_SRC sol2:SOL2` from `export.sh`.
- `Input::BeginScriptStep` becomes `Input::BeginBehaviourStep`.
- `SceneParser` drops `script` (D7).
- Docs:
  - README.md: lines 5, 30, 64 and 78–79. While there, fix the stale iOS export
    sentence beside them.
  - BUILD.md: line 39.
  - CLAUDE.md:
    - What this is, and the data-flow line
    - the threading contract: the `sol::state` rule goes, and the
      behaviour-module rule from D4 comes in
    - the Lua sandbox decision becomes this plan's decisions
    - the sync-point rule names `GhostBehaviour.h` and the `Behaviour` dispatch
      in place of "the Lua binding"
  - `rules.md`'s `dt` exception goes with it: behaviours say `deltaTime`.
  - Comments in `IGame.h`, `GameHost.cpp`, `AiSceneGame.cpp`, `EditorUI.cpp`
    and `Input.h`.
- Mark `p2-lua-input-api.md` superseded by this plan. Tell `rotation.md` that
  its "a script can spin a coin" goal is now met by `Transform::rotation` in
  `GhostBehaviour.h`.
- Bump `GHOST_MODULE_ABI_VERSION` again (`Components.h` loses sol2). Rebuild
  Cities against it and check it opens.
- Acceptance:
  - `grep -rn 'sol::\|<sol/\|lua' ghost-engine-source/src` finds nothing but
    history in comments that were meant to stay.
  - A clean configure fetches neither.
  - Every M1 and M2 acceptance check passes again.
  - Cities opens and builds a road.

**Landed as** (2026-09-27, build 160, `GHOST_MODULE_ABI_VERSION` 27):

- `SceneService` has no Lua left: `ScriptComponent`, `InitializeScripts`,
  `RunScripts`, `BuildEntityTable`, `Bind`'s usertypes, `RegisterInputApi`,
  `RegisterSceneApi`, `MakeRotationTable`, `ReadLuaRotation`, `ReadLuaVector` and
  `sol::state lua` with its ordering comment are gone; `CallCollision` is the
  behaviour one; `scriptEntity` is `behaviourEntity`. `ScriptComponent` and the
  sol include left `Components.h`, which is what takes sol2 out of every game
  module's compile.
- `lua` and `sol2::sol2` are off `ghost-engine-runtime` and `ghost-engine-api`, the
  two `FetchContent` blocks are out of the root `CMakeLists.txt`, and
  `lua_src:LUA_SRC sol2:SOL2` out of `export.sh`.
- `Input::BeginScriptStep` is `Input::BeginBehaviourStep`.
- D7: `EntitySpec::script` / `EntityEditSpec::script` are gone.
  `SceneParser::TryParseJson` takes an optional `outDroppedScripts`, and
  `AiSceneGame::Load` logs `[SceneParser] Dropped the Lua script of <name>` once
  per entity for each load. It is not logged from the parser itself because the
  parser also runs on the reply worker, where nothing may log. The file keeps the
  inert text until the scene is next written from its spec — the editor writes
  back the text it read unless something edits it, which is fine and was checked.
- Docs: CLAUDE.md (what this is, the data flow, the threading contract — the
  `sol::state` rule gone, the registry/module rule and the worker's compile in —
  the Lua decision rewritten as the behaviours decision, and the sync-point rule
  naming `GhostBehaviour.h` and `GHOST_BEHAVIOUR_ABI_VERSION`); README (the
  dependencies, the main-thread line, the repo map's stale "iOS export template",
  and the dropped-scripts note); BUILD.md (the dependencies); comments in `IGame.h`,
  `GameHost.cpp`, `AiSceneGame.cpp`, `EditorUI.cpp`, `Input.h`/`.cpp`,
  `ScenePhysics.h`/`.cpp`, `SceneRenderer.cpp`, `Rotation.h`. `rules.md` never held
  the `dt` exception — it was CLAUDE.md's Lua decision, and it went with it.
  `p2-lua-input-api.md` is marked superseded, and `rotation.md`'s spinning coin
  points at `ghost::Rotation`.

**Verified** (build 159, then 160 with a comment fix; fixtures opened by path so
every row is reachable, and `projects.json` put back after):

- `grep -rn 'sol::\|<sol/\|lua' ghost-engine-source/src` (outside the vendored
  plugins) finds nothing; "Lua" survives only in the D7 drop's own message and
  its comments. The runtime dylib has no `lua_` symbol.
- A configure of a fresh tree in the scratchpad fetched entt, glfw, glm, json and
  miniaudio — no Lua, no sol2 — and its log never names either. Cities'
  `ghost-cities` and `ghost-cities-core` compile with no sol2 or Lua include path.
- M1 again: the movers ran at 2.000 m/s and went back on Stop, while the fixture's
  Lua Mover had its script dropped (logged) and stood still; Faller reddened,
  rgb(37, 76, 195) → rgb(195, 37, 37), with one `OnCollision`; Thrower stopped at
  −2.033 while Steady went on, Bad Start's constructor and Scribbler's writes were
  caught; Play waited through a 2.80 s recompile (the slow module deleted from the
  cache first); the outside project, its source changed on disk again, asked,
  compiled after Run it, then moved at 4.02 m/s against a source speed of 4.
- M2 again, on the saved AI projects: Right held 1.01 s moved the steering cube
  5.000 and Up met the wall with one `OnCollision` (11345 reddish, 0 bluish
  sampled pixels); the ball peaked 6.41, 7.90, 9.39, 10.88; a Space tap lifted
  Hopper by exactly 1.000; and one live `/exec` of the missing-semicolon prompt
  repaired after 1 turn.
- `lua-dropped` (a fixture with a Lua `script` beside a plain cube) logged the drop
  and applied both entities.
- Cities, rebuilt against ABI 27: 155 checks, 0 failed; in the editor, Play,
  Build Road and two clicks and a right-click laid a road — the pixel between the
  nodes went from grass rgb(77, 101, 72) to asphalt rgb(29, 29, 31) — and Stop
  took it away again (the pixel back to grass, `city.json` byte-identical).

### M4 — it ships

- `EditorUIExportScene::StartSceneExport` copies the current
  `<hash>.dylib` from the editor's behaviour cache (D4) into the exported
  player's bundled project directory, compiling it first if it was pruned. The player's `AiSceneGame::Load` attaches it by the same hash rule;
  the player has no compiler and never needs one.
- After copying, the export re-signs the bundle ad hoc (`codesign --force --deep
  --sign -`), as `export.sh` does for the editor.
  - Today's scene export writes `scene.json` into a signed bundle and does not
    re-sign. M4 first checks whether that already breaks the seal, and fixes it
    either way, because a dylib added under `Resources/` certainly does.
  - Neither bundle uses the hardened runtime, so library validation does not
    refuse an ad-hoc dylib. If that ever changes, this needs
    `com.apple.security.cs.disable-library-validation` or a real signing
    identity.
- The release editor checks for the toolchain at boot and says what to install
  when there is none (D3).
- Acceptance:
  - An exported player of the M2 steering scene steers.
  - `codesign --verify --deep --strict` passes on it.
  - It runs on a machine, or a user account, where
    `xcode-select -p` fails.

**Landed as** (2026-09-27, build 162; no ABI change):

- `EditorUIExportScene::StartSceneExport`: on the main thread, a scene with
  behaviours whose code the project has not trusted is refused ("This project's
  code is not trusted yet"), since a player runs what it ships with without
  asking. On the build thread, the behaviours are compiled FIRST
  (`BehaviourCompiler::CompileNow` — the cache's module, or a fresh compile when
  it was pruned), so a scene that does not compile is refused before anything is
  copied; then the player, the scene, the assets and
  `Resources/project/behaviours.dylib` (`Constants::BundledBehavioursFile`); then
  `xattr -cr`, `codesign --force --deep --sign -` and `codesign --verify --deep
  --strict`, each through `Process`. Every failure removes the half-made bundle.
- `ScenePlayerGame` (Player/ScenePlayerGame.cpp) — an `AiSceneGame` whose `Load`
  attaches the bundled `behaviours.dylib` through `SceneService::AttachBehaviours`.
  Only the player does this: the editor's own `AiSceneGame` never loads a dylib
  from a project folder (D4).
- D3 for the editor: `BehaviourCompiler::LacksToolchain()` — the newest request
  answered `NoToolchain` — and the top bar then reads "Behaviours are off: install
  Xcode or the Command Line Tools", beside the boot log's line and M2's one-time
  chat note.
- The seal, checked first: the player the editor carries is only linker-signed
  (`flags=0x20002(adhoc,linker-signed)`, no sealed resources), so a scene export
  failed `codesign --verify --deep --strict` before this plan touched it ("code has
  no resources but signature indicates they must be present", exit 1). Signing the
  finished bundle fixes both that and the dylib added under `Resources/`.
- Known limits: the dylib is built for the editor's architecture, so a universal
  (`EXPORT_ARCHITECTURES`) export would carry a one-architecture
  `behaviours.dylib`; and neither bundle uses the hardened runtime — if one ever
  does, the player needs `com.apple.security.cs.disable-library-validation` or a
  real identity (as written above).

**Verified** (build 161 and 162; the steering scene is M2's, "a cube I steer with
the arrow keys that turns red when it hits the wall"):

- Before (build 160): the exported steering player carried only `scene.json`,
  failed strict verification (exit 1), and in it Right held for 1 s moved the
  cube 0.000 — the scene ran without its behaviour.
- After: the export logged `Shipping 1 behaviour from 74c477df15d17ed3.dylib`
  and `Exported and signed` in 0.6 s; `codesign --verify --deep --strict` exits 0
  (`flags=0x2(adhoc)`, sealed resources 13 files); the shipped dylib links only
  libc++ and libSystem.
- The exported player, launched with `DEVELOPER_DIR=/nonexistent` (where `xcrun`
  fails: "missing DEVELOPER_DIR path") and `PATH=/usr/bin:/bin`, logged
  `[ScenePlayer] Attaching the behaviours this scene was exported with.` and
  `Behaviours from behaviours.dylib: 1 made`; Right held 1.01 s moved the cube
  5.000; Up took it to z −7.000, one `OnCollision: Player touched Wall`, and the
  frame went red (12942 reddish, 0 bluish sampled pixels). The player's
  executable and runtime name no `xcode-select`, `xcrun` or `clang++` at all —
  it has no compiler to look for. Not tried: an account with no developer tools
  installed; with `xcode-select -p` unable to fail by environment (it prints
  whatever `DEVELOPER_DIR` says), this is the nearest the machine allows.
- Pruned: with the module deleted from the cache while the project was open, the
  export compiled it again (back in the cache afterwards) and shipped it.
- Refused: `behaviour-error` → "The scene's behaviours do not compile; nothing was
  exported", and no bundle left (build 162; build 161 had left a half-made one,
  which is why the compile moved first); the outside project with a declined,
  changed source → "This project's code is not trusted yet", nothing created.
- No compiler in the editor: launched with `DEVELOPER_DIR=/nonexistent`, boot logged
  `No compiler: no developer tools are installed. Install Xcode, or the Command
  Line Tools with xcode-select --install ...`; opening `behaviour-compile` logged
  `Not compiled: ...`, the top bar read "Behaviours are off: install Xcode or the
  Command Line Tools", and Play ran with the Mover left at x −2.000.

## Verification

As the last plans did: numbers, not looks. `/objects` for motion and positions,
`pixels-debug.py sample` for colour changes, `engine_execution.log` for
compile times, the count of `OnCollision` lines and the repair turns.
`screenshot-debug.sh` shows the state, but a screenshot on its own never
accepts anything. The M2 checks cost real Claude calls through `/exec` and need
the key.

## Out of scope

- Changing behaviour during a run, and hot reload of any kind (decided,
  2026-09-26).
- A sandbox, a watchdog, or running Play in a separate process. Each would
  answer one of the costs above; each is its own plan.
- iOS. The iOS export was deleted (`6f1bc4f`). If it comes back, behaviours are
  compiled into it statically, because iOS allows no dlopen of downloaded code.
- Native-game projects. Cities' C++ is its own; this plan touches it only by
  the ABI bumps.
- Stepping through a behaviour in a debugger. The dylib is built with `-g` so
  lldb can attach, and nothing more.

## Conventions

`rules.md` binds the engine code this plan adds, not the code the AI writes; the
prompt asks for Allman braces and descriptive names anyway, so a behaviour
reads like the engine around it. Commits `feat(scene)` / `feat(ai)` /
`build(build)` / `docs(docs)`. One milestone is one or more commits, each
leaving the build green and Lua scenes still working until M3.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-26, built 2026-09-27. The user chose this
> over a fixed vocabulary of JSON behaviours and over keeping Lua, after agreeing
> that no behaviour needs to change while a game is running. D1–D7 were decided
> on 2026-09-27 (each decision's "Decided" line): D1, D2, D4 and D6 with changes
> proposed while reading the code, D3 and D5 as first recommended, and D7 by
> deleting the scenes that still had Lua (moved to the Trash the same day). Every
> milestone landed and was verified, in order: M0 on build 149 (ABI 25), M1 on
> 153 (ABI 26), M2 on 158, M3 on 160 (ABI 27; Lua and sol2 out of the build), M4
> on 162. What is left is under "Out of scope", the known limits in M4's notes,
> and the one path not reached live (M2: giving up after two repair turns).
> File:line references are snapshots of 2026-09-26 — grep the symbol.
>
> **Superseded in part by every-project-native.md (2026-10-11).** A behaviour is
> now a file of the project's (`src/behaviours/<Name>.cpp`, `GHOST_BEHAVIOUR`),
> compiled into the project's module with its game and found by name; the
> per-scene behaviour dylib, `BehaviourCompiler`, `BehaviourLint`, the
> `behaviour-cache/` and `behaviours.dylib` in an export are gone, and trust is
> recorded per source tree rather than per source. `GhostBehaviour.h`, the value
> types and the dispatch in SceneService are as described here.
