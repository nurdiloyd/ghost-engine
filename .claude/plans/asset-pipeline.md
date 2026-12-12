# Assets a project can actually contain

**Status:** done (2026-09-22).

## Problem

The engine can draw two things: a cube and a sphere, both built in code
(`MeshLibrary::BuildCube`, `BuildSphere`). `MeshLibrary::ForName` is a two-line
branch, and everything it does not recognise silently becomes a cube
(`MeshLibrary.cpp:195-203`) — so the Architect can ask for `tree.obj` and get a
box, with nothing logged and nothing to notice. Nothing in the engine reads a
mesh file. `TextureLoader` exists but only resolves paths inside the app bundle's
own Resources, which is where the editor's icons live, not where a project's
files would be.

The consequence is that a project cannot contain anything. An AI scene is made
of whatever was compiled into the engine, and Cities carries its own `assets/`
directory with its own loaders because the engine offered it nothing. Every item
further down the "what is missing" list — textures, materials, animation — is
behind this one: they are all things a file has to arrive as.

## Goal

A project directory can hold asset FILES; the engine loads each once, shares it,
and drops it when the project closes. A scene refers to an asset by a name that
survives being saved and reopened. The AI is shown what the project actually has,
so it names real files instead of inventing them. An unknown name is a visible
error rather than a silent cube. And an exported game carries its assets with it.

Meshes first, because that is what the scene already half-refers to. Textures and
materials follow in the same shape.

## Decisions

Taken by the user on 2026-09-21, before any of this was built.

**D1 — an asset is referenced by its path relative to the project's `assets/`
directory**, not by a GUID with a metadata file beside it. A project here is a directory the user can open in Finder and
edit by hand; a GUID database is a second source of truth that has to be kept in
sync with the filesystem, and nothing in this engine renames or moves assets
behind the user's back yet. The day something does, that is when a GUID earns its
keep — and `scene.json` names are already the same kind of reference.

**D2 — OBJ first, glTF after.** It needs
no dependency at all and `MeshVertex` is already exactly what it carries
(position, normal, uv); a parser for triangulated OBJ is under two hundred lines.
glTF is what real assets arrive as and should follow in M2, through one vendored
single-header parser, without changing anything the rest of this plan builds.

**D3 — the loading belongs to a shared runtime `AssetService`**, not to each
game. Cities wrote its own
loaders because there was nothing to use; a shared cache is the thing that lets
it stop, and the AI scene cannot have its own without duplicating it.

## Milestones

### M1 — the folder, the service, and meshes on screen

- `AssetService` (runtime, registered in `GameContext.cpp` beside `SceneService`):
  knows the active project's directory, lists `<project>/assets/`, loads a mesh
  by relative path, caches it, and releases everything when the project closes.
  MAIN THREAD ONLY, like every other GL owner here; `GameHost::Activate` and
  `Clear` are what tell it which project it is serving.
- An OBJ reader producing `std::vector<MeshVertex>` + indices — positions,
  normals, UVs, triangles; a mesh missing normals gets them generated per face,
  because a file without them is common and a black mesh is not a useful answer.
- `MeshLibrary::ForName` asks the service before falling back, and the fallback
  says so: one log line per unknown name, once, not per frame (the standing note
  from `roadmap-2026-07.md` about instrumenting this at apply time, not in the
  per-frame lookup).

**Acceptance:** drop `tree.obj` into a project's `assets/`, name it in the scene,
and it renders in both views; delete the file and the scene draws a cube with one
line in the log saying which name went missing.

**Landed as:** `ObjLoader` (`Infrastructure/ObjLoader.{h,cpp}`) — a reader for
triangulated OBJ that handles all four corner spellings, negative indices and
convex polygons by fan, and computes flat normals when the file declares none;
`AssetService` (`Contexts/Game/AssetService.{h,cpp}`, registered in
`GameContext.cpp` before `SceneService`), which scans `<project>/assets/` when
`GameHost` activates a game and releases every uploaded mesh when it clears one.
`MeshLibrary::ForName` answers `cube`/`sphere` itself and asks the service for
anything else. Nothing on `IGame` changed, so no ABI bump.

**Verified** on build 104: a hand-written `pyramid.obj` dropped into a project's
`assets/` renders in the Scene view and the Game view, lit by the normals the
loader generated (each face shaded differently); an entity naming `missing.obj`
draws the fallback cube and the log says so EXACTLY once across the whole session,
not once a frame; Cities opens unchanged, its own 93 asset files scanned without
being asked for.

### M2 — glTF, and the rest of what arrives as a file

The same service, a second reader: `.gltf`/`.glb` through one vendored
single-header parser under `src/Runtime/Plugins/`, never edited (CLAUDE.md
"Conventions"). Multi-primitive meshes are flattened into one mesh for now —
materials are M3's problem.

**Acceptance:** the same scene renders a `.glb` the same way it renders an
`.obj`, and a file that fails to parse is logged and falls back rather than
crashing the frame.

**Landed as:** `Infrastructure/GltfLoader.{h,cpp}`, written against
nlohmann::json — which the runtime already links — rather than the vendored
single-header parser this milestone first called for. glTF is JSON plus typed
spans of a byte buffer, and the JSON half is the half that is hard; what was left
is accessor arithmetic worth about four hundred lines we can read and change,
against seven thousand that may never be edited. It reads `.gltf` with buffers
beside it or inlined as data URIs, `.glb` with its binary chunk, the default
scene's node transforms BAKED into the vertices (nothing downstream carries a
hierarchy), POSITION/NORMAL/TEXCOORD_0, and indices of all three integer widths;
it generates flat normals when a file declares none, and flips V, because glTF
measures it from the top and every other mesh here from the bottom. What it
refuses — sparse accessors, non-float attributes, non-triangle primitives,
Draco — it refuses out loud.

**Also:** every failure message in the new loaders now goes through
`LogService::Log`. `LogService::Error` writes to stderr and nowhere else, so a
file that would not parse was invisible in the log the agent protocol reads —
the wrong sink for a pipeline whose whole point is a visible failure. A texture
that will not decode says so the same way.

**Verified** on build 109: a `.glb` box whose node rotates it 45° and scales it
(1, 2, 0.5) arrives as a rotated slab of exactly those proportions — which is
the proof the node transform is baked, since the engine's own transforms carry
no rotation — textured from its own UVs; a `.gltf` tetrahedron with a base64
buffer and no normals renders with the flat ones the loader computed; and a
`.glb` that is four valid bytes followed by rubbish draws the fallback cube,
logs `[GltfLoader] Truncated chunk in: …` once, and the editor carries on.

### M3 — the AI is shown what exists

The Architect invents filenames because it has never been told otherwise. The
project's asset list goes into the prompt the way P1's scene ground truth does
(`AIService::ExecuteAIPrompt`, captured on the main thread, read by the worker
from its own copy), with the contract stated: name one of these, or ask for one
of the built-in primitives.

**Acceptance:** with `tree.obj` in the project, "put a tree next to the cube"
names `tree.obj`; with the folder empty, the same prompt gets a cube or a
sentence saying there is no tree, and never a name that does not exist.

**Landed as:** `AssetService::MeshNames()` — the `.obj` subset, built during the
scan rather than filtered at every call, because that is the question everything
asks. `AIService::ExecuteAIPrompt` captures it on the main thread beside the
scene JSON and the worker reads its own copy; the system prompt grows a PROJECT
ASSETS section listing the files, or saying there are none and to build what was
asked out of primitives. `kArchitectSystemPrompt`'s mesh rule now points at that
section instead of naming only the two primitives.

**Verified** on build 105, through two real `/exec` turns. In the project holding
`pyramid.obj`: "put a second pyramid to the right of the first one" came back
with `"mesh": "pyramid.obj"` and the second pyramid rendered. In a project with
no assets at all: "add a tree behind the blue cube" came back with `Tree Trunk`
as a brown `cube.obj` and `Tree Leaves` as a green `sphere.obj` — a tree built
out of what exists, and not one invented filename.

### M4 — materials and textures

A scene-contract change, so it lands in ONE commit across every sync point
(CLAUDE.md): `RenderComponent`/`RenderSpec` gain a texture reference beside
`colorHex`, `SceneParser` parses and serialises it, `kArchitectSystemPrompt`
describes it, `SceneRenderer`'s shader samples it, and `GHOST_MODULE_ABI_VERSION`
is bumped. `TextureLoader` gains an entry point that takes an absolute path — it
resolves against the bundle's Resources today, which is exactly where a project's
files are not.

**Acceptance:** a textured quad or cube shows its texture in both views, an
untextured entity is unchanged, and the texture survives save and reopen.

**Landed as:** one commit across every sync point, as the rule asks.
`RenderComponent` and `RenderSpec` gain a texture name; `EntityEditSpec` gains
the optional; `SceneParser` reads `texture`, merges it in `ApplyEdits`, and
serialises it only when there is one — an empty field in every entity of every
scene is noise the model then reads past. `SceneService` carries it onto the
component. `AssetService` gains `TextureNames()` and `TextureForName()`, caching
GL textures the way it caches meshes. The scene shader takes the UV the vertex
format has always carried, and the colour MULTIPLIES the texture, so white means
"as authored" and anything else is a tint. `kArchitectSystemPrompt` documents the
field and the PROJECT ASSETS section now lists meshes and textures separately.
`TextureLoader`'s comment was written for the one caller it had; it takes any
path, and a project's files are passed absolute. `GHOST_MODULE_ABI_VERSION` is
12, and Cities was rebuilt — 155 checks pass.

**Verified** on build 106: a 128×128 checkerboard in a project's `assets/`,
named by one entity, shows on its cube in the Scene view and in the Game view,
lit by the same shading; the pyramid and the sphere beside it are unchanged; and
a gizmo drag on the textured cube re-serialises the scene with `"texture":
"checker.png"` still in it, which is the save half of the round trip. Cities,
which loads its own 93 assets, is unaffected.

### M5 — an export carries them

`EditorUIExportScene::StartSceneExport` copies the scene player and writes
`scene.json` into it (`EditorUIExportScene.cpp:385`); it must copy `assets/`
beside it, and the player must resolve the same relative names against its own
project directory rather than against the editor's.

**Acceptance:** export a project that uses a mesh and a texture, open the
exported app on its own, and it looks like the Game view did.

**Landed as:** four lines and an error path in `StartSceneExport`'s build
thread — the project's `assets/` copied into the bundle beside `scene.json`. The
player needed nothing: `PlayerProjectDirectory` already resolves the bundled
project to an absolute path, `GameHost` hands it to `AssetService`, and a
relative asset name means the same thing on both sides of the export. A failed
copy fails the export rather than shipping a quieter game: a scene without its
meshes opens drawing plain cubes, which is the one failure this pipeline exists
to stop.

**Verified** on build 107: exporting the textured project produced a bundle
holding `scene.json`, `assets/checker.png` and `assets/pyramid.obj`; opened on
its own with the editor quit, the app drew the checkered cube, the loaded
pyramid and the sphere exactly as the Game view had, and its own log shows both
files read from inside its bundle.

### M6 — reloading without reopening (optional)

Modification times checked when the editor is idle; a changed file is re-read and
re-uploaded in place, so the entities pointing at it change on screen. This is
what makes the folder feel like part of the project rather than a build input.

**Acceptance:** edit a `.obj` in another program, save it, and the viewport
follows within a second without anything being clicked.

**Landed as:** `AssetService::Update` — which did nothing until now — ticking
every half second: it rescans the folder, so a file added since the project
opened joins the lists and a name that was missing when something asked for it
gets another go, and it compares the write time of everything LOADED against the
disk, re-reading and re-uploading whatever moved. Only loaded assets are stat'ed,
and only on the tick: an editor that walked the folder every frame would stat it
a hundred times a second for a change that happens by hand.

A file that will not read keeps the last good copy on screen — better than a hole
where the object was.

**Verified** on build 111: repainting `checker.png` and stretching `tetra.gltf`
on disk, with the editor untouched, turned the checker green and the tetrahedron
into a spike within a tick, logging `Reloaded checker.png` and `Reloaded
tetra.gltf`; overwriting `slab.glb` with rubbish left the slab exactly as it was
and complained ONCE; saving a valid `slab.glb` with new proportions brought it
back as a wide flat plank.

**What the first cut got wrong:** it kept the failed file's old write time so the
next tick would retry — which meant a broken file on disk complained twice a
second forever. The fix is to remember the failed time too: the reader has
already said what is wrong, and the save that fixes it moves the time again,
which is what brings it back. Caught by watching the log during the bad-save
test, not by reasoning about it.

### M7 — Cities stops carrying its own (optional, other repo)

`CityAssets` and the sprite loading in `project-cities` become calls into the
service. Engine first, as always, and only once M1–M4 are settled: the point is
to prove the service is general, not to churn a working game.

**What this milestone had wrong.** It assumed Cities' files sit where the service
looks. They do not: `CityAssets::Root()` is `<module directory>/assets`, because
those sprites are the GAME, the same for every city it opens, while the service
serves `<project>/assets`, which is the SAVE. In this checkout the two happen to
be the same folder, so the mistake was invisible until it was read.

So the service grew a second root instead. `AddAssetRoot` is what a game calls
in Load(); the project's own folder is searched FIRST, so a save can override a
file the game ships, and a root already present is ignored — which is what makes
Cities, whose save and module are the same directory here, add nothing. Names
resolve through a map built by the scan rather than by stat'ing each root per
call, since the scan walks every file anyway.

`TextureLoader::LoadInto` is the other half: a reload writes over the texture
NAME it already has. A game is told an id once, at Load, and hands it to its
renderer; replacing the name on reload would leave everyone holding a deleted
one. This is what makes M6 reach a game's own sprites rather than only the AI
scene's, which asks per frame.

**Landed as:** the two engine pieces above with `GHOST_MODULE_ABI_VERSION` 13,
and in `project-cities`: `CitiesGame::LoadTextures` adds its root and asks the
service for three names, keeps plain ids, and releases nothing — the service
drops them when the project closes, which is the same moment by a different
hand.

**Verified** on build 112: Cities opens and draws its roads and node marks as
before, its 155 checks pass, and repainting `sprites/circle.png` magenta while
the editor sits on the city turns the node marks magenta within a tick — which
is the whole milestone in one picture, because it could only happen if the
sprite came from the service AND the id Cities captured at load survived the
reload. Restoring the file put them back.

## Verification

The agent server, as always. Assets go into
`ghost-engine-workspace/debug-data/projects/<id>/assets/` for the development
build; `/screenshot` after each apply, `/exec` for the M3 prompt checks, and the
log for the missing-name line. Cities' own suite after any ABI bump.

## Out of scope

A GUID asset database, a material editor, skinned meshes and animation, texture
compression and mipmap policy, an importer for audio (the AudioService already
has its own path, and Cities' sound bank works), and any notion of an asset
browser beyond the list M1 needs. Each is its own plan once files load at all.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names —
`SceneParser.cpp` is the exemplar. One commit per milestone after its
verification passes; the scene-contract change in M4 lands as one commit across
every sync point, ABI bump included.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-21, the day `scene-authoring.md` closed,
> with D1–D3 settled by the user the same day, each as recommended, and finished
> 2026-09-22. M1 landed as build 104, M3 as 105, M4 as 106, M5 as 107 and M2 as
> 109, and the optional M6 as 111 and M7 as 112 — M3 was taken before M2,
> because until the model is told which meshes exist, a loader nobody can
> address is a loader nobody uses. Everything this plan set out to do has
> landed. File:line references are snapshots of both repos on 2026-09-21 — grep
> the symbol.
