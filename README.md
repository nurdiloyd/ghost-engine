# Ghost Engine

![A row of black and white dominoes going over at sunset on a black mirror of a floor, drawn by Ghost Engine](.github/ghost-engine-cover.jpg)

An AI powered game engine: an editor for macOS and Windows that an AI agent
builds games in. You describe a game to an agent — a Claude Code session opened
here, or any MCP client — and it writes the project's scene and C++ behaviours
and drives the editor through its commands: entities that render in 3D, fall,
bounce, stack and push each other under physics, and run the behaviours it wrote,
saved as a project you can reopen. The editor carries no AI of its own.

Ghost Engine is open source under the [MIT License](LICENSE); what it ships
from others, and under which license, is in
[THIRD_PARTY_NOTICES.txt](ghost-engine-source/THIRD_PARTY_NOTICES.txt).

It is built mostly by Claude Code sessions, and what they follow — its rules,
decisions and skills — is here too: [CLAUDE.md](CLAUDE.md), the guide under
`.claude/guide/` and the skills under `.claude/skills/`.

Several projects are open at once as tabs of one window, each tab a whole
editor process of its own, so a tab behind the one in front keeps building,
playing and answering its agent, and one that crashes or hangs takes no
other with it. The window itself belongs to a shell, a process that opens no
project: it draws the tab strip and the picture the tab in front hands it,
as a browser does.

It is built from source in this repository — a C++17 app on OpenGL and GLFW, with
its own immediate mode GUI (BendGUI) rather than a third party toolkit, and Metal
for the scenes that ask to be path traced on Apple silicon.

## Getting started

The AI comes from outside: a Claude Code session opened in this repository gets
the editor's commands as its own tools (`.mcp.json`).

```bash
git clone --recursive https://github.com/nurdiloyd/ghost-engine.git
```

The first configure downloads the dependencies (EnTT, nlohmann_json, glm, GLFW,
miniaudio, Jolt Physics and a few smaller ones); none of them has to be installed by hand.

**On a Mac:** macOS 26 or newer with Xcode installed and selected, and CMake 3.20+.

```bash
./ghost-engine-source/export-debug.sh
```

```bash
./ghost-engine-source/run-debug.sh
```

**On Windows:** 64-bit Windows 10 1903 or newer, a processor with AVX2 (Intel since
2013, AMD since 2015) and a GPU with OpenGL 4.6; the Visual Studio 2022 Build Tools
(the C++ workload, the Windows 11 SDK and the CMake component), a CPython 3.8+ and
long paths enabled. [BUILD.md](ghost-engine-source/BUILD.md) "Windows" has the
install line, and `doctor` says what is missing.

```bash
python ghost-engine-source/dev.py doctor
```

```bash
python ghost-engine-source/dev.py build
```

```bash
python ghost-engine-source/dev.py run
```

To package an editor you can hand to someone else, on a Mac and on Windows:

```bash
./ghost-engine-source/export.sh
```

```bash
python ghost-engine-source/dev.py release
```

Each build is named after the number it took from `ghost-engine-source/version.txt`:

| | Development build | Packaged editor |
| --- | --- | --- |
| Mac | `ghost-engine-workspace/export/GE 7 - Dev.app` | `archive/releases/Ghost Engine 7.app` |
| Windows | `archive/releases/GE 7 - Dev/` | `archive/releases/Ghost Engine 7/`, and `GhostEngine-7-Windows.zip` beside it |

The Mac's is signed ad hoc unless it is given a Developer ID to sign with and a
notary profile to notarize with (BUILD.md "Signing for distribution"); the Windows
one is not signed, so SmartScreen asks before a downloaded copy runs.
[BUILD.md](ghost-engine-source/BUILD.md) covers the rest: what each step of the
export is for, where the app keeps its data, and the traps worth knowing before
they cost an afternoon.

## Layout

| Path | What it is |
| --- | --- |
| `ghost-engine-source/` | The engine and the editor: contexts and services, the scene pipeline, the project builder, the agent server and its MCP tools (`ghost-mcp.py`), the modelling pipeline (`tools/modelling/`), the player an exported game runs in, and the build scripts. |
| `bend-gui/` | A git submodule ([nurdiloyd/bend-gui](https://github.com/nurdiloyd/bend-gui), MIT too), whose `bend-gui-source/` is BendGUI, the immediate mode GUI the editor draws itself with. It does not know the engine exists. |
| `project-cities/` | Not part of this repository: Cities, a game built with the engine, in a private repository of its own. Clone it wherever you like (beside this repository as `../project-cities`, as Sands is `../project-sands`), and open it with Home's Open Project. |
| `ghost-engine-workspace/` | Not tracked. On a Mac: the development builds in `export/`, the development build's own projects under `projects/`, its log and builds under `work/`. On Windows the projects, log and builds are in `%LOCALAPPDATA%\Ghost Engine Dev` (a worktree's `Ghost Engine Dev (<name>)`). |
| `archive/releases/` | Not tracked: the packaged editors, and on Windows the development builds too. |
| `CMakeLists.txt` | Dependencies and the two modules; each owns its own sources and assets. A game project adds this file to its own build to get the runtime without the editor. |

## How a game is made

A project opens on its map, the project as a flow of three nodes: Modelling, Game
and Export. Modelling walks each of the game's models through steps, from a brief
and candidate looks to a drawn sheet, a build in Blender, a review and its place in the game,
and the ones that are a matter of taste wait for your approval
([the modelling pipeline](ghost-engine-source/tools/modelling/README.md)). Game holds
a map of its own, the assets and the code into the build and the build into the
scene, whose card opens the viewport. Export ships the game.

An agent works on the project itself: it writes the scene into `scene.json` and
each behaviour into a C++ file under `src/behaviours/`, asks the editor to build
(the `build` command answers with the compiler's errors), and looks at and plays
the result through the editor's commands. An object is built the way a Unity GameObject is: a
Transform, plus the MeshRenderer, SpriteRenderer, TextRenderer, ParticleSystem, Animator, GroundLayer,
Collider, Rigidbody, Joint, CharacterController, Vehicle, Wheel, Camera, Light and Behaviour it has
([SCENE-OBJECTS.md](ghost-engine-source/SCENE-OBJECTS.md) says what each does) — one without a renderer is not drawn, one without a
Collider touches nothing, one without a Rigidbody is never moved by physics, one with a
CharacterController walks, one with a Vehicle drives on its children's Wheels, and the
Game view is seen through the first object with a Camera (a "Main Camera" every new
scene starts with). A Transform may name a parent, as in Unity: the object is then
placed in its parent's space and moves with it, and the Hierarchy draws it under
its parent. A game's UI is objects too: a SpriteRenderer is a flat shape (a
square, a circle, a rounded box or an arc, with an outline and a soft edge) or a
picture, which on the UI layer can blur what is behind it, as a menu's veil does; a
TextRenderer a line of text in any language, in a font of the project's
or the runtime's own, letter-spaced, with figures of one width and soft-edged when
it asks (drawn by the runtime's own text package, `src/Runtime/Text/`),
both placed in the world — UI that stays on screen sits in front of the camera, on
the `"ui"` layer the Game view draws last and over everything — and a button is a sprite, a label, a Collider and a
behaviour that asks whether the pointer is over it. A scene
can carry an `environment` — the sun's direction, colour and strength, the exposure,
the fill light in shade, the sky (a colour, or a physical atmosphere over the sun, with
every light then in lux and candela, the sun a disk whose shadows soften with
distance, what is far seen through the air, and a camera set by its EV100 or
metering the light itself), the sun by the hour
(`sunTime`: an hour, a latitude, a day of the year), the camera's response
(AgX tone mapping, bloom, and in an exported game frames made between the
game's own, `frameInterpolation`), and whether it asks to be path traced
(`lighting`: on an Apple silicon Mac, light bounced between surfaces, shade where
they meet and lamps that light a room, still or moving — a moving picture traced
at a fraction of the screen, its light kept between frames and its lamps sampled
by ReSTIR, with the screen's own texture and edges put back over it — in the Game
view and the Scene view alike; raster anywhere else) — which it leaves out to be lit by the default daylight (light past what the
screen shows is rolled off, not clipped), and an entity can be glossy, metal, glowing
(as brightly as its `emissiveIntensity` says) or see-through (`roughness`,
`metallic`, `emissive`, `opacity`), glass that bends what is behind it in a
traced scene (`transmission`, `ior`), bumped by a normal map (`normalMap`,
`normalScale`) and patterned by a glTF metallic-roughness map
(`metallicRoughnessMap`), lacquered by a coat of its own (`coat`,
`coatRoughness`; -1 the scene's), soft at its edge as cloth and rubber are
(`sheen`, `sheenRoughness`) and grained near the camera (`detail`,
`detailMillimetres`, `detailStrength`) — and a glTF file's parts are drawn in the materials
it gives them (its clearcoat, sheen and a library's name and detail in its
extras among them), its textures embedded or beside it (and a mesh a game makes can
give its parts materials of their own, as Cities' asphalt has); a rigged glTF
(a skin, clips) plays its clips on an object with an Animator, crossing from one
clip to the next, skinned on the GPU, and a game or a behaviour reads where a
joint is to put a prop in a hand,
and its texture can repeat across it (`tilingX`, `tilingY`) with the repeats
hidden (`stochastic`), so a ground reads as grass rather than as a grid of one tile.
Only the main thread touches the registry, the behaviours or OpenGL.

## Games built with it

Every project is a game of its own: a directory with C++ that implements `IGame`
and owns its world, its systems and its renderer, built into a module — a `.dylib`
on a Mac, a `.dll` on Windows, declaring itself with `GHOST_GAME_MODULE` — beside a `project.json` that names it.
The editor loads the module and hosts the game through `GameHost`: a window, a
viewport and a clock, and it steps aside otherwise; a game's screens are objects
of its own, and BendGUI is the editor's alone. The runtime links no game and
names none, and no GUI. New Project writes a small one — `src/Game.cpp`, a
`Game : SceneGame`, which is the engine's world of entities, physics and renderer
read from `scene.json` — and the editor builds it with the machine's own compiler
(clang from Xcode or the Command Line Tools on a Mac, MSVC from the Build Tools on
Windows) against headers it carries; nothing else needs installing. A project can also build itself with a command its manifest names.
Cities, a port of a Unity city builder (not public), is a project like the ones New Project makes: a `SceneGame` whose roads
and buildings are objects of its scene, built and edited by the editor.

Each entity can carry a behaviour: a C++ file of the project's under
`src/behaviours/`, a struct deriving from `ghost::Behaviour` with
`Update(entity, deltaTime)` and, if it wants, `OnCollisionEnter`, `OnCollisionStay`
and `OnCollisionExit(entity, collision)`, `OnTriggerEnter` and
`OnTriggerExit(entity, otherName)`,
registered with `GHOST_BEHAVIOUR(Name)` and named by the entity's Behaviour
component, which may also carry `fields` — the game's own data for that entity,
edited in the inspector like any other field. An agent writes them, and a build's compile errors go back to it to fix. There is
no sandbox: a project's code runs with your rights inside the editor, which is why
code the editor did not write — a project from somewhere else, a file edited
outside it — asks before it is built and run. The map's Export node asks
which platform to ship a project for, macOS or Windows, and then ships it: one
whose manifest names a build command runs it, and one the editor builds is
copied out as a standalone player carrying its built module and its data
(signed on a Mac), which needs no compiler to run and path traces as the editor does. A Mac
exports for Windows once it has the tools for it (BUILD.md, "Windows exports from
a Mac"); until then the popup shows Windows dimmed and says what is missing. A Mac
export is made on a Mac alone.

There is also an agent protocol on `127.0.0.1:9090` (another port when that one is taken, which
the editor writes to a file the tools find it by, so several editors can run side by side) (`/commands`, `/command`, `/state`, `/screenshot`,
`/input`, `/objects`, `/release`) that drives the running editor, which is how an agent builds a
game in it and how the app gets tested without a pair of hands on the keyboard. Every editor action is a named command an agent can
run with arguments and read the answer of — select an object, frame it, undo, build — the same ones
its keys and its command palette (Cmd+K, Ctrl+K on Windows) run, and that a Claude Code session opened here has as its own tools (`.mcp.json`,
`ghost-engine-source/ghost-mcp.py`). An agent names itself in an `X-Ghost-Agent` header; the one driving the app by clicks
and keys locks it: other agents may only look until it lets go. Commands never take that lock. While
any agent is driving the app — it holds the lock, or in the last second and a half sent input or a
command that changes something — the user's input, the pointer's hover too, is ignored and the window's
edges glow; only looking shuts nobody out. A double Escape gives the app back to the user, and agents may
only look until the user has been idle for a minute.

## More

- [Building and exporting](ghost-engine-source/BUILD.md)
- [Editor scenes and how they flow](ghost-engine-source/SCENES.md)
- [Scene objects and their components](ghost-engine-source/SCENE-OBJECTS.md)
- [Engine architecture](ghost-engine-source/ARCHITECTURE.md)
- [BendGUI architecture](https://github.com/nurdiloyd/bend-gui/blob/master/bend-gui-source/ARCHITECTURE.md)
- [Coding rules](rules.md)
