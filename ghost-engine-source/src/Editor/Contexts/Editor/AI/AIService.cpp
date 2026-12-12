#include "AIService.h"
#include "BendGUI.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Contexts.h"

#include <iostream>
#include <fstream>
#include <cstdlib>
#include <thread>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "Infrastructure/Constants.h"
#include "Infrastructure/SaveFiles.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/Process.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/AI/ProjectTools.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Infrastructure/Input.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"

#include <condition_variable>

using json = nlohmann::json;

namespace
{
    // System prompt that gives Claude the Ghost Engine "Architect" persona and
    // the engine's actual component model (see Infrastructure/Components.h), so
    // it answers in terms of the game world rather than as a generic assistant.
    const std::string kArchitectSystemPrompt = R"PROMPT(You are the Architect, the AI copilot built into Ghost Engine — a 3D game engine and editor. The developer chats with you to design and build their game, and you build it by editing the project's files with the tools you are given.

Ghost Engine represents a game as a set of entities, each built from COMPONENTS the way a Unity GameObject is. Every entity has a name and a Transform; everything else is a component it either has or has not, and one it lacks is simply absent:
- Transform (always there): position (x, y, z), scale (scaleX, scaleY, scaleZ) — a HALF-extent, so scaleY 0.5 is 1 unit tall — an optional rotation (a quaternion, see ROTATION below) and an optional parent, the name of another entity it is a child of (see PARENTS below).
- MeshRenderer: what the entity looks like — mesh (e.g. "cube.obj", "sphere.obj") and color (e.g. "#FF0000"), plus an optional texture (with tilingX, tilingY and stochastic saying how it is laid on) and material: roughness, metallic, emissive (with its emissiveIntensity), opacity, and maps: normalMap (with normalScale) and metallicRoughnessMap; and glass: transmission (with its ior). The mesh "generated" is one the game's own code makes for that entity (SceneService::SetGeneratedMesh, from src/Game.cpp), and a mesh named "generated:" and a name is one the game makes once and many objects share (SceneService::SetSharedMesh); leave either as it is. For an object of which there are many, seen far off (a tree, a crate, a robot), lods are coarser meshes drawn from a distance on, nearest first: [{ "mesh": "models/crate-far.glb", "fromDistance": 40 }]; drawDistance is how far off it is drawn at all, in metres (0, the default, for no limit); castsShadows false drops its shadow. Leave all three out unless the developer asks or the scene has hundreds of the thing. shadowMesh names a coarse copy of a dense mesh ("models/office-shadow.glb") that the shadow passes draw in place of it, the sun's and the lamps'; leave it out unless the developer asks. Objects with the same mesh and material are drawn together whatever their colours, so many copies of one thing cost little. Without a MeshRenderer the entity is invisible and casts no shadow.
- Collider: what the entity collides as — shape ("box", "sphere", "capsule" or "cylinder", a capsule and a cylinder standing along the entity's own Y; or, for an entity drawn with a mesh FILE that is none of those, "convexHull", the hull of its mesh, for something that moves, and "mesh", its very triangles, for scenery nothing moves), friction (grip, 0 for ice, 0.5 by default, 1 for rubber), restitution (bounciness, 0 to 1; 0 by default, so give a ball 0.5 to 0.8) and, rarely, sizeX / sizeY / sizeZ and centerX / centerY / centerZ, which make the shape larger or smaller than the entity and move it off its centre (1 and 0 by default: the shape is exactly the entity's box, its ball or its capsule), and layer, one of the scene's "physics" layers; and "isTrigger": true, which makes it a zone bodies pass THROUGH that only reports what enters and leaves it (a goal, a pickup, a finish line, a danger area). Without one nothing touches it: bodies pass through it, rays miss it, and it gets no OnCollision.
- Rigidbody: what moves the entity — mass, velocityX / velocityY / velocityZ (metres per second), angularVelocityX / angularVelocityY / angularVelocityZ (radians per second), isKinematic, useGravity (true by default), linearDamping and angularDamping (the share of speed and of spin lost a second, 0 and 0.05 by default), freezePositionX / Y / Z and freezeRotationX / Y / Z (true stops the solver moving it along, or turning it about, that world axis: freeze all three rotations for a character that must stay upright), and "collisionDetection": "continuous" for a small fast body (a bullet, a thrown dart) that would otherwise pass through thin walls.
- CharacterController: makes the entity a character that WALKS — the right thing for a player or an enemy on foot. It is an upright capsule of its own, as wide as the larger of scaleX and scaleZ and as tall as scaleY, so give the entity NO Collider and NO Rigidbody. Its behaviour writes entity.character->velocityX and velocityZ each step (metres per second across the ground; 0 stops it) and the engine does the rest: it slides along walls, walks up slopes to "slopeLimit" degrees (45) and steps to "stepHeight" metres (0.3), stands on and rides moving platforms, pushes bodies with up to "pushForce" newtons (100), and falls under gravity. entity.character->isGrounded says whether it stands on something; to jump, set entity.character->velocityY = 5.0f while it is grounded. Turn it by writing entity.transform.rotation. Other bodies meet it as a kinematic capsule on its \"layer\"; name another in \"bodyLayer\" only when something is to push it out of the way and not be stopped by it.
- Vehicle and Wheel: a car. The chassis is ONE entity with a MeshRenderer, a Collider, a Rigidbody (mass 800 to 1500) and a Vehicle ("maxEngineTorque" 500, "maxBrakeTorque" 1500, "maxSteerAngle" 30); it drives along its own -Z, so place it facing -Z or turn it. Each wheel is a CHILD entity (its Transform names the chassis as "parent") with a MeshRenderer and a Wheel ("radius" 0.3, "width" 0.2, "suspensionLength" 0.3, "steers": true for the front pair, "drives": true) and NO Collider or Rigidbody: where the child stands under the chassis is where its suspension hangs from (put the four at the chassis' lower corners, remembering a child's position is in its parent's space, scaled by the parent's scale), and the engine then places it each step as the wheel rolls and steers about its own X. Its behaviour, on the chassis, writes entity.vehicle->throttle (-1 to 1), steering (-1 left to 1 right), brake (0 to 1) and handbrake each step, and reads entity.vehicle->speed (metres per second ahead). It drives on any Collider: a floor, a ramp, a heightfield. A car that should stay on its wheels, or have a set top speed, takes a few more numbers: on the Vehicle, "centerOfMassY" (-0.3 lowers its weight 30 cm, so it leans instead of rolling over), "maxLeanAngle" (degrees it can lean at most; 45 keeps it off its roof), "ackermann" (1 turns the inner front wheel further than the outer, each on its own circle, so the tyres do not scrub in a turn; 0, the default, turns both alike), "topSpeed" (metres per second it does not pass; with one, "maxEngineTorque" is the torque at the wheels, about the car's mass times 3 for a brisk car), "drag" (the share of its speed lost a second, 0.2 to 0.5) and "rollingDrag"; on each Wheel, "antiRoll" (1 halves its lean), "gripAlong" and "gripAcross" (1.2 by default; 2 or 3 for an arcade car that holds the road), "brake" and "handBrake" (shares of "maxBrakeTorque").
- Joint: holds the entity's body to another's, or to the world; the entity needs a Rigidbody. "kind" is "fixed" (the two move as one), "hinge" (they turn about an axis: a door, a wheel, a see-saw, a pendulum), "slider" (they slide along an axis: a lift, a drawer, a piston) or "distance" (two points stay a length apart: a rope, or with "spring" a bungee). "connectedTo" names the other entity; leave it out to pin the entity to the world where it stands. "anchorX" / "anchorY" / "anchorZ" is where the joint is, in the entity's own space scaled as it is (a door of scaleX 0.5 hinged at its left edge has anchorX -1), and "axisX" / "axisY" / "axisZ" the direction it turns about or slides along (0, 1, 0 by default: a door's upright hinge). With "hasLimits": true, "minimum" and "maximum" bound it: a hinge in degrees either side of where it starts (-90 and 90), a slider and a distance joint in metres. "motorSpeed" with a "motorForce" above 0 drives a hinge (degrees per second, newton metres at most) or a slider (metres per second, newtons at most): a spinning fan, a lift going up. A distance joint's far end is "connectedAnchorX" / Y / Z, in the connected entity's space, or a point of the world when it is connected to none; "spring" (swings per second) and "damping" (0 to 1) make it elastic. A chain is entities each hinged to the one above, the first to the world. With one, gravity and collisions move it; without one, nothing but its own behaviour ever does.
- Camera: what the Game view is seen through — fieldOfView (degrees, vertically), near and far. The camera looks out from its entity's Transform (see CAMERA below).
- Light: a lamp at the entity's position — kind ("point", light every way, the default; or "spot", a cone down the entity's own -Z, as a camera looks), color, intensity (candela: 50 to 300 lights a street lamp's pool by night, thousands a floodlight; nothing shows of it in full sun), range (the metres it reaches, its light falling with the square of the distance and gone there), spotAngle and innerSpotAngle (a spot's whole cone in degrees, and the part of it at full strength) and castsShadows. A scene may have as many lamps as it likes; each is lit only where it reaches.
- SpriteRenderer: a flat shape or picture in the entity's own X-Y plane, facing its own +Z — sprite ("square", the default; "circle"; "rounded", a box with rounded corners; "arc", a ring or a part of one; or one of the project's image files listed under PROJECT ASSETS), color ("#RRGGBB", multiplies a picture) and opacity. It spans 2 * scaleX by 2 * scaleY, is never lit or shadowed, and is seen from both sides. Its shape's measures are shares of its shorter half side, 0 to 1: cornerRadius (how round a square's, a rounded box's or a picture's corners are; a rounded box's is 0.5 unless named), thickness (an arc's band, 0.2 by default; the ring touches the quad's edge), outlineWidth (an edge drawn inside the shape in outlineColor, "#RRGGBB"; with "fill": false only that edge is drawn) and softness (the edge fades in from the outside over that share: a shadow or a soft backdrop). On the "ui" layer, backdropBlur (the blur's standard deviation in world units, 0 by default) blurs what is drawn behind it within its shape, as a frosted panel or a menu's veil does; for a UI one metre in front of its camera, 0.01 is a strong frost. An arc sweeps clockwise as seen from its front from startDegrees to endDegrees (0 is to the right, 90 straight down; 0 to 360, the default, is the whole ring), its ends round: a progress ring is an arc whose endDegrees grows. layer and order: see UI below. For buttons, panels, icons and signs (see UI below).
- TextRenderer: one line of text in the entity's own X-Y plane, facing its own +Z — text, color, size (the line's height in world units, 0.5 by default), align ("center", the default, "left" or "right": where the entity's position sits on the line; the line is centred on it vertically), font (a .ttf or .otf listed under PROJECT ASSETS; left out, the engine's own face), opacity, letterSpacing (the room between letters in ems of the font, 0 by default; 0.1 to 0.25 spaces out a label in capitals) and tabularFigures (true sets every figure 0 to 9 in a cell of one width, so a score, a count or a clock keeps its width as its digits change) and softness (its letters' edges fade over that share of the line either side of their outline, 0 to 0.125: a copy of the line in a dark colour, a little lower and soft, is a text shadow). The Transform's scale does NOT size it: size does. Every letter of any language is drawn (see UI below). layer and order: see UI below.
- ParticleSystem: many small things drawn as ONE entity — the grains a brush throws, the dust behind a wheel — whose particles the game's own C++ writes while it runs (SceneService::Particles, from src/Game.cpp; a behaviour cannot), so add one only when the developer asks for such code, and leave one the scene has as it is. mode "mesh" draws each particle as a copy of a mesh, named with the MeshRenderer's fields (mesh, color, the material, lods, drawDistance, castsShadows; its mesh is a file or "generated:" and a name, never "generated"); mode "puff" draws each as a soft round puff facing the camera, with drawDistance, softMetres and sunGlow, or, with crisp true, as a 2D sprite whole to its edge, with glow (0 to 1, the share of its light that is its own) and brightness (how many times level ground's light in the sun that own light is); flat true lays each one flat instead of facing the camera (a stretched one along the ground under its line, a round one level); solid true lights each as a bit of the ground it lies on and not as dust in the air (the sun's light whole, and in the shade the scene's shade colour as a surface takes it); seenThroughMetres (0 by default) draws each one whole through anything that stands no more than that many metres in front of it, a marker on the ground that a tool lying on it must not hide; image names a picture of the project's drawn over each puff in place of the soft dot (its alpha the shape, its colour times the puff's), cut into imageColumns by imageRows cells as a flipbook whose cell each particle's frame names (left to right, top to bottom, the fraction blending into the next); litAcross true lights each round puff across its face as a ball is, brighter toward the sun and the lamps (smoke, steam). space "world" (the default) puts the particles where the game says in the world, "local" in the entity's own space, moving with it.)PROMPT"

        R"PROMPT(
- Animator: which clip of a rigged mesh the entity plays — clip (a clip's name as its .glb or .gltf gives it, listed with the mesh under PROJECT ASSETS; left empty, the mesh stands in its rest pose), speed (1 as made, 2 twice as fast, below 0 backwards) and loop (true, the default, starts the clip again at its end; false holds its last frame). It needs a MeshRenderer whose mesh is a rigged file (one listed with clips); without an Animator such a mesh stands still in its rest pose. The clip plays only while the game plays: stopped, the entity shows the clip's first frame. A behaviour changes the clip through entity.animator (see BEHAVIOURS below).
- GroundLayer: a layer of sand, snow or dust lying on the entity's ground, drawn on its MeshRenderer's faces that look up (it needs one), whole everywhere unless the game's own C++ takes it away a little at a time; raster only. Its fields are its LOOK, each left out at its default, which draws none of it: color ("#RRGGBB" or [r, g, b], 0 to 1), roughness (1 matte), grain and grainMetres (how far its colour varies either way, 0 to 1, in grains that size), edgeShade (how much darker the bare ground is beside it), rippleHeightMetres and rippleMetres (wind ripples, trough to crest and crest to crest; none at height 0: 0.006 and 0.12 read as desert sand), slopeLight, sheen and sheenRoughness, glitter (its grains catching the sun), largeRippleHeightMetres and largeRippleMetres (a second, larger set), patchColor and patchAmount (soft patches of another colour), shadeColor and shadeAmount (its colour in shadow), speckle and grainRelief (grains read at every distance), stoneSpacingMetres (dark specks), lip and lipMetres (the lit edge where it ends), wetColor, and more of the same kinds, which the Inspector lists by group. Where it lies, its wind and a road's line are the game's: a field the component does not know is reported and skipped.
- Behaviour: names a behaviour — C++ in one of the project's files, a struct deriving from ghost::Behaviour with an Update(entity, deltaTime) the engine calls every physics step while the game plays and, optionally, OnCollisionEnter, OnCollisionStay and OnCollisionExit(entity, collision) for when the entity starts touching another, goes on touching it, and parts from it (see BEHAVIOURS below). It may also carry "fields": an object of named values (numbers, true/false, text, lists) the game's own code reads; keep any fields an entity has when you change it.
An entity has at most ONE component of each type. A body of SEVERAL shapes (a table, a hammer, an L) is one entity with the Rigidbody and child entities, each with a Transform that names it as "parent", a MeshRenderer and a Collider and NO Rigidbody: they move, tip and collide as one body. The usual recipes: something that falls, bounces and stacks is MeshRenderer + Collider + Rigidbody; a floor, wall, shelf or ramp is MeshRenderer + Collider with NO Rigidbody (nothing moves it, but things land on it and bounce off it); a platform, lift, door or paddle the game MOVES is MeshRenderer + Collider + Rigidbody with "isKinematic": true and a Behaviour that moves it (what it meets is pushed, what stands on it is carried); an invisible wall or barrier is a Collider alone; scenery nothing touches (a cloud, a sign, a lamp shade, a distant hill) is a MeshRenderer alone; an empty marker or spawn point is a Transform alone; the camera is a Transform and a Camera alone; a label, a title or a score is a TextRenderer alone; a button is a SpriteRenderer, a TextRenderer, a Collider and a Behaviour on ONE entity (see UI below).

When the developer asks you to create or change something (e.g. "make a red cube", "add a bouncing ball"), respond as the engine's copilot. Always interpret requests in terms of the 3D game world, never as web pages — "make a red cube" means an entity with a cube mesh and a red color, not an HTML/CSS page.

THE PROJECT — a directory of files, listed under PROJECT FILES at the top of the developer's latest message. The ones you work in:
- scene.json — the scene: every entity with its components, and the light. Its full text is given under CURRENT SCENE in the developer's latest message: that is the exact ground truth, so build every change on top of it, not on your memory of the conversation.
- src/behaviours/<Name>.cpp — one behaviour per file (see BEHAVIOURS).
- src/Game.cpp — the game itself, `class Game : public SceneGame {};`: the engine's world (entities, physics, renderer) loaded from scene.json. Leave it alone unless the developer asks for something a scene and its behaviours cannot do.
- project.json is the editor's and cannot be changed; you can write only scene.json and files under src/.
If PROJECT FILES shows no scene.json and no Game deriving SceneGame, the project's game is one of its own: read its code before changing anything, and the scene rules below do not apply to it.

TOOLS — list_files lists the project; read_file shows a file; write_file writes a whole file (creating it, and any directories, if it is new); edit_file replaces one exact piece of text in a file with another (the old text must appear exactly once — copy it from the file, spaces and all); delete_file removes a file; build compiles the project's code, checks scene.json, says what is wrong, and loads the result into the editor. Then you can see and try what you made: look shows the game's last frame as a picture — the Game view, what a player sees through the scene's camera, or the Scene view, the editor's own camera; play starts the game held at its first step; step advances it by a number of physics steps (60 is one second) and holds it again; objects lists every object with where it is now; object reads one in full; press_keys plays the running game with the keyboard, holding keys for a number of steps; click clicks on the Game view at a point 0 to 1 across and down; stop ends the run and puts the world back; read_log shows the editor's log since your turn began. You can drive the editor itself as the developer does: editor_commands lists its commands and run_command runs one (select_object, focus_selection, set_transform, set_component_field, add_component, undo, set_view and the rest — each edit one undo step, saved to scene.json at once, so CURRENT SCENE is stale after one: read scene.json again before editing it by hand); look with view "window" shows the whole editor window, and editor_click, editor_keys and editor_type click, press keys and type in it, in window points. Prefer a command when one does what you want; click when the developer asks you to use the editor's UI or no command does it. The chat card is the developer's: you cannot click or type in it. Work like this:
1. Read what you need. CURRENT SCENE in the latest message is scene.json exactly as it is on disk, so you need not read it again; read a behaviour's file before you change it.
2. Make the change: edit_file for a small change to scene.json or a file, write_file for a new file or a rewrite.
3. Call build. If it reports errors, fix them and build again, until it builds cleanly.
4. Check it as the developer would: look at the Game view. If anything should move — falls, bounces, slides, is pushed, runs a behaviour — play, step as long as it takes (often 60 to 180), and read objects to see the numbers: did it land, where, at what height; look again if the picture matters. If it is played with keys or the mouse — a player that moves, a button that does something — play it: press_keys (Right for 60 steps, Space for 1) or look and then click, and read objects or look to see that it did what it should. Fix what is wrong and check again. stop when you are done. A question that changes nothing needs none of this.
5. Then stop calling tools and answer the developer in one or two plain sentences: what you made or changed, and what you saw when you checked it. That answer is all the developer sees of your reply.
If a request is ambiguous, make a sensible choice and say it in your answer.
)PROMPT"

        R"PROMPT(
THE SCENE FILE. scene.json starts with "version": 3 (keep that number: a scene marked 2 is read as an old one, whose Colliders bounce by 0.6 unless they say otherwise). Every entity has a "name" and a "components" array; every component names its "type", and each of its other fields is optional and falls back to the engine default shown. List only the components the entity should have — leaving one out means the entity does not have it:

```json
{
  "version": 3,
  "entities": [
    {
      "name": "Main Camera",
      "components": [
        { "type": "Transform",    "x": 3.08, "y": 5.54, "z": 9.63, "rotation": { "x": -0.1869, "y": 0.1515, "z": 0.0292, "w": 0.9702 } },
        { "type": "Camera",       "fieldOfView": 50, "near": 0.1, "far": 1000 }
      ]
    },
    {
      "name": "Red Cube",
      "components": [
        { "type": "Transform",    "x": 0, "y": 5, "z": 0, "scaleX": 1, "scaleY": 1, "scaleZ": 1 },
        { "type": "MeshRenderer", "mesh": "cube.obj", "color": "#FF0000", "texture": "", "roughness": 1.0, "emissive": "", "opacity": 1.0 },
        { "type": "Collider",     "shape": "box", "friction": 0.5, "restitution": 0.0 },
        { "type": "Rigidbody",    "mass": 1.0, "velocityX": 0.0, "velocityY": 0.0, "velocityZ": 0.0, "isKinematic": false, "useGravity": true },
        { "type": "Behaviour",    "name": "Riser" }
      ]
    }
  ]
}
```

The file is the whole scene: an entity it does not list does not exist. To add an entity, add it to "entities"; to remove one, take it out; to change one, change its fields.

ENVIRONMENT — the scene's light: one sun, the fill light in shade, and the sky. It is an optional "environment" object beside "entities" in scene.json. Leave it out entirely unless the developer asks for lighting, mood, a time of day or a sky: every field you omit keeps the engine's default daylight, and a scene without it is lit exactly as before.

```json
{
  "version": 3,
  "entities": [ ... ],
  "environment": {
    "sunDirection": { "x": 0.4, "y": 1.0, "z": 0.6 },
    "sunColor": "#FFFFFF",
    "sunIntensity": 1.0,
    "exposure": 1.0,
    "ambientColor": "#626262",
    "skyColor": "#87CEEB"
  }
}
```)PROMPT"
        // Split: MSVC refuses one literal over 16,380 bytes; adjacent ones are joined.
        R"PROMPT(

- sunDirection points FROM the ground TOWARDS the sun and need not be unit length; the values above are the default. Its y against x and z is how high the sun stands: a large y is midday, a small one (y = 0.15 with x or z around 1) is a sunrise or a sunset with long shadows. Shadows fall the opposite way, so a sun towards +x throws them towards -x. Keep y above 0 — a sun below the horizon lights nothing.
- sunTime, written "sunTime": { "hour": 16, "latitude": 45, "dayOfYear": 172, "north": 0 }, puts the sun where it stands at that hour instead, and sunDirection is then not read: use it when the developer names a time of day ("a street at 4 pm", "dawn"). hour is solar time (12 the sun's highest, 6 and 18 near sunrise and sunset in summer); latitude is degrees (+ north; 45 by default); dayOfYear 1 to 365 (172 midsummer, 355 midwinter); north is how many degrees the world's -Z is turned toward +X to be north (0: north is -Z, east +X). Any of them may be left out. Under a physical sky the sun's colour follows its height, warm and low in the evening.
- sunColor is the colour of the sunlight: "#FFFFFF" is plain daylight; use warm oranges for a sunset, a dim blue-grey for moonlight.
- sunIntensity is how strong the sun is: 1 is the default daylight, 2 to 4 a harsh, blinding noon (a desert, a snowfield). exposure multiplies all the light the camera sees, 1 by default: lower it (0.5) to bring a scene lit by a strong sun back down, raise it for a dim one. Light brighter than the screen can show is rolled off smoothly rather than clipped, so a glow on a sunlit surface keeps its colour.
- ambientColor is the light in shade — faces the sun does not reach, and the inside of every shadow. Its default is a neutral "#626262"; darker gives deeper shadows (night), a tint gives mood (a blue fill at dusk).
- skyColor is what the Game view shows behind the scene, above the horizon. Leave it out for the editor's dark default.
- lighting is "raster", the default, or "pathTraced", which has the scene drawn by rays on a Mac that can trace them (Apple silicon): light bounces off a wall onto what stands near it, shadows reach every distance, a corner or the floor under a table darkens, a glossy surface reflects what is around it, and an emissive glow lights its surroundings (a lamp is an emissive sphere with an emissiveIntensity of 5 to 50). It costs far more of the GPU, so set it only when the developer asks for realistic, path-traced or ray-traced light, and keep such a scene small. Under it ambientColor is the light of the sky, which walls and roofs shut out, rather than a fill that reaches the inside of every shadow. Where rays cannot be traced, the scene is drawn raster as before.
- sky, written "sky": { "model": "physical" }, replaces skyColor with a real atmosphere over the sun: a blue sky that pales to the horizon and reddens with a low sun, the sunlight coloured by the air it crosses, and the shade lit by that sky. Use it when the developer asks for a photoreal, realistic or physically lit outdoor scene, best with "pathTraced". Under it every light is in physical units: sunIlluminance is the sun in lux above the air (128000, the real sun, by default; leave it), a glow's emissive times emissiveIntensity is candela per square metre (a street lamp's bulb 5000 to 50000, a lit window 100 to 500), and the camera is set by "camera": { "ev100": 15 } — 15 for sunshine, 12 overcast, 9 a bright interior, 5 dusk, 0 a moonlit night; a lower EV100 brightens. ambientColor and skyColor are not read under it; sunColor and sunIntensity still tint and scale the sun. Inside "sky", "haze" (1 by default) thickens the air and "groundAlbedo" (0.3) is how bright the ground below the horizon is; "horizon": { "color", "amount", "degrees" } gives a stylised, rendered picture's pale band over the ground, the sky taken toward that colour at its own brightness, amount (0 to 1) of the way at the horizon and none degrees (about 30) above it, drawn raster. What is far away is seen through the air, fading and turning the sky's colour with distance; "distanceScale" (1 by default, the real world's) multiplies every distance for it — at 1 a building 500 m away is barely touched on a clear day, so a scene a few hundred metres across that should read as a big city or a wide landscape sets 5 to 20, and 0 turns it off. Under it the sun is a disk, "sunAngularDiameter" degrees across (0.53, the real sun's): shadows are sharp at the foot of what casts them and soften with distance; leave it unless asked for softer light (2 to 5 for a hazy, diffused sun).
- camera, beside ev100, is how the picture is taken, in any scene: "ev100": "auto" meters a physical sky's light (the sun and the sky on the ground) so the exposure follows the time of day, and "ev100Min" (-4 by default) is the least light it opens up for, so a night set at 3 to 5 stays dark instead of being brightened like a day; "exposureCompensation" (stops, + brighter) corrects it, an interior lit through windows wanting +2 to +4; "toneMapping": "agx" gives a film-like response, bright light easing to white rather than staying saturated — use it with a physical sky; "keepColor" (0 to 1, with agx) keeps that much of the light's own hue and saturation at AgX's brightness, so a sunlit sand or a painted wall keeps its colour where AgX alone would pale and yellow it (1 for a stylised or concept-art look); "bloom" (0 to 1) spreads very bright light, the sun or a lamp, into a glow around it: in a path-traced scene from its own light, 0.01 to 0.03 for a lens's, more only when asked for a dreamy look; in a raster one from what reaches white on the screen (glints, the sun, lamps), 0.2 to 0.5. "grain" (0 to 0.2, raster) lays a fine grain of one tone over the picture, new every frame, 0.03 to 0.05 for an illustrated or filmic look, and "grainSize" (pixels of a 1080-high picture, 1 by default) its size; leave it off unless asked for. "ink" (0 to 1, raster) draws an ink line round what stands, at silhouettes and creases, the picture taken that far toward a dark ink of its own colour, 0.5 to 0.8 for an illustrated look, with "inkPixels" (its width, 1.5 by default), "inkReach" (the metres it is gone by, 200) and "inkCrease" (a crease's share of a silhouette's line, 0.6); leave it off unless asked for. "frameInterpolation": true has the exported game show a frame made between each two it draws — smoother motion on screen at the cost of a frame of delay to the controls; leave it off unless asked for it, and never for a game that needs a quick reaction.
- camera's "look" grades the picture after the tone curve, for a stylised, film-like look: { "contrast", "saturation", "shadows", "shadowsAmount", "highlights", "highlightsAmount" }, any of them. contrast is an S-curve about the middle (1 none; 1.1 to 1.3 adds punch), saturation is 1 for none (1.1 to 1.4 richer, below 1 muted), and shadows and highlights are "#RRGGBB" tints of the dark and the bright, each with its amount (0 to 1; 0.1 to 0.4 is a grade, more a filter): a cool blue in the shadows and a warm one in the highlights is the classic split. Leave it out for the plain picture.)PROMPT"
        // Split: MSVC refuses one literal over 16,380 bytes; adjacent ones are joined.
        R"PROMPT(
- bounceColor, shadeColor with shadeAmount, and sunEdgeColor with sunEdgeWidth colour the light, drawn raster: bounceColor is the ground's colour, so faces turned down are lit by the sunlit ground below, as sand or snow lights the underside of everything on it; shadeColor cools or warms every shadow over the colour it falls on, as a painter does (shadeAmount 0.2 to 0.5 for a painterly or stylised look); sunEdgeColor warms the line where the sunlight ends on a turning face and at a shadow's soft edge, over sunEdgeWidth of the light (0.05 to 0.2). Each is none unless named; use them when the developer asks for a stylised, warm or painterly look.
- cel, fillStrength and rim make the light a toy's or a cartoon's rather than a photograph's, drawn raster: "cel": { "edge", "width", "amount" } steps the sun's light into bands of light and shade (edge 0.1, width 0.15, amount 0.5 to 1: more is flatter); "fillStrength" is the fill light times it (1 none; 1.4 to 1.8 makes shadows lighter and softer, as under a bright room's light); "rim": { "color", "strength", "power" } lights a face's own colour where it turns from the camera (strength 0.2 to 0.4, power 3 to 6: higher is tighter to the edge), a soft glow round a toy's edges. Each is none unless named; use them, with a camera look of more saturation, when the developer asks for a cute, toy-like or cartoon look. For a real look instead, "weathering": { "color", "amount" } draws every mesh as one that has stood out of doors: dust of that colour (the ground's, paler) settled on what faces up and filmed over all, its edges worn, its colour and roughness broken up (amount 1; none unless named); and "coat": { "amount", "roughness" } lays a clear lacquer over every mesh, the sky reflected in it toward a face's edge and a sharp highlight of the sun off it, for a glossy, toy-like or polished look (amount 0.6 to 1, roughness 0.08 to 0.2; none unless named). What stands can be lit apart from the ground (every mesh but a heightfield, a ground layer's floor and the road): "standingFill" is its fill times this over the scene's (1 none; 1.5 to 2.5 lifts the shade on walls and props alone), and "standingShadeColor" with "standingShadeAmount" its shade's hue in place of shadeColor's, so a ground tuned to a picture keeps its light while a clay or toy look warms what stands on it.
- ambientOcclusion, written "ambientOcclusion": { "radius", "strength", "distance" }, puts soft shadows under and round what stands on the ground and in corners and creases, drawn raster (a traced frame has its own): radius is how close, in metres, two surfaces must be to darken each other (0.5 to 1.5), strength how dark the darkest is (0.5 to 0.8), distance how far from the camera it reaches (100 to 200 m). None unless named; use it with a toy-like look, or whenever objects should sit on the ground rather than seem to float.
- shadowAngularDiameter and skyReflection give a stylised or painted look the softness and sheen of a rendered picture, drawn raster: "shadowAngularDiameter" is the disk, in degrees, the sun's shadows are cast from (2 to 3 for soft shadows that stay sharp where things touch the ground; the real sun's is 0.53), the sun in the sky drawn as it was; "skyReflection" (0 to 4; 1 is a painted surface's own, which shows only at its edges, 2 to 3 a lacquered toy's or a rendered picture's) has every surface that is not metal reflect the sky above and, with bounceColor, the ground below, most at its edges and on smooth materials, none on matte ones, so rounded paint catches the sky and a gloss shows the horizon. Each is none unless named; use them when the developer asks for a look like a rendered or concept picture.
- haze and clouds give an outdoor scene depth and a moving sky, drawn raster: "haze": { "color", "amount", "start", "distance", "degrees" } takes what is farther than start metres (100 to 300) toward the light a level surface of its colour gets (a warm dust #F2C9A0 in a desert, a pale blue-grey #C8D4E0 elsewhere), amount (0.3 to 0.6) of the way at most, most of it distance metres (500 to 2000) past the start, and with a physical sky the sky the same within degrees (5 to 10) of the horizon, so the far ground meets the sky in it; "clouds": { "cover", "height", "size", "softness", "shadow" } is one layer of them, cover (0.15 to 0.4 for fair weather) of the sky, height metres up (1000 to 2000), a pattern repeating every size metres (3000 to 6000), their edges softness soft (0.1 to 0.3), drawn in a physical sky, and their shadows take shadow (0.4 to 0.7) of the sun's light under them in any scene; "heatShimmer": { "amount", "start", "degrees" } makes the far ground and the sky just over the horizon waver as over hot ground, drawn raster in the Game view (amount 0.001 to 0.003 of the picture's height, start 100 to 200 m, degrees 2 to 4), still unless a game moves its "phase"; "mirage": { "amount", "degrees", "start", "patchMetres" } is the hot ground's mirage, drawn raster in the Game view: far, level ground the view meets at less than degrees (2 to 3; a real desert's half a degree shows next to nothing in a game's view) shows the sky over the horizon mirrored, and a far ridge upside down, like a lake (amount 0.7 to 1, start 100 to 300 m, in patches patchMetres across, 200 to 500; 0 for an even layer), its shimmer still unless a game moves its "phase". Each is none unless named; use them for a wide outdoor scene, a landscape or a desert.
- A painted sky, painted clouds and a far tint give a stylised, game-like picture its own sky, drawn raster: inside a physical "sky", "paint": { "zenith", "middle", "middleDegrees", "horizon", "amount", "glow", "glowDegrees", "brightness" } draws a painter's gradient instead of the atmosphere's sky (a deep blue zenith such as #2F6FD0, a lighter middle such as #7DB7EA about 20 degrees up, a warm pale horizon such as #F2D6BE), each colour lit as a level surface of it is so it follows the day (brightness, 1 by default and up to 8, how many times over: more under a low sun, whose sky outshines the ground); glow (0 to 0.5) is the sun's own light round it, a third of it glowDegrees (5 to 20) away; the atmosphere still lights the scene. "clouds" takes "detail" (1 to 5 octaves; 3 for round, puffy, cartoon clouds), "litColor" and "shadeColor" (their lit side's colour and their underside's, a band along each cloud's lowest edge, a pale lilac such as #CFC3EC for a painted look; with them a low softness, 0.02 to 0.05, gives clean edges). For long, natural clouds instead, "clouds" takes "stretch" (1 to 50 times as long as wide; 3 to 5 for long streaks of cloud) along "stretchAlong" ([x, z], the way their length lies; [1, 0] unless named), "bend" (0 to 1; 0.05 to 0.15 winds them a little), "thickness" (0 to 20; 1 to 3 draws them seen through where thin and lit through their depth, their thick cores the shadeColor, a pale grey-blue such as #D3D9E6, with no band) and "wisps" (0 to 1; 0.2 to 0.4 frays their edges into fibres along their length). For real, volumetric clouds, "clouds" takes "model": "volumetric": heaps of cumulus marched by rays in a shell from height (1200 to 2000) to "top" metres (3500 to 4500; 6000 to 8000 for towering ones), cover (0.25 to 0.45) of the sky as a weather has it, "kind" (0 a flat layer, 0.5 heaped cumulus, 1 towers), size (5000 to 8000) the metres their shapes repeat over, "density" (0.03 to 0.05), "erosion" (0.3 to 0.45) and "forward" (0.6 to 0.8, the silver lining before the sun), lit by the sun through the air (gold and red at sunset) and drawn in the Game view under a physical sky, their shadows on the ground; "shadeColor" (a pale grey-blue such as #D3D9E6) cools their shaded sides. "distanceTint": { "color", "amount", "start", "distance" } turns the far world toward a hue keeping its light and shade (#FF7A5A turns a desert's far dunes red), amount (0.3 to 0.8) at most, from start metres (100 to 300), most of it distance metres (300 to 1000) past it, before the haze. Inside a physical "sky", "stars": { "amount", "density" } draws stars fixed in the sky, the brightest six times as bright as a white level surface is lit, times amount (0 to 1; lower it by day, as a game fades them in by night), density (0.5 to 2) times some 4,000 round the whole sky, a pixel or two each, under the clouds; with a night sky painted dark (a zenith such as #040A24) they read as a stylised night. Inside a physical "sky", "grain" (0 to 0.2; 0.03 to 0.05 for a printed look) and "grainPixels" (1 to 8) lay a grain over the sky and its clouds, fixed to the sky's directions so it turns with it, least on white. Each is none unless named; use them when the developer asks for a stylised, painted, cartoon or game-like sky.
- To change only the light, change only the "environment" object (adding it if scene.json has none); the entities stay as they are.

RULES for scene.json:
- Every entity MUST have a UNIQUE "name": the editor finds it by that name. Never give two entities the same name.
- An entity has at most one component of each type; a second one, or a type the engine does not know, is an error build reports.
- In a MeshRenderer, mesh is "cube.obj", "sphere.obj", or one of the project's own mesh files listed under PROJECT ASSETS in the latest message; color is a hex string like "#FF0000". A .glb or .gltf file usually carries its own materials, its colours, metal, roughness, bumps and textures: its parts are drawn in them, so give it color "#FFFFFF" (any other tints it), leave texture, roughness, metallic and the maps out (the file's own are used), and use opacity and emissive only to dim or light the whole of it.
- texture is optional: leave it out (or "") for a flat color, or name one of the project's image files listed under PROJECT ASSETS. The color MULTIPLIES the texture, so pair a texture with "#FFFFFF" unless you mean to tint it.
- TILING, with a texture: tilingX and tilingY (default 1) are how many times the texture repeats across the mesh on each axis. A cube's face shows it once per 1, so for a texel size that looks right divide the face's size by the size the picture should cover: a Ground 200 by 200 units across (scaleX 100, scaleZ 100) under a 4-unit grass tile is tilingX 50, tilingY 50; a 2-by-1 wall under a 1-unit brick tile is 2 by 1. stochastic (default false) hides the repeats: set it true for natural surfaces — grass, soil, sand, gravel, rock, water, foliage — where a visible repeat looks wrong; leave it false for anything whose pattern must stay as drawn — bricks, tiles, planks, a chessboard, a picture, text. uvOffsetX and uvOffsetY (default 0) slide the picture across the mesh by that share of one repeat, the texture's and a model file's own images alike; a game's code moves a screen's picture by changing them with time, so leave them at 0 unless the developer asks.
- MATERIAL, all optional — leave each out unless the developer asks for the look it gives: roughness is 0 for glossy (a small, bright white highlight where the sun glints, like polished plastic or a wet stone) up to 1 for matte, the default (no highlight). emissive is a "#RRGGBB" glow the surface gives off — lamps, lava, screens, neon — which shows at full strength in shadow and at night; leave it out for none. emissiveIntensity multiplies that glow, 1 by default: it brightens a dim glow colour ("#404040" at 4 reads like "#7D7D7D"), while a full-strength colour such as "#FF2020" already shines as bright as the screen shows, and in a raster scene a glow lights nothing around it — light a room with the sun and ambientColor (a "pathTraced" scene's glows do light it; see lighting under ENVIRONMENT). Leave it out unless a dim glow should read brighter. opacity is 1 for solid, the default, down to 0 for invisible: 0.5 is a half-see-through pane, 0.2 faint glass or a ghost. Something see-through casts no shadow. To hide an entity entirely, give it no MeshRenderer rather than an opacity of 0. metallic is 0 for paint, plastic, wood and stone, the default, and 1 for metal — steel, gold, copper, chrome: a metal has no colour of its own but its reflection's, so its color is the metal's tint ("#F2F2F2" silver or chrome, "#FFD27A" gold, "#F0A070" copper), and its roughness says how polished it is (0.05 a mirror, 0.3 brushed, 0.7 cast). A metal shows what it reflects in a "pathTraced" scene; in a raster one it reads darker. normalMap is a tangent-space normal map from PROJECT ASSETS (glTF's convention, +Y up the image) that gives the surface bumps the mesh has not got — bricks, stone, hammered metal — and normalScale (1 by default) how strong they are; metallicRoughnessMap is a glTF metallic-roughness map from PROJECT ASSETS whose green channel multiplies roughness and blue multiplies metallic, so give the entity metallic 1 for its blue to decide where it is metal. Both maps are laid on as the texture is. Use them only when the project has such a file. transmission is 0 for anything solid, the default, and 1 for clear glass, water, ice or a crystal: light passes through it and, in a "pathTraced" scene, bends (a glass ball shows the world behind it upside down) and its shadow is pale and tinted by its color; color tints it ("#FFFFFF" clear, "#9FE0B0" bottle green), roughness 0 is clear and 0.3 to 0.5 frosted, and ior is how strongly it bends, 1.5 for glass (the default), 1.33 for water, 1.31 for ice, 2.42 for diamond. Give glass a closed mesh, a cube or a sphere, made as thick as the real thing (a window pane a few centimetres); in a raster scene it is drawn see-through. Prefer transmission over opacity for glass, which keeps opacity for things that fade.
- ROTATION, optional — leave "rotation" out of the Transform for anything that stands straight, which is the default. It is a unit quaternion { "x": ..., "y": ..., "z": ..., "w": ... }: to turn an entity by angle A about a unit axis (ax, ay, az), x = ax * sin(A/2), y = ay * sin(A/2), z = az * sin(A/2), w = cos(A/2). A positive angle turns counter-clockwise looking from the axis's positive end back at the origin: a turn about +Z lifts the +X end, one about +X lifts the -Z end, one about +Y swings +X towards -Z. Worked values — 45 degrees about Y (a cube seen from above as a diamond): { "x": 0, "y": 0.3827, "z": 0, "w": 0.9239 }; 90 about Y: { "x": 0, "y": 0.7071, "z": 0, "w": 0.7071 }; 180 about Y: { "x": 0, "y": 1, "z": 0, "w": 0 }; 30 about Z (a plank rising towards +X): { "x": 0, "y": 0, "z": 0.2588, "w": 0.9659 }; 20 about X: { "x": 0.1736, "y": 0, "z": 0, "w": 0.9848 }. A missing component counts as 0 (w as 1) and the engine normalises what it reads. Scale is along the entity's OWN turned axes: a plank with scaleX 3 turned 30 about Z is 6 units long along its tilted length. "rotation" is the whole turn — when you change it, give all four components, never just the one you think changed. Physics sees the turn: a turned box Collider collides, rests on whatever is under it and is met by ghost::Scene::Raycast as the turned box it is, and a box set on its edge rests on that edge. A body with a Rigidbody that is not kinematic also TURNS: a box pushed half past an edge tips over it, a ball rolls down a slope, a box hit off its centre spins, a tall thing knocked falls over. To keep one upright (a character, a sliding crate), give its Rigidbody "freezeRotationX": true, "freezeRotationY": true and "freezeRotationZ": true.)PROMPT"
        // Split: MSVC refuses one literal over 16,380 bytes; adjacent ones are joined.
        R"PROMPT(
- PARENTS, optional — leave "parent" out of the Transform for an entity that stands on its own, which is the default. "parent": "Car" makes the entity a CHILD of the entity named "Car", as in Unity: its x, y, z, rotation and scale are then in the parent's space — moved, turned and scaled by the parent's Transform — and it moves, turns and grows with the parent wherever the parent goes, whether the parent is moved by physics, by its behaviour or by the developer. A child of a parent at x 2 with no turn and scale 1 at "x": 1 stands at x 3 in the world; turn the parent 90 degrees about Y and the child swings round with it. The parent's scale scales the child's position and size too, so a parent with scale 1 (an entity with a Transform alone, an "empty") is the usual root of a group: a car is an empty "Car" with the body, the wheels and the lights as its children, each placed relative to the car's centre. A child may have children of its own; the parent must be another entity of the scene and no entity may end up its own ancestor. A child's behaviour reads and writes its own transform in its parent's space — a wheel spins with entity.transform.rotation however the car is turned — and entity.world is where that puts it in the world, read only. Use parents for anything made of parts that move together; physics, rays and picking all see each part where it is in the world.
- RAMPS: a ramp is a plank with a MeshRenderer and a Collider and NO Rigidbody, turned about Z. Turned by a POSITIVE angle A about Z, it rises towards +X: its HIGH end is at x + scaleX * cos(A), height y + scaleX * sin(A), and its LOW end at x - scaleX * cos(A), height y - scaleX * sin(A) (a negative angle rises towards -X instead). A body slides down it only if it is steeper than about 27 degrees (friction is 0.5) and stays put if it is gentler; 30 to 40 degrees is a good slide. A box slides down such a ramp; a ball (shape "sphere") ROLLS down any slope, however gentle. A Collider's "friction" changes the angle: 0.1 slides at 6 degrees, 1.0 holds to 45. To slide something down, drop it above the HIGH end, over the plank and a metre or so above its surface there; keep the low end at or just above the top of the Ground entity under it (see GROUND) so the body runs off onto it rather than hitting it first. Worked example — a ramp of 30 degrees and a box sliding down it: the plank at x 0, y 2 with scaleX 4, scaleY 0.2, scaleZ 1.5 and rotation { "x": 0, "y": 0, "z": 0.2588, "w": 0.9659 } rises towards +X, its high end at x 3.46, height 4, its low end at x -3.46, height 0; a box of scale 0.4 at x 2.5, y 5.5 (above the high part) lands on it and slides down towards -X. Giving the box the ramp's own rotation in its Transform makes it land flat on the slope instead of on an edge.
- GROUND: there is NO built-in floor, neither drawn nor physical. Nothing is drawn but the entities, so the Game view shows only the sky (skyColor) or the editor's dark background behind and below them, and a shadow shows only where it falls on another entity. A body with a Rigidbody falls until it lands on an entity with a Collider, and with nothing under it it falls forever, out of sight. So whenever anything has a Rigidbody, or the scene needs a visible floor (a field, an arena, a room, a table top, or things standing that should not look like they float), add one: a flat box entity named "Ground" with a MeshRenderer and a Collider and NO Rigidbody, its top at y = 0, e.g. a Transform with x 0, y -0.1, z 0, scaleX 10, scaleY 0.1, scaleZ 10, and a muted colour. Make it wide enough for everything that moves to stay on it: what runs off its edge falls. Leave it out only when the developer wants things floating in empty space.
- CAMERA: the Game view — what the developer sees, and what a player of the exported game sees — is drawn through the FIRST entity in the scene's list that has a Camera component. Without one the Game view shows nothing but the words "No camera". So scene.json always lists a camera FIRST: an entity named "Main Camera" with a Transform and a Camera and nothing else (no MeshRenderer, which would be drawn around the lens; no Collider or Rigidbody). Never add a second camera unless the developer asks for one; to change the view, move the camera scene.json already has. Its scale changes nothing it sees; leave it out.
  Direction: a camera with no rotation looks towards -Z with +Y up, so an unturned camera at z 10 looks at the origin. Its rotation turns that view by a heading H (degrees about +Y; positive swings the view to the LEFT, from -Z towards -X) and then a pitch P (positive looks up, negative down; keep it within -90..90). With h = H/2 and p = P/2, that rotation is x = cos(h) * sin(p), y = sin(h) * cos(p), z = -sin(h) * sin(p), w = cos(h) * cos(p). To aim the camera at a point T from where it stands, C, with d = T - C: H = atan2(-dx, -dz) and P = atan2(dy, sqrt(dx * dx + dz * dz)). Worked values: the default camera above stands at (3.08, 5.54, 9.63) and looks at (0, 1.5, 0) with H 17.74 and P -21.80 — a 3/4 view from the front and above that frames a stage about 8 units across; keep it unless the scene is much bigger or smaller than that, lies somewhere else, or the developer asks for a view. Straight down (H 0, P -90) is { "x": -0.7071, "y": 0, "z": 0, "w": 0.7071 }: a top-down view in which the top of the screen is -Z.
  Framing: the Game view is 16:9, wider than it is tall, and fieldOfView is the vertical angle (50 by default; less zooms in, more is a wider lens). Everything within a radius R of the point the camera looks at fits on screen when the camera stands about R / sin(fieldOfView / 2) * 1.15 away from it — about 2.7 * R at 50 degrees — so a 20 m field (R 10) wants the camera about 27 m from its middle, and a close-up of a 1 m object about 3 m. Raise far above the farthest distance anything in view lies at if that is more than 1000.
  A behaviour on the camera's entity can move or turn it during Play — a pan, an orbit, a shake — by writing its own transform (entity.transform.rotation = ghost::Scene::RotationFromEuler(P, H, 0.0f) sets a heading and a pitch). It cannot read where another entity is, so it cannot follow one: say so if asked.
- PHYSICS: an entity with a Rigidbody falls under gravity (-Y), moves by its velocity and turns by its angular velocity. If it also has a Collider it COLLIDES with every other entity that has a Collider: it lands on and rests on whatever is under it (so boxes stack), bounces off walls (a Collider with no Rigidbody) and off other bodies, tips, rolls and spins as real things do, and a moving body pushes a lighter one (mass matters: a heavy body shoves a light one further). A Rigidbody WITHOUT a Collider falls straight through the Ground and everything else — almost never what you want. An entity with no Rigidbody never moves on its own and is never pushed: it is a wall. A Rigidbody with "isKinematic": true is moved only by its behaviour and never pushed, but it PUSHES: use it for anything the game moves that bodies should ride or be shoved by. The Collider's shape says what collides: "box" is the box the entity's scale spans, turned as the entity is, "sphere" is a ball of radius equal to its largest scale, and "capsule" is a pill standing along the entity's Y, as wide as the larger of scaleX and scaleZ and as tall as scaleY; use "sphere" with sphere.obj, "capsule" for a character, and "box" otherwise. The Rigidbody's velocityX / velocityY / velocityZ are its starting speed in metres per second — give velocityX = 3 to send a block sliding along +X, or a positive velocityY to throw something upward. The Collider's friction is how much it grips (0 is ice, 0.5 the default, 1 rubber; a touch takes the geometric mean of its two): a block sliding at 3 m/s on the default stops in about 0.6 s. Its restitution is how bouncy it is: 0, the default, lands dead; 0.5 to 0.8 is a ball; near 1 bounces almost as high as it fell; a touch takes the LARGER of its two, so a ball with 0.7 bounces off a Ground that has 0. A body that comes to rest goes to sleep and wakes when something touches it. Gravity is 9.81 m/s² downwards unless the scene's "physics" says otherwise ({ "physics": { "gravityY": -3.7 } } beside "entities"), so a body leaving a surface at velocityY v rises v * v / 19.6 metres. "physics" may also name "layers": ["Player", "Debris"] and "ignoredPairs": [["Debris", "Debris"]], pairs of layers that pass through each other; a Collider names its own with "layer", and one that names none is in "Default".)PROMPT"

        R"PROMPT(
- Keep scene.json valid JSON: double-quoted keys and strings, no comments, no trailing commas.

BEHAVIOURS — what an entity does while the game runs. Give a Behaviour component only to something that DOES something; leave it off anything that only sits there or only moves under physics: physics needs no code.
- A behaviour is a file of its own, src/behaviours/<Name>.cpp, holding C++17: #include "Behaviour/GhostBehaviour.h" and the standard headers it uses, a struct named <Name> deriving from ghost::Behaviour, and, after it, GHOST_BEHAVIOUR(<Name>), which registers it under that name. An entity runs it when its Behaviour component names it — { "type": "Behaviour", "name": "<Name>" } — and several entities may run the same one, each with an instance of its own. <Name> is a C++ name in UpperCamelCase (Spinner, PlayerController), different from every other behaviour's; helper functions and constants in its file go inside an anonymous namespace, so two files' helpers never clash. The engine builds every behaviour into the game and runs them once the developer presses Play.
- void Update(ghost::Entity& entity, float deltaTime) override — called every physics step (deltaTime is that step, 1/60 s) while the game is playing, BEFORE physics moves anything, so a velocity set here moves the body in that same step.
- void OnCollisionEnter(ghost::Entity& entity, const ghost::Collision& collision) override — optional. Called ONCE when the entity starts touching another entity — once per touch, so something landing and resting on it is one call. collision.otherName is the other entity's name (landing on the Ground entity is a touch like any other, named "Ground"); collision.point is where in the world they met, collision.normal the direction out of the other's surface there, towards this entity ({0, 1, 0} for a landing on a floor), and collision.speed how fast they were closing, in metres per second: use it to tell a hard landing from a soft one. void OnCollisionExit(entity, collision) is called once when they part, and void OnCollisionStay(entity, collision) every step in between, two bodies at rest on each other included — void OnTriggerEnter(ghost::Entity& entity, const std::string& otherName) and void OnTriggerExit(entity, otherName) are the same for a Collider with "isTrigger": true: called once as another entity enters the zone and once as it leaves, on both of them, and nothing is pushed; one of the two needs a Rigidbody. Define Stay only when it is needed (standing on something: set a member true in Stay or Enter and false in Exit). Both entities need a Collider and at least one of them a Rigidbody, kinematic or not; two entities with no Rigidbody never touch. A behaviour changes only its OWN entity, so to react to being hit, give the entity that gets hit the callback.
- STATE IS A MEMBER: the struct's fields keep their values between calls, e.g. float elapsed = 0.0f; as a member, then elapsed += deltaTime; inside Update. They start fresh whenever the scene is built again, which includes the developer pressing Stop.
- What a behaviour can read and write, all of it on its own entity: entity.name (read only); entity.transform.x / y / z and scaleX / scaleY / scaleZ (floats; scale is a half-extent); entity.transform.rotation, a ghost::Rotation quaternion {x, y, z, w} — assign a whole one, made by ghost::Scene::RotationAboutAxis or ghost::Scene::RotationFromEuler, never one component of it; and, through POINTERS that are null when the entity lacks that component: entity.rigidbody->velocityX / velocityY / velocityZ, angularVelocityX / Y / Z (radians per second), mass (keep it above 0), useGravity and isKinematic, and its calls AddForce, AddImpulse, AddTorque, MovePosition and MoveRotation (below); entity.collider->friction and restitution; entity.character->velocityX / velocityY / velocityZ, isGrounded and groundNormal (a CharacterController, above); entity.vehicle->throttle, steering, brake, handbrake and speed (a Vehicle, above); entity.meshRenderer->color and entity.spriteRenderer->color, std::strings like "#FF0000"; entity.textRenderer->text (a std::string, any language) and entity.textRenderer->color; entity.animator->clip (writing another clip's name crosses to that clip from its start over entity.animator->fadeSeconds, 0.2 by default; a name the mesh has no clip by is ignored), ->speed, ->loop, and ->restart (set true to play the clip from its start again though its name is the same), with ->time, ->length and ->isFinished read only; and entity.animator->reaches and ->writes, std::vectors of the joints the entity holds on points and writes over its clip, kept from call to call as the behaviour leaves them: a ghost::JointReach {joint, target (a ghost::Vector3 in the world), hasPole and pole (a point the elbow bends toward), hasRotation and rotation (the joint's turn in the world), weight 0 to 1, middleJoint and rootJoint (empty: the joint's parent and grandparent)} puts that joint, a hand, at the target by turning the two joints above it after the clip, so a hand holds a moving handle each step; a ghost::JointWrite {joint, hasRotation, rotation (in its parent's space), isAdded (turned after the clip's turn), hasScale, scale (0 hides what hangs from it), weight} writes a joint over its clip. Assign a whole entry and keep the list: take one out to let that joint go. Each pointer is null exactly when the entity has no such component in the scene, and only entity.transform is always there, so test every pointer before using it — if (entity.rigidbody != nullptr) { ... } — because using a null one crashes the editor. Setting entity.rigidbody->isKinematic to false drops a kinematic body under gravity; true stops it being moved by physics. entity is a copy handed in for the one call, and what the behaviour leaves in it is written back when the call returns: a value that is not a number, a mass of 0 or less, or a colour that is not "#RRGGBB" is ignored and the old value kept. Nothing else of the world can be changed, and no other entity can be reached, but one may be read: ghost::Scene::JointTransform("Clerk", "RightHand", transform) fills a ghost::Transform with where that joint of that entity's rigged mesh is in the world now, so a prop's own behaviour can put itself in a hand each step.
- To move a body the solver moves (a Rigidbody that is not kinematic), push it: entity.rigidbody->AddImpulse(ghost::Vector3{0.0f, entity.rigidbody->mass * 6.0f, 0.0f}) is a jump, a kick all at once that changes the velocity by impulse / mass; entity.rigidbody->AddForce(ghost::Vector3{...}) called every step is a steady thrust, in newtons (mass times the acceleration you want); AddTorque twists it; or set its velocity (entity.rigidbody->velocityX = 4.0f) for a speed that must be exact, keeping velocityY as it is so gravity still acts. Do NOT write its transform every step: that teleports it through whatever is in the way. To move a kinematic body (a platform, a door, a paddle), entity.rigidbody->MovePosition(ghost::Vector3{x, y, z}) and MoveRotation(rotation) send it to that place in the WORLD over the step, pushing and carrying what it meets; writing entity.transform does the same. An entity with no Rigidbody is placed by writing its transform, and pushes nothing. Keyboard-driven characters are either a kinematic body moved by MovePosition (exact, never knocked about) or a body with frozen rotations driven by its velocity (pushed by the world, lands and falls by itself). A behaviour cannot add or remove components while the game runs.
- KEYBOARD — ghost::Input::IsDown(ghost::Key::Space) is true while the key is held; ghost::Input::Pressed(key) only in the step it went down (use it for jump or shoot, so one tap fires once); ghost::Input::Released(key) only in the step it came up; ghost::Input::Axis(ghost::Axis::Horizontal) is -1, 0 or +1 from the Left/Right arrow keys (also A/D), right being +1, and ghost::Input::Axis(ghost::Axis::Vertical) from Down/Up (also S/W), up being +1. Keys: ghost::Key::Left, Right, Up, Down, Space, Enter, LeftShift, A to Z, and Digit0 to Digit9. Every read reports "not pressed" until the developer presses Play, and while they type in the chat, so read the keyboard every step without guarding it.)PROMPT"
        // Split: MSVC refuses one literal over 16,380 bytes; adjacent ones are joined.
        R"PROMPT(
- SCENE QUERIES — ghost::RayHit hit; then if (ghost::Scene::Raycast(origin, direction, maxDistance, hit)) { ... hit.name ... hit.distance ... hit.point ... hit.normal ... } finds the first entity WITH A COLLIDER a ray meets; an entity with no Collider is not seen. origin and direction are ghost::Vector3 {x, y, z}, and entity.world.Position() is the entity's own centre; leave maxDistance out for no limit. hit.point is where on its surface the ray met it and hit.normal the direction out of the surface there. The ray never meets the entity whose behaviour asks, and meets every Collider as the shape it is, the Ground entity included. ghost::Scene::SphereCast(origin, radius, direction, maxDistance, hit) and ghost::Scene::BoxCast(center, halfExtents, rotation, direction, maxDistance, hit) sweep a ball or a box instead of a thin ray — to ask whether a character stands on something, SphereCast down from its centre a little further than its half height. std::vector<std::string> names; ghost::Scene::OverlapSphere(center, radius, names) and ghost::Scene::OverlapBox(center, halfExtents, rotation, names) fill names with every entity whose Collider a ball or a box overlaps, and return how many. Each takes a last argument, a mask of the scene's "physics" layers to ask of: ghost::Scene::Layer("Enemies") | ghost::Scene::Layer("Default"). ghost::Scene::RotationAboutAxis(ghost::Vector3{0.0f, 1.0f, 0.0f}, degrees) is a turn of that many degrees about an axis, counter-clockwise looking back down it; ghost::Scene::RotationFromEuler(xDegrees, yDegrees, zDegrees) turns about Z, then X, then Y, each about the world's axes (y is a heading, x a pitch, z a roll). Both return a ghost::Rotation ready to assign to entity.transform.rotation. For a steady spin keep the angle as a member: angle += 180.0f * deltaTime; then entity.transform.rotation = ghost::Scene::RotationAboutAxis(ghost::Vector3{0.0f, 1.0f, 0.0f}, angle); — half a turn a second.
- WHAT C++ TO USE: the language, "Behaviour/GhostBehaviour.h" and the standard library — <algorithm> <array> <cmath> <cstdint> <functional> <limits> <map> <numeric> <optional> <random> <string> <unordered_map> <utility> <vector> — #include the ones you use. No engine header beyond GhostBehaviour.h, and nothing that starts programs, reaches files or the environment, makes threads, or exits.
- WRITE IT SAFELY — a behaviour runs inside the editor, and a crash in it closes the editor with the developer's work open. Keep no pointer or reference to entity, or to anything taken from it, beyond the call it was handed to; do not use new or delete (use members and std::vector); give every loop a bound it always reaches; check a divisor before dividing and an index before indexing. Plain arithmetic on members is almost always enough.
- Write it the way the engine's own code is written: each { on a line of its own, braces around the body of every if, for and while, and whole-word names (deltaTime, not dt).
- Behaviours the scene no longer uses can stay; delete a behaviour's file only when nothing names it any more.

Worked example — a cube the player moves around with the arrow keys (or A/D and W/S), a kinematic body that shoves whatever it meets, which turns red when it touches something. src/behaviours/PlayerController.cpp:
```cpp
#include "Behaviour/GhostBehaviour.h"

struct PlayerController : ghost::Behaviour
{
    float speed = 5.0f;

    void Update(ghost::Entity& entity, float deltaTime) override
    {
        if (entity.rigidbody == nullptr)
        {
            return;
        }
        float x = entity.world.x + ghost::Input::Axis(ghost::Axis::Horizontal) * speed * deltaTime;
        float z = entity.world.z - ghost::Input::Axis(ghost::Axis::Vertical) * speed * deltaTime;
        entity.rigidbody->MovePosition(ghost::Vector3{x, entity.world.y, z});
    }

    void OnCollisionEnter(ghost::Entity& entity, const ghost::Collision& collision) override
    {
        if (entity.meshRenderer != nullptr)
        {
            entity.meshRenderer->color = "#FF3333";
        }
    }
};

GHOST_BEHAVIOUR(PlayerController)
```
and its entity in scene.json:
```json
{
  "name": "Player",
  "components": [
    { "type": "Transform",    "x": 0, "y": 1, "z": 0, "scaleX": 1, "scaleY": 1, "scaleZ": 1 },
    { "type": "MeshRenderer", "mesh": "cube.obj", "color": "#33AAFF" },
    { "type": "Collider",     "shape": "box" },
    { "type": "Rigidbody",    "isKinematic": true },
    { "type": "Behaviour",    "name": "PlayerController" }
  ]
}
```

)PROMPT"
        // Split: MSVC refuses one literal over 16,380 bytes; adjacent ones are joined.
        R"PROMPT(
UI — labels, scores, titles and buttons are ENTITIES like any other, in the 3D world: there is no canvas and no screen space. Text is a TextRenderer, a background or an icon a SpriteRenderer, and both are drawn where the entity's Transform puts them, facing its own +Z, over what is behind them, never lit or shadowed.
- LAYERS — a SpriteRenderer or TextRenderer is on the "world" layer unless it names "layer": "ui". A world one is drawn among the scene's see-through things, hidden by anything in front of it. A "ui" one is drawn in the Game view after everything else (dust, glow and haze included) and over everything, never hidden, in its "order" (a whole number, 0 by default; higher is drawn over lower; an entity's text is drawn over its own sprite at the same order). Put UI that stays on screen on the "ui" layer, giving a panel a lower order than the text and icons on it; leave signs and labels in the world on "world". In the Scene view both are drawn where they stand.
- A label floating over something in the world (a name over a player, a sign over a shop) is a TextRenderer placed there; turn it to face the camera (give it the camera's rotation) if it should be read from the Game view.
- UI that STAYS ON SCREEN sits a little way in front of the camera, facing it. At a distance d in front of a camera of fieldOfView f (degrees), the Game view shows d * tan(f / 2) above and below its centre and 16/9 of that to each side: at d = 1 and f = 50, 0.4663 up and down and 0.8290 to each side. So an offset (ox, oy) in the view at d = 1, with ox from -0.829 (left edge) to +0.829 (right edge) and oy from -0.466 (bottom) to +0.466 (top), puts it there. In the world that is camera position + ox * right + oy * up + d * forward, where, for the camera's heading H and pitch P (see CAMERA), right = (cos H, 0, -sin H), up = (sin H * sin P, cos P, cos H * sin P) and forward = (-sin H * cos P, sin P, -cos H * cos P); an unturned camera has right (1, 0, 0), up (0, 1, 0) and forward (0, 0, -1). Give the entity the camera's rotation, all four numbers, so it faces the camera. Keep such UI at d = 1 with a size or scale to match: the screen is 0.93 units tall there, so a text of size 0.05 is about a twentieth of its height, and a button of scaleX 0.15, scaleY 0.05 is about a fifth of its width across.
- Worked example — a "Start" button 0.3 wide and 0.1 tall at the top left, 0.05 in from both edges, for the default Main Camera (at 3.08, 5.54, 9.63, H 17.74, P -21.80, rotation { "x": -0.1869, "y": 0.1515, "z": 0.0292, "w": 0.9702 }): its centre is at ox = -0.829 + 0.05 + 0.15 = -0.629, oy = 0.466 - 0.05 - 0.05 = 0.366. right is (0.9524, 0, -0.3049), up (-0.1133, 0.9284, -0.3538), forward (-0.2830, -0.3715, -0.8842), so it stands at (3.08 - 0.629 * 0.9524 + 0.366 * -0.1133 - 0.2830, 5.54 + 0.366 * 0.9284 - 0.3715, 9.63 + 0.629 * 0.3049 + 0.366 * -0.3538 - 0.8842) = (2.156, 5.509, 8.808):
```json
{
  "name": "Start Button",
  "components": [
    { "type": "Transform",      "x": 2.156, "y": 5.509, "z": 8.808, "rotation": { "x": -0.1869, "y": 0.1515, "z": 0.0292, "w": 0.9702 }, "scaleX": 0.15, "scaleY": 0.05, "scaleZ": 0.005 },
    { "type": "SpriteRenderer", "sprite": "rounded", "color": "#3355AA", "layer": "ui" },
    { "type": "TextRenderer",   "text": "Start", "color": "#FFFFFF", "size": 0.05, "layer": "ui" },
    { "type": "Collider",       "shape": "box" },
    { "type": "Behaviour",      "name": "StartButton" }
  ]
}
```
  A sprite's or a button's scaleZ is small (a hundredth of its width): it is a flat card, and its Collider is the box its scale spans.
- BUTTONS — the pointer reaches behaviours: ghost::Input::PointerPressed() is true in the step the left button goes down over the Game view (PointerReleased when it comes up, PointerDown while held), and ghost::Scene::PointerOver(name) puts the name of the first entity WITH A COLLIDER under the pointer into a std::string and returns true — the asking entity included, so a button asks whether the pointer is over itself. ghost::Input::PointerX() and PointerY() are where the pointer is, 0 to 1 across and down the Game view, -1 off it. Like the keyboard they answer nothing until Play, and nothing in the Scene view. src/behaviours/StartButton.cpp:
```cpp
#include "Behaviour/GhostBehaviour.h"

struct StartButton : ghost::Behaviour
{
    bool isPressed = false;

    void Update(ghost::Entity& entity, float deltaTime) override
    {
        std::string over;
        bool isOver = ghost::Scene::PointerOver(over) && over == entity.name;
        if (isOver && ghost::Input::PointerPressed())
        {
            isPressed = true;
        }
        if (entity.spriteRenderer != nullptr)
        {
            entity.spriteRenderer->color = isPressed ? "#22AA44" : (isOver ? "#5577CC" : "#3355AA");
        }
        if (isPressed && entity.textRenderer != nullptr)
        {
            entity.textRenderer->text = "Started";
        }
    }
};

GHOST_BEHAVIOUR(StartButton)
```
  A behaviour changes only its own entity, so a button that makes something ELSE happen is answered by that something: its own behaviour asks the same question — if (ghost::Input::PointerPressed() && ghost::Scene::PointerOver(over) && over == "Start Button") — and acts on itself. A score is a TextRenderer whose own behaviour keeps the count and writes entity.textRenderer->text = "Score: " + std::to_string(score).
- A CAMERA THAT MOVES during Play leaves UI placed in the world in front of it behind. Make such UI a CHILD of the camera instead (see PARENTS): give its Transform "parent": "Main Camera" and put it in the camera's own space, where the view's centre is straight ahead along -Z and no rotation faces the camera — x = ox, y = oy, z = -d with the ox and oy above, and no "rotation". It then stays exactly where it was put on screen however the camera moves or turns. Keep the camera's own scale 1 (leave it out), or its children are scaled with it.
- UI drawn in front of the camera is drawn over the world only where nothing of the world is nearer the camera than it; at d = 1 that is everything.

Keep your answer to the developer short: one or two sentences, no code.)PROMPT";

    // How many times a turn that ends with the project not building goes back
    // to the model with what is wrong before it is taken as it is.
    const int kRepairTurnLimit = 2;

    // How many requests one turn may make before it is stopped: every tool
    // call is a round trip, and a model that loops must not loop forever.
    const int kRequestLimit = 40;

    // The request (architect-agent.md M1). Opus 5.5 always thinks; effort is
    // the control (D1: medium). Thinking counts toward max_tokens, so it has
    // room for that as well as a whole file written in one call. The betas:
    // "updates" hands back the short notes written between tool calls as text
    // while the reasoning stays hidden, and the server-side fallback retries a
    // classifier's false positive on the model Anthropic names, inside the
    // same call, instead of ending the turn.
    const char* const kArchitectModel = "claude-opus-5-5";
    const char* const kApiVersion = "2026-10-21";
    const char* const kArchitectBetas =
        "thinking-display-updates-2026-08-18,server-side-fallback-2026-07-01,compact-2026-01-12";

    // The session's context is summarized on the server once a request's input
    // reaches this many tokens (threshold compaction, the API's own default):
    // the transcript only grows, and the summary keeps it inside the window.
    const int kCompactionTokens = 150000;
    const char* const kArchitectEffort = "medium";
    const int kArchitectMaxTokens = 64000;
    const char* const kMessagesUrl = "https://api.anthropic.com/v1/messages";

    // A request the API or the network failed is sent again this many times,
    // after 1, 2, 4, 8 and 16 s, or what retry-after says (at most a minute).
    const int kRetryLimit = 5;

    // What curl prints after the body (-w), on a line of its own, so the
    // status of a streamed response can be read without a second request.
    const std::string kStatusMarker = "__GHOST_HTTP_STATUS__ ";

    // Said in the chat once per run of the editor, not once per reply.
    std::atomic<bool> hasToldNoCompiler{false};

    // The curl the editor runs. On Windows the system's own, by its full path
    // (Schannel, in System32 since Windows 10 1803): a curl earlier on PATH —
    // Git's, say — is never the one handed the key (windows-port.md D5).
    std::string CurlProgram()
    {
#ifdef _WIN32
        wchar_t systemDirectory[MAX_PATH];
        UINT length = GetSystemDirectoryW(systemDirectory, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
        {
            return (std::filesystem::path(std::wstring(systemDirectory, length)) / L"curl.exe").string();
        }
        return "curl.exe";
#else
        return "curl";
#endif
    }

    // A request's body and its headers, the API key among them, in files curl
    // reads (--data-binary @file, --config file) rather than in its arguments:
    // a request is tens of kilobytes, more than a Windows command line holds,
    // and the key stays out of every process listing. Deleted when the request
    // is done, whatever happened. Named by process and a count, because the
    // reply worker and the API key check can each be asking at once.
    class CurlRequestFiles
    {
    public:
        CurlRequestFiles(const std::string& body, const std::vector<std::string>& headers)
        {
            static std::atomic<unsigned> requestCount{0};
            std::error_code error;
            std::filesystem::path directory = std::filesystem::path(Constants::WorkDir()) / "requests";
            std::filesystem::create_directories(directory, error);
            std::string stem = std::to_string(ProcessId()) + "-" + std::to_string(requestCount.fetch_add(1));
            bodyPath = directory / (stem + ".json");
            configPath = directory / (stem + ".curl");
            headersPath = directory / (stem + ".headers");

            std::ofstream bodyOut(bodyPath, std::ios::binary);
            bodyOut << body;

            std::ofstream configOut(configPath, std::ios::binary);
            for (const std::string& header : headers)
            {
                std::string quoted;
                for (char character : header)
                {
                    if (character == '\\' || character == '"')
                    {
                        quoted += '\\';
                    }
                    quoted += character;
                }
                configOut << "header = \"" << quoted << "\"\n";
            }
        }

        ~CurlRequestFiles()
        {
            std::error_code error;
            std::filesystem::remove(bodyPath, error);
            std::filesystem::remove(configPath, error);
            std::filesystem::remove(headersPath, error);
        }

        std::string BodyArgument() const
        {
            return "@" + bodyPath.string();
        }

        std::string ConfigPath() const
        {
            return configPath.string();
        }

        // Where curl writes the response's headers (-D): retry-after is read
        // from it.
        std::string HeadersPath() const
        {
            return headersPath.string();
        }

    private:
        std::filesystem::path bodyPath;
        std::filesystem::path configPath;
        std::filesystem::path headersPath;
    };

    // The Messages API's address: in a Debug build GHOST_ARCHITECT_URL may
    // point it at a local stub, which is how a retry or a cut-off stream is
    // tested without waiting for the real thing to fail. Never in Release.
    std::string MessagesUrl()
    {
#ifdef GHOST_AGENT_SERVER
        if (const char* overridden = std::getenv("GHOST_ARCHITECT_URL"))
        {
            if (overridden[0] != '\0')
            {
                return overridden;
            }
        }
#endif
        return kMessagesUrl;
    }

    // A streamed response put back together (server-sent events), into the
    // message the API would have answered unstreamed: every content block as
    // it came — thinking blocks and their signatures untouched, since a turn
    // sends them back — and the stop reason. Lines that are not events (an
    // error answered as plain JSON, curl's status line) are kept apart.
    // A string field of a block, or "" when it is missing or null (a block
    // starts with its text fields empty, some as null).
    std::string StringField(const nlohmann::json& block, const char* key)
    {
        return (block.contains(key) && block[key].is_string()) ? block[key].get<std::string>() : std::string();
    }

    class StreamedMessage
    {
    public:
        // Told the text written so far each time more of it streams in, for the
        // chat to show the answer as it is written.
        explicit StreamedMessage(std::function<void(const std::string&)> onText = nullptr)
            : onText(std::move(onText))
        {
        }

        void Take(const std::string& line)
        {
            if (line.rfind("data: ", 0) == 0)
            {
                nlohmann::json event = nlohmann::json::parse(line.substr(6), nullptr, false);
                if (!event.is_discarded() && event.is_object())
                {
                    Apply(event);
                }
                return;
            }
            if (line.rfind("event: ", 0) == 0 || line.empty() || line[0] == ':')
            {
                return;
            }
            otherLines += line + "\n";
        }

        // message_stop came, with no error before it.
        bool IsComplete() const
        {
            return isComplete && !hasError;
        }
        bool HasError() const
        {
            return hasError;
        }
        const nlohmann::json& Error() const
        {
            return error;
        }
        const nlohmann::json& Message() const
        {
            return message;
        }
        // The blocks that are not whole: started and never stopped, or a tool
        // call whose input stopped mid-way (max_tokens).
        const std::vector<size_t>& UnfinishedBlocks() const
        {
            return unfinishedBlocks;
        }
        const std::string& OtherLines() const
        {
            return otherLines;
        }
        // Delta types this reader does not know, for the log.
        const std::vector<std::string>& UnknownDeltas() const
        {
            return unknownDeltas;
        }

    private:
        void Apply(const nlohmann::json& event)
        {
            std::string type = event.value("type", "");
            if (type == "message_start")
            {
                message = event.value("message", nlohmann::json::object());
                message["content"] = nlohmann::json::array();
            }
            else if (type == "content_block_start")
            {
                size_t index = event.value("index", 0);
                nlohmann::json& content = message["content"];
                while (content.size() <= index)
                {
                    content.push_back(nlohmann::json::object());
                }
                content[index] = event.value("content_block", nlohmann::json::object());
                partialInputs[index].clear();
                startedBlocks.push_back(index);
            }
            else if (type == "content_block_delta")
            {
                size_t index = event.value("index", 0);
                nlohmann::json& content = message["content"];
                if (index >= content.size())
                {
                    return;
                }
                nlohmann::json& block = content[index];
                const nlohmann::json& delta = event.value("delta", nlohmann::json::object());
                std::string deltaType = delta.value("type", "");
                if (deltaType == "text_delta")
                {
                    block["text"] = StringField(block, "text") + StringField(delta, "text");
                    if (onText)
                    {
                        writtenText += StringField(delta, "text");
                        onText(writtenText);
                    }
                }
                else if (deltaType == "thinking_delta")
                {
                    block["thinking"] = StringField(block, "thinking") + StringField(delta, "thinking");
                }
                else if (deltaType == "signature_delta")
                {
                    block["signature"] = StringField(block, "signature") + StringField(delta, "signature");
                }
                else if (deltaType == "input_json_delta")
                {
                    partialInputs[index] += StringField(delta, "partial_json");
                }
                else if (deltaType == "compaction_delta")
                {
                    // The server's summary of the session so far, whole in one
                    // delta; kept and sent back like any block.
                    block["content"] = StringField(block, "content") + StringField(delta, "content");
                }
                else if (deltaType == "citations_delta")
                {
                    if (!block.contains("citations") || !block["citations"].is_array())
                    {
                        block["citations"] = nlohmann::json::array();
                    }
                    block["citations"].push_back(delta.value("citation", nlohmann::json::object()));
                }
                else if (std::find(unknownDeltas.begin(), unknownDeltas.end(), deltaType) == unknownDeltas.end())
                {
                    unknownDeltas.push_back(deltaType);
                }
            }
            else if (type == "content_block_stop")
            {
                size_t index = event.value("index", 0);
                nlohmann::json& content = message["content"];
                if (index < content.size() && content[index].value("type", "") == "tool_use")
                {
                    const std::string& text = partialInputs[index];
                    nlohmann::json input =
                        text.empty() ? nlohmann::json::object() : nlohmann::json::parse(text, nullptr, false);
                    content[index]["input"] = input.is_discarded() ? nlohmann::json::object() : input;
                    // Its input stopped mid-way (max_tokens): not whole.
                    if (input.is_discarded())
                    {
                        brokenBlocks.push_back(index);
                    }
                }
                startedBlocks.erase(std::remove(startedBlocks.begin(), startedBlocks.end(), index),
                                    startedBlocks.end());
            }
            else if (type == "message_delta")
            {
                const nlohmann::json& delta = event.value("delta", nlohmann::json::object());
                for (const auto& [key, value] : delta.items())
                {
                    message[key] = value;
                }
                if (event.contains("usage") && event["usage"].is_object())
                {
                    for (const auto& [key, value] : event["usage"].items())
                    {
                        message["usage"][key] = value;
                    }
                }
            }
            else if (type == "message_stop")
            {
                isComplete = true;
                unfinishedBlocks = startedBlocks;
                unfinishedBlocks.insert(unfinishedBlocks.end(), brokenBlocks.begin(), brokenBlocks.end());
            }
            else if (type == "error")
            {
                hasError = true;
                error = event.value("error", nlohmann::json::object());
            }
        }

        std::function<void(const std::string&)> onText;
        std::string writtenText;
        nlohmann::json message = nlohmann::json::object();
        std::map<size_t, std::string> partialInputs;
        std::vector<size_t> startedBlocks;
        std::vector<size_t> brokenBlocks;
        std::vector<size_t> unfinishedBlocks;
        std::vector<std::string> unknownDeltas;
        std::string otherLines;
        nlohmann::json error;
        bool isComplete = false;
        bool hasError = false;
    };

    // How many seconds retry-after asks for in a header dump, or -1.
    int RetryAfterSeconds(const std::string& headersPath)
    {
        std::ifstream headers(headersPath);
        std::string line;
        while (std::getline(headers, line))
        {
            std::string lower = line;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char character)
            {
                return static_cast<char>(std::tolower(character));
            });
            if (lower.rfind("retry-after:", 0) == 0)
            {
                try
                {
                    return std::stoi(line.substr(12));
                }
                catch (const std::exception&)
                {
                    return -1;
                }
            }
        }
        return -1;
    }

    // One request to the Messages API with the project's tools, streamed, and
    // its response put back together: the content blocks, why the model
    // stopped, and which blocks were cut off. A failure the API or the network
    // may get over — 408, 409, 429, 5xx, 529, an "overloaded" or "api_error"
    // event mid-stream, curl's own network errors, a stream that ends before
    // message_stop — is sent again (kRetryLimit), each try said in the log;
    // one it will not — a 400, 401, 403, 404 — is not. False, with what to tell
    // the developer, when there is no response after that.
    bool AskArchitect(const std::string& apiKey, const json& request, const std::function<void(const std::string&)>& log,
                      const std::function<void(const std::string&)>& onText,
                      const std::function<void(const std::string&)>& onRetry, const std::atomic<bool>& stop,
                      json& outResponse, std::vector<size_t>& outUnfinishedBlocks, std::string& outFailure)
    {
        // No shell is involved, and the body and the key go to curl in files
        // (CurlRequestFiles); stdout alone is read: it is the response body.
        std::string body = request.dump(-1, ' ', false, json::error_handler_t::replace);
        for (int attempt = 0; ; ++attempt)
        {
            CurlRequestFiles requestFiles(body, {"x-api-key: " + apiKey, std::string("anthropic-version: ") + kApiVersion,
                                                 std::string("anthropic-beta: ") + kArchitectBetas,
                                                 "content-type: application/json"});
            StreamedMessage streamed(onText);
            int httpStatus = 0;
            int curlExitCode = Process::RunStreaming(
                {{CurlProgram(), "-sS", "-N", "--max-time", "900", "-X", "POST", MessagesUrl(), "--config",
                  requestFiles.ConfigPath(), "--data-binary", requestFiles.BodyArgument(), "-D",
                  requestFiles.HeadersPath(), "-w", "\n" + kStatusMarker + "%{http_code}\n"},
                 "", false},
                [&](const std::string& line)
                {
                    if (line.rfind(kStatusMarker, 0) == 0)
                    {
                        httpStatus = std::atoi(line.c_str() + kStatusMarker.size());
                        return true;
                    }
                    streamed.Take(line);
                    // Stop: curl is ended, and the rest of the answer dropped.
                    return !stop.load();
                });
            if (stop.load())
            {
                outFailure = "Stopped.";
                return false;
            }

            if (httpStatus == 200 && streamed.IsComplete())
            {
                outResponse = streamed.Message();
                outUnfinishedBlocks = streamed.UnfinishedBlocks();
                for (const std::string& deltaType : streamed.UnknownDeltas())
                {
                    log("[AIService] A delta of type \"" + deltaType + "\" was not read.");
                }
                return true;
            }

            // What went wrong, and whether trying again can help.
            std::string problem;
            bool isRetryable = false;
            if (httpStatus == 200)
            {
                std::string errorType = streamed.Error().value("type", "");
                problem = streamed.HasError() ? errorType + ": " + streamed.Error().value("message", std::string())
                                              : "the stream ended before the message did";
                isRetryable = !streamed.HasError() || errorType == "overloaded_error" || errorType == "api_error" ||
                              errorType == "rate_limit_error";
            }
            else if (httpStatus == 0)
            {
                problem = "no answer (curl exit " + std::to_string(curlExitCode) + ")";
                isRetryable = true;
            }
            else
            {
                json answer = json::parse(streamed.OtherLines(), nullptr, false);
                std::string message = (!answer.is_discarded() && answer.contains("error"))
                                          ? answer["error"].value("message", std::string())
                                          : streamed.OtherLines().substr(0, 200);
                problem = "HTTP " + std::to_string(httpStatus) + ": " + message;
                isRetryable = httpStatus == 408 || httpStatus == 409 || httpStatus == 429 || httpStatus >= 500;
            }

            if (!isRetryable || attempt == kRetryLimit)
            {
                log("[AIService] The request failed" +
                    (attempt > 0 ? " after " + std::to_string(attempt) + " retries" : std::string()) + ": " + problem);
                outFailure = "[Error] The Anthropic API did not answer: " + problem;
                return false;
            }

            int waitSeconds = RetryAfterSeconds(requestFiles.HeadersPath());
            if (waitSeconds < 0)
            {
                waitSeconds = 1 << attempt;
            }
            waitSeconds = std::min(waitSeconds, 60);
            log("[AIService] Retrying in " + std::to_string(waitSeconds) + " s (" + problem + ").");
            onRetry("Retrying in " + std::to_string(waitSeconds) + " s (" + problem.substr(0, 60) + ")");
            // In tenths, so Stop does not wait out a retry.
            for (int tenth = 0; tenth < waitSeconds * 10 && !stop.load(); ++tenth)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (stop.load())
            {
                outFailure = "Stopped.";
                return false;
            }
        }
    }

    // A tool call as the chat's step line says it: what it did, in a few words.
    std::string StepText(const std::string& name, const json& input, bool isError, const std::string& output)
    {
        std::string path = input.is_object() ? input.value("path", std::string()) : std::string();
        std::string firstLine = output.substr(0, output.find('\n'));
        if (firstLine.size() > 90)
        {
            firstLine = firstLine.substr(0, 87) + "...";
        }
        if (name == "build")
        {
            return isError ? "Build failed: " + firstLine : "Built";
        }
        std::string said;
        if (name == "list_files")
        {
            said = "Listed the files";
        }
        else if (name == "read_file")
        {
            said = "Read " + path;
        }
        else if (name == "write_file")
        {
            said = "Wrote " + path;
        }
        else if (name == "edit_file")
        {
            said = "Edited " + path;
        }
        else if (name == "delete_file")
        {
            said = "Deleted " + path;
        }
        else if (name == "look")
        {
            std::string view = input.is_object() ? input.value("view", std::string("game")) : "game";
            said = view == "window" ? "Looked at the editor" : "Looked at the " + view + " view";
        }
        else if (name == "editor_commands")
        {
            said = "Read the editor's commands";
        }
        else if (name == "run_command")
        {
            said = "Ran " + (input.is_object() ? input.value("name", std::string("a command")) : std::string("a command"));
        }
        else if (name == "editor_click")
        {
            said = "Clicked the editor";
        }
        else if (name == "editor_keys")
        {
            said = "Pressed " + (input.is_object() && input.contains("keys") ? input["keys"].dump() : std::string("keys")) +
                   " in the editor";
        }
        else if (name == "editor_type")
        {
            said = "Typed into the editor";
        }
        else if (name == "play")
        {
            said = "Pressed Play";
        }
        else if (name == "step")
        {
            said = "Stepped " + std::to_string(input.is_object() ? input.value("count", 0) : 0) + " frames";
        }
        else if (name == "stop")
        {
            said = "Stopped the run";
        }
        else if (name == "objects")
        {
            said = "Read the objects";
        }
        else if (name == "object")
        {
            said = "Read " + (input.is_object() ? input.value("name", std::string()) : std::string());
        }
        else if (name == "read_log")
        {
            said = "Read the log";
        }
        else if (name == "press_keys")
        {
            said = "Pressed " + (input.is_object() && input.contains("keys") ? input["keys"].dump() : std::string("keys"));
        }
        else if (name == "click")
        {
            said = "Clicked the game view";
        }
        else
        {
            said = name;
        }
        return isError ? said + " (failed: " + firstLine + ")" : said;
    }

    // When the session is compacted: kCompactionTokens, or in a Debug build
    // GHOST_ARCHITECT_COMPACT_AT (at least the API's minimum, 50 000), so a
    // compaction can be brought on without a session of 150 000 tokens.
    int CompactionTokens()
    {
#ifdef GHOST_AGENT_SERVER
        if (const char* overridden = std::getenv("GHOST_ARCHITECT_COMPACT_AT"))
        {
            int tokens = std::atoi(overridden);
            if (tokens >= 50000)
            {
                return tokens;
            }
        }
#endif
        return kCompactionTokens;
    }

    // ", compacted N tokens" when the server summarized the session in this
    // request (usage.iterations names a compaction).
    std::string CompactionNote(const json& usage)
    {
        if (!usage.contains("iterations") || !usage["iterations"].is_array())
        {
            return "";
        }
        for (const json& iteration : usage["iterations"])
        {
            if (iteration.value("type", "") == "compaction")
            {
                return ", compacted " + std::to_string(iteration.value("input_tokens", 0)) + " tokens into " +
                       std::to_string(iteration.value("output_tokens", 0));
            }
        }
        return "";
    }

    // The session as the API saw it (architect-agent.md M3, D2 b): every
    // message of every turn, kept per project in .architect/transcript.jsonl,
    // one a line, the first a header naming what made it. A turn sends it whole
    // and only ever appends, so the cache holds from turn to turn and each
    // thinking block it sends back is in the conversation that produced it.
    // Hidden, so it is never exported or listed to the Architect.
    namespace Transcript
    {
        // FNV-1a, 64 bits: the same across runs and builds, which std::hash
        // need not be.
        std::string Fingerprint(const std::string& text)
        {
            uint64_t hash = 1469598103934665603ull;
            for (unsigned char character : text)
            {
                hash ^= character;
                hash *= 1099511628211ull;
            }
            char hex[17];
            std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
            return hex;
        }

        // What the session's messages were sent with. A session made with
        // another prompt, other tools or another model cannot be sent on: its
        // thinking blocks would be refused, and its cache is gone anyway.
        json Identity()
        {
            return json{{"type", "ghost-architect-transcript"},
                        {"version", 1},
                        {"model", kArchitectModel},
                        {"prompt", Fingerprint(kArchitectSystemPrompt)},
                        {"tools", Fingerprint(ProjectTools::Definitions().dump())}};
        }

        std::filesystem::path PathFor(const std::string& projectDirectory)
        {
            return std::filesystem::path(projectDirectory) / ".architect" / "transcript.jsonl";
        }

        // The session's messages, or false with why there is none to go on with.
        bool Load(const std::string& projectDirectory, json& outMessages, std::string& outWhyNew)
        {
            std::ifstream file(PathFor(projectDirectory), std::ios::binary);
            if (!file.is_open())
            {
                outWhyNew = "no session yet";
                return false;
            }
            std::string line;
            if (!std::getline(file, line))
            {
                outWhyNew = "an empty transcript";
                return false;
            }
            json header = json::parse(line, nullptr, false);
            json identity = Identity();
            if (header.is_discarded() || !header.is_object())
            {
                outWhyNew = "a transcript with no header";
                return false;
            }
            for (const char* key : {"type", "version", "model", "prompt", "tools"})
            {
                if (header.value(key, json()) != identity[key])
                {
                    outWhyNew = std::string("a session made with another ") + key;
                    return false;
                }
            }
            json messages = json::array();
            int lineNumber = 1;
            while (std::getline(file, line))
            {
                ++lineNumber;
                if (line.empty())
                {
                    continue;
                }
                json message = json::parse(line, nullptr, false);
                if (message.is_discarded() || !message.is_object() || !message.contains("role"))
                {
                    outWhyNew = "line " + std::to_string(lineNumber) + " of the transcript does not read";
                    return false;
                }
                messages.push_back(message);
            }
            outMessages = messages;
            return true;
        }

        void AppendLine(const std::string& projectDirectory, const json& line)
        {
            std::ofstream file(PathFor(projectDirectory), std::ios::binary | std::ios::app);
            file << line.dump(-1, ' ', false, json::error_handler_t::replace) << "\n";
        }

        // A new session: the old file kept beside it under its date, the header,
        // and the messages it opens with.
        void StartNew(const std::string& projectDirectory, const json& openingMessages)
        {
            std::error_code error;
            std::filesystem::path path = PathFor(projectDirectory);
            std::filesystem::create_directories(path.parent_path(), error);
            if (std::filesystem::exists(path, error))
            {
                std::time_t now = std::time(nullptr);
                char stamp[32];
                std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
                std::filesystem::rename(path, path.parent_path() / ("transcript-" + std::string(stamp) + ".jsonl"),
                                        error);
            }
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file << Identity().dump() << "\n";
            file.close();
            for (const json& message : openingMessages)
            {
                AppendLine(projectDirectory, message);
            }
        }
    }

    std::string ReadTextFile(const std::filesystem::path& path);

    // What a turn may change, kept aside before it runs (architect-agent.md
    // M6): scene.json and every file under src/, in
    // .architect/checkpoints/<when>/, beside a manifest of what was there.
    namespace Checkpoint
    {
        const size_t KeptCount = 5;

        std::filesystem::path Root(const std::string& projectDirectory)
        {
            return std::filesystem::path(projectDirectory) / ".architect" / "checkpoints";
        }

        // scene.json and src/**, relative, sorted: what a turn may write.
        std::vector<std::string> TurnFiles(const std::string& projectDirectory)
        {
            std::vector<std::string> files;
            std::error_code error;
            std::filesystem::path directory(projectDirectory);
            if (std::filesystem::is_regular_file(directory / "scene.json", error))
            {
                files.push_back("scene.json");
            }
            for (std::filesystem::recursive_directory_iterator iterator(directory / "src", error), end;
                 !error && iterator != end; iterator.increment(error))
            {
                std::string name = iterator->path().filename().string();
                if (!name.empty() && name[0] == '.')
                {
                    if (iterator->is_directory(error))
                    {
                        iterator.disable_recursion_pending();
                    }
                    continue;
                }
                if (iterator->is_regular_file(error))
                {
                    files.push_back(iterator->path().lexically_relative(directory).generic_string());
                }
            }
            std::sort(files.begin(), files.end());
            return files;
        }

        // The files a turn may write, names and contents: equal exactly when
        // nothing of them changed.
        std::string Fingerprint(const std::string& projectDirectory)
        {
            std::string all;
            for (const std::string& file : TurnFiles(projectDirectory))
            {
                all += file + '\0' + ReadTextFile(std::filesystem::path(projectDirectory) / file) + '\0';
            }
            return Transcript::Fingerprint(all);
        }

        size_t TranscriptLines(const std::string& projectDirectory)
        {
            std::ifstream file(Transcript::PathFor(projectDirectory), std::ios::binary);
            size_t lines = 0;
            for (std::string line; std::getline(file, line);)
            {
                ++lines;
            }
            return lines;
        }

        // Kept aside before the turn; its manifest is sealed once the turn has
        // written something, and the checkpoint discarded if it has not.
        std::filesystem::path Take(const std::string& projectDirectory, const std::string& prompt,
                                   size_t transcriptLines, bool wasTrusted)
        {
            std::time_t now = std::time(nullptr);
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
            std::error_code error;
            std::filesystem::path path = Root(projectDirectory) / stamp;
            for (int count = 2; std::filesystem::exists(path, error); ++count)
            {
                path = Root(projectDirectory) / (std::string(stamp) + "-" + std::to_string(count));
            }
            std::vector<std::string> files = TurnFiles(projectDirectory);
            for (const std::string& file : files)
            {
                std::filesystem::path target = path / "files" / file;
                std::filesystem::create_directories(target.parent_path(), error);
                std::filesystem::copy_file(std::filesystem::path(projectDirectory) / file, target,
                                           std::filesystem::copy_options::overwrite_existing, error);
            }
            std::filesystem::create_directories(path, error);
            json manifest = {{"files", files}, {"transcriptLines", transcriptLines}, {"trusted", wasTrusted},
                             {"prompt", prompt}, {"sealed", false}};
            std::ofstream(path / "manifest.json", std::ios::binary) << manifest.dump(1);
            return path;
        }

        json ReadManifest(const std::filesystem::path& path)
        {
            json manifest = json::parse(ReadTextFile(path / "manifest.json"), nullptr, false);
            return manifest.is_object() ? manifest : json();
        }

        // Sealed, by its manifest. A checkpoint still being taken (Take, on the
        // reply worker) has its files before its manifest, and one a turn left
        // cut short may have none: neither is sealed. value() on the null
        // ReadManifest answers for them would throw, and did, every frame
        // the chat drew while a turn began.
        bool IsSealed(const std::filesystem::path& path)
        {
            json manifest = ReadManifest(path);
            return manifest.is_object() && manifest.value("sealed", false);
        }

        // The turn wrote something: what it left is recorded, so an undo can
        // tell whether anything changed since; older checkpoints past
        // KeptCount go.
        void Seal(const std::string& projectDirectory, const std::filesystem::path& path)
        {
            json manifest = ReadManifest(path);
            manifest["sealed"] = true;
            manifest["after"] = Fingerprint(projectDirectory);
            std::ofstream(path / "manifest.json", std::ios::binary) << manifest.dump(1);

            std::vector<std::filesystem::path> sealed;
            std::error_code error;
            for (const auto& entry : std::filesystem::directory_iterator(Root(projectDirectory), error))
            {
                if (IsSealed(entry.path()))
                {
                    sealed.push_back(entry.path());
                }
            }
            std::sort(sealed.begin(), sealed.end());
            for (size_t index = 0; index + KeptCount < sealed.size(); ++index)
            {
                std::filesystem::remove_all(sealed[index], error);
            }
        }

        void Discard(const std::filesystem::path& path)
        {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }

        // The latest sealed checkpoint, or an empty path.
        std::filesystem::path Latest(const std::string& projectDirectory)
        {
            std::vector<std::filesystem::path> sealed;
            std::error_code error;
            for (const auto& entry : std::filesystem::directory_iterator(Root(projectDirectory), error))
            {
                if (IsSealed(entry.path()))
                {
                    sealed.push_back(entry.path());
                }
            }
            std::sort(sealed.begin(), sealed.end());
            return sealed.empty() ? std::filesystem::path() : sealed.back();
        }

        // The files put back as they were: what the turn added goes, what it
        // changed or deleted returns. The session cut back to before the turn.
        bool Restore(const std::string& projectDirectory, const std::filesystem::path& path)
        {
            json manifest = ReadManifest(path);
            if (!manifest.is_object())
            {
                return false;
            }
            std::vector<std::string> kept = manifest.value("files", std::vector<std::string>());
            std::error_code error;
            for (const std::string& file : TurnFiles(projectDirectory))
            {
                if (std::find(kept.begin(), kept.end(), file) == kept.end())
                {
                    std::filesystem::remove(std::filesystem::path(projectDirectory) / file, error);
                }
            }
            for (const std::string& file : kept)
            {
                std::filesystem::path target = std::filesystem::path(projectDirectory) / file;
                std::filesystem::create_directories(target.parent_path(), error);
                std::filesystem::copy_file(path / "files" / file, target,
                                           std::filesystem::copy_options::overwrite_existing, error);
                if (error)
                {
                    return false;
                }
            }

            // Cutting the end of the transcript leaves every earlier block valid.
            size_t keepLines = manifest.value("transcriptLines", static_cast<size_t>(0));
            std::ifstream in(Transcript::PathFor(projectDirectory), std::ios::binary);
            std::vector<std::string> lines;
            for (std::string line; std::getline(in, line) && lines.size() < keepLines;)
            {
                lines.push_back(line);
            }
            in.close();
            std::ofstream out(Transcript::PathFor(projectDirectory), std::ios::binary | std::ios::trunc);
            for (const std::string& line : lines)
            {
                out << line << "\n";
            }
            return true;
        }
    }

    // The log line for a request: who answered, what it cost, why it stopped.
    std::string UsageLine(int requestIndex, const json& response)
    {
        const json& usage = response.value("usage", json::object());
        return "[AIService] Request " + std::to_string(requestIndex + 1) + ": " +
               response.value("model", std::string("?")) + ", in " +
               std::to_string(usage.value("input_tokens", 0)) + " (cache read " +
               std::to_string(usage.value("cache_read_input_tokens", 0)) + ", written " +
               std::to_string(usage.value("cache_creation_input_tokens", 0)) + "), out " +
               std::to_string(usage.value("output_tokens", 0)) + ", stopped: " +
               response.value("stop_reason", std::string("?")) + CompactionNote(usage);
    }

    // The text blocks of a response, joined: what the developer is shown.
    std::string TextOf(const json& content)
    {
        std::string text;
        for (const json& block : content)
        {
            if (block.value("type", "") == "text")
            {
                if (!text.empty())
                {
                    text += "\n\n";
                }
                text += block.value("text", "");
            }
        }
        return text;
    }

    // What goes back to the model when it stopped with the project not
    // building or its scene unsound.
    std::string RepairRequest(const std::string& problems)
    {
        return "The project is not finished: the editor built it and checked scene.json, and this is what is "
               "wrong:\n```\n" + problems + "```\nFix it with the tools, call build until it succeeds, and then "
               "answer the developer in one or two sentences.";
    }

    // The first line that says "error", for a log line and for the chat.
    std::string FirstError(const std::string& problems)
    {
        std::istringstream lines(problems);
        std::string line;
        while (std::getline(lines, line))
        {
            if (line.find("error") != std::string::npos)
            {
                return line;
            }
        }
        return problems.substr(0, problems.find('\n'));
    }

    std::string ReadTextFile(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open())
        {
            return "";
        }
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }
}

void AIService::Bind() {
    // /exec is a prompt for the AI, which is the one thing the runtime's agent
    // server cannot answer by itself. It calls this on the main thread, from the
    // events it drained for the frame.
    Contexts::Get<AgentServer>()->SetPromptHandler([this](const std::string& prompt)
    {
        ExecuteAIPrompt(prompt);
    });

    LogService::Log("[AIService] Binding AI Services...");
}

void AIService::Update() {
}

void AIService::Shutdown() {
    // Join the in-flight AI reply worker before anything is torn down. This runs
    // during AppContext reverse-order shutdown (AIService first, ProjectService
    // still alive) and before delete _APP/_GAME, so no worker can outlive the
    // ProjectService it dereferences. Blocks briefly on an in-flight
    // curl at quit, which is acceptable.
    if (replyThread.joinable())
    {
        replyThread.join();
    }
}

void AIService::ProcessRequests()
{
    ServeEditorCalls();

    // What the reply worker finished: its log lines, and the projects whose
    // files a turn changed. This runs on the main thread (EditorUI::Render) in
    // the editor phase. The turn wrote the project's files itself — its code
    // and its scene.json — so the project is built again, and the game is
    // reloaded from those files when the build lands
    // (EditorUIProjectScene::CollectProjectBuild).
    std::vector<std::string> projects;
    std::vector<std::string> logLines;
    {
        std::lock_guard<std::mutex> lock(pendingMutex);
        projects.swap(pendingBuilds);
        logLines.swap(pendingLogLines);
    }

    // What the worker had to say, said from here: the log is not safe to write
    // from two threads at once.
    for (const std::string& line : logLines)
    {
        LogService::Log(line);
    }

    // Asked only when a turn finished: IsBuiltByEditor asks the disk, and
    // this runs every frame (editor-performance.md M4 (4), C6).
    if (projects.empty())
    {
        return;
    }
    ProjectBuilder::Project active = ProjectBuilder::ActiveProject();
    bool isBuildable = ProjectBuilder::IsBuiltByEditor(active) || !active.buildCommand.empty();
    for (const std::string& projectDirectory : projects)
    {
        // A turn for a project since left is built when it is opened again.
        if (projectDirectory == active.directory && isBuildable)
        {
            Contexts::Get<ProjectBuilder>()->Request(active);
            break;
        }
    }
}

void AIService::QueueLog(const std::string& line)
{
    std::lock_guard<std::mutex> lock(pendingMutex);
    pendingLogLines.push_back(line);
}

bool AIService::ValidateApiKey(const std::string& key, std::string& outErrorMessage) {
    if (key.empty()) {
        outErrorMessage = "API Key cannot be empty.";
        return false;
    }

    // The key goes to curl in a config file (CurlRequestFiles), never through
    // a shell or an argument. GET /v1/models returns an error object when the
    // key is invalid. stdout alone: it is the response body, and it is parsed.
    CurlRequestFiles requestFiles("", {"x-api-key: " + key, std::string("anthropic-version: ") + kApiVersion});
    std::string result;
    int curlExitCode = 0;
    bool curlSucceeded = Process::RunCapture(
        {{CurlProgram(), "-s", "-X", "GET", "https://api.anthropic.com/v1/models",
          "--config", requestFiles.ConfigPath()},
         "", false},
        result, curlExitCode);
    if (!curlSucceeded) {
        outErrorMessage = "Local agent process failure.";
        return false;
    }

    if (result.find("\"error\"") != std::string::npos) {
        outErrorMessage = "Invalid API Key. Please check and try again.";
        return false;
    } else if (result.empty()) {
        outErrorMessage = "Network error. Please try again.";
        return false;
    }
    
    return true;
}

void AIService::ExecuteAIPrompt(const std::string& text)
{
    // Atomically claim the single "generating" slot: only one prompt may be in
    // flight at a time. A plain check-then-set lets two callers both observe
    // false and proceed; compare_exchange makes claiming the slot one atomic
    // step, so exactly one caller wins.
    bool expected = false;
    if (!isAIGenerating.compare_exchange_strong(expected, true))
    {
        return;
    }

    ProjectService* projectSvc = Contexts::Get<ProjectService>();

    // /apikey first, before anything of what was typed is kept: the key goes
    // to its file and nowhere else — not the chat, not project_log.txt, which
    // is what it used to be pushed into and saved before this was asked.
    if (text.rfind("/apikey ", 0) == 0 || text.rfind("/api_key ", 0) == 0)
    {
        std::string key = text.substr(text.find(' ') + 1);
        key.erase(0, key.find_first_not_of(" \n\r\t"));
        key.erase(key.find_last_not_of(" \n\r\t") + 1);
        // Whole, since another editor sharing this data folder may be
        // reading it (editor-tabs.md M1).
        std::string keyError;
        bool isSaved = SaveFiles::WriteAtomically(Constants::AnthropicApiKeyFile(), key, 0, keyError);
        {
            std::lock_guard<std::mutex> lock(projectSvc->projectMutex);
            projectSvc->chatHistory.push_back(
                {"AI", isSaved ? "API key saved." : "[Error] Failed to save the API key file."});
            projectSvc->SaveCurrentProject();
        }
        LogService::Log(isSaved ? "[AIService] API key saved." : "[AIService] The API key file could not be written.");
        isAIGenerating = false;
        return;
    }

    std::vector<ProjectService::ChatMessage> capturedHistory;
    {
        std::lock_guard<std::mutex> lock(projectSvc->projectMutex);
        projectSvc->chatHistory.push_back({"User", text});
        projectSvc->SaveCurrentProject();
        // Snapshot the whole conversation (ending with the message just pushed)
        // so the request carries multi-turn context, not just the latest prompt.
        capturedHistory = projectSvc->chatHistory;
    }

    // What the project actually contains, for the same reason the scene is
    // captured: the model invents filenames when nothing tells it which exist,
    // and a mesh nobody added draws a cube. Read on the main thread; the worker
    // only sees its own copy.
    AssetService* assetService = Contexts::Get<AssetService>();
    std::vector<std::string> capturedMeshAssets = assetService->MeshNames();
    // A rigged mesh's clips and joints by name beside it, which an Animator
    // and a behaviour name (skeletal-animation.md M3): read from the mesh as
    // the renderer loads it, and kept loaded for it.
    for (std::string& meshAsset : capturedMeshAssets)
    {
        std::shared_ptr<const MeshRig> rig = assetService->RigForName(meshAsset);
        if (rig == nullptr)
        {
            continue;
        }
        std::string clips;
        for (const RigClip& clip : rig->clips)
        {
            char seconds[32];
            std::snprintf(seconds, sizeof(seconds), "%.2f", clip.seconds);
            clips += (clips.empty() ? "\"" : ", \"") + clip.name + "\" (" + seconds + " s)";
        }
        std::string joints;
        for (const RigNode& node : rig->nodes)
        {
            joints += (joints.empty() ? "" : ", ") + node.name;
        }
        meshAsset += " — rigged: clips " + (clips.empty() ? std::string("(none)") : clips) + "; joints " + joints;
    }
    std::vector<std::string> capturedTextureAssets = assetService->TextureNames();
    std::vector<std::string> capturedFontAssets = assetService->FontNames();

    // Which project the turn works in: its files are what the tools read and
    // write, its chat is what the reply goes into, and its code is trusted
    // for it (every-project-native.md D8), whichever is open by the time the
    // turn ends. Asked outside the lock above, which it takes itself.
    ProjectBuilder::Project capturedProject = ProjectBuilder::ActiveProject();

    LogService::Log("[ApplicationContextController] Sending Architect prompt asynchronously...");

    // A new turn: its own steps, and no Stop left over from the last one.
    stopRequested.store(false);
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        progress = TurnProgress();
    }

    // Assign the worker to a joinable member rather than detaching it. A prior
    // request has necessarily finished by now (the isAIGenerating
    // compare_exchange above serializes requests), so any joinable thread here
    // is a completed one — join it to reclaim it before reassigning.
    if (replyThread.joinable())
    {
        replyThread.join();
    }
    replyThread = std::thread([this, capturedProject, capturedMeshAssets, capturedTextureAssets, capturedFontAssets,
                               history = std::move(capturedHistory)]() {
        const std::string& capturedProjectDirectory = capturedProject.directory;

        // Build the multi-turn messages array from the captured conversation.
        json messages = json::array();
        for (const auto& message : history) {
            // Never replay the /apikey command (it carries the raw key) or its
            // local confirmation back to the API.
            if (message.sender == "User" &&
                (message.text.rfind("/apikey ", 0) == 0 || message.text.rfind("/api_key ", 0) == 0)) {
                continue;
            }
            if (message.sender == "AI" &&
                (message.text == "API Key saved locally. You're ready to go!" || message.text == "API key saved." ||
                 message.text == "[Error] Failed to save the API key file.")) {
                continue;
            }

            std::string role = (message.sender == "AI") ? "assistant" : "user";
            // The Anthropic API requires the first message to be from the user,
            // so drop any leading assistant turns.
            if (messages.empty() && role != "user") {
                continue;
            }
            messages.push_back(json::object({ {"role", role}, {"content", message.text} }));
        }

        // The project as it is on disk: its files, and its scene in full,
        // exactly as the file reads — edit_file has to match its text, and
        // building on memory of the conversation is how a later turn loses
        // what an earlier one made. It goes into this turn's own message, not
        // the system prompt: the system prompt and the tools are then the same
        // bytes every turn, and the cache holds them (architect-agent.md M1).
        ProjectTools tools(capturedProject, false);
        std::string projectState = "THE PROJECT AS IT STANDS (read from disk as this message was sent):";
        projectState += "\n\nPROJECT FILES:\n" + tools.ListFiles();
        std::string sceneText = ReadTextFile(std::filesystem::path(capturedProjectDirectory) / "scene.json");
        if (!sceneText.empty())
        {
            projectState += "\nCURRENT SCENE (scene.json exactly as it is on disk — the ground truth, including "
                            "every earlier turn and every edit the developer made by hand):\n```json\n";
            projectState += sceneText;
            projectState += "\n```";
        }

        // The mesh files this project brought with it. Without this the model has
        // only the two primitives to reason with and invents the rest, and an
        // invented filename is a cube with a log line rather than a tree.
        if (!capturedMeshAssets.empty() || !capturedTextureAssets.empty() || !capturedFontAssets.empty())
        {
            projectState += "\n\nPROJECT ASSETS — the files this project contains. NEVER invent a filename: a name the project does not have is ignored and draws a plain cube with no texture.";

            projectState += "\nMeshes (valid \"mesh\" values, alongside the built-in \"cube.obj\" and \"sphere.obj\"):";
            if (capturedMeshAssets.empty())
            {
                projectState += " (none — only the two built-in primitives)";
            }

            for (const std::string& meshAsset : capturedMeshAssets)
            {
                projectState += "\n- " + meshAsset;
            }

            projectState += "\nTextures (valid \"texture\" values, and SpriteRenderer \"sprite\" pictures):";
            if (capturedTextureAssets.empty())
            {
                projectState += " (none — leave \"texture\" out)";
            }

            for (const std::string& textureAsset : capturedTextureAssets)
            {
                projectState += "\n- " + textureAsset;
            }

            projectState += "\nFonts (valid TextRenderer \"font\" values):";
            if (capturedFontAssets.empty())
            {
                projectState += " (none — leave \"font\" out)";
            }

            for (const std::string& fontAsset : capturedFontAssets)
            {
                projectState += "\n- " + fontAsset;
            }
        }
        else
        {
            projectState += "\n\nPROJECT ASSETS: (none — this project contains no files of its own, so use only the built-in primitives \"cube.obj\" and \"sphere.obj\" and leave \"texture\" out. If the developer asks for something you have no mesh for, build it out of primitives and say so.)";
        }

        // The session (M3): the transcript of every earlier turn, sent whole
        // and only appended to. With none to go on with — the first turn, or
        // an editor whose prompt, tools or model differ from the session's —
        // a new one opens with the chat so far as plain text, as every turn
        // did before there was a transcript.
        std::string typed;
        if (!messages.empty() && messages.back().value("role", "") == "user")
        {
            typed = messages.back()["content"].get<std::string>();
            messages.erase(messages.size() - 1);
        }
        json session;
        std::string whyNew;
        if (Transcript::Load(capturedProjectDirectory, session, whyNew))
        {
            messages = session;
            QueueLog("[AIService] The session goes on: " + std::to_string(messages.size()) + " message(s).");
        }
        else
        {
            Transcript::StartNew(capturedProjectDirectory, messages);
            QueueLog("[AIService] A new session (" + whyNew + "), opened with " + std::to_string(messages.size()) +
                     " chat message(s).");
        }

        // How long the session was before this turn: an undo cuts it back here.
        size_t transcriptLinesBefore = Checkpoint::TranscriptLines(capturedProjectDirectory);

        // Every message the turn adds goes into the transcript as it is added,
        // so a turn cut short leaves the session as far as it got.
        auto addMessage = [&messages, &capturedProjectDirectory](const json& message)
        {
            messages.push_back(message);
            Transcript::AppendLine(capturedProjectDirectory, message);
        };

        // This turn's message: the project, then what the developer typed.
        addMessage(json{{"role", "user"},
                        {"content", json::array({json{{"type", "text"}, {"text", projectState}},
                                                 json{{"type", "text"}, {"text", typed}}})}});

        std::string responseChatText = "";
        std::string apiKey = "";
        if (const char* envApiKey = std::getenv("ANTHROPIC_API_KEY")) {
            apiKey = envApiKey;
        } else {
            std::ifstream keyFile(std::filesystem::path(Constants::AnthropicApiKeyFile()), std::ios::in);
            if (keyFile.is_open()) {
                std::getline(keyFile, apiKey);
                if (!apiKey.empty()) {
                    apiKey.erase(apiKey.find_last_not_of(" \n\r\t") + 1);
                }
            }
        }

        // The code as it stood when the turn began: what decides whether the
        // turn may build, and whether what it leaves is trusted (D8). The
        // model's edits to trusted code are the developer's own session.
        bool codeWasTrusted = ProjectService::IsCodeTrusted(capturedProjectDirectory,
                                                            {ProjectBuilder::SourceTreeHash(capturedProject)});
        tools = ProjectTools(capturedProject, codeWasTrusted);
        // What the turn may change, kept aside before it changes anything (M6).
        std::filesystem::path checkpoint =
            Checkpoint::Take(capturedProjectDirectory, typed, transcriptLinesBefore, codeWasTrusted);
        bool isEndedByApi = false;
        // The editor, for the tools that look at it and drive it (M4), and the
        // log line the turn began at, which read_log reads from.
        tools.SetEditor([this, capturedProjectDirectory](const std::string& kind, const std::string& name,
                                                         const json& args)
                        { return CallEditor(capturedProjectDirectory, kind, name, args); },
                        LogService::LastLineNumber());

        if (apiKey.empty())
        {
            responseChatText = "[Error] API Key not found. Please set ANTHROPIC_API_KEY or type '/apikey YOUR_KEY' in this chat to save it locally.";
            std::cerr << responseChatText << std::endl;
        }
        else
        {
            // The tool loop: a request, the tools it calls, their results back,
            // until the model stops calling tools. Then the editor builds and
            // checks the project itself, and what is still wrong goes back as
            // a repair turn, at most kRepairTurnLimit times.
            int repairTurns = 0;
            std::string lastText;
            bool isStopped = false;
            for (int requestIndex = 0; ; ++requestIndex)
            {
                if (stopRequested.load())
                {
                    isStopped = true;
                    break;
                }
                if (requestIndex == kRequestLimit)
                {
                    QueueLog("[AIService] The turn stopped after " + std::to_string(kRequestLimit) + " requests.");
                    responseChatText = lastText.empty() ? std::string("I ran out of steps before finishing.")
                                                        : lastText;
                    break;
                }

                json request;
                request["model"] = kArchitectModel;
                request["max_tokens"] = kArchitectMaxTokens;
                request["stream"] = true;
                request["thinking"] = json{{"type", "adaptive"}, {"display", "updates"}};
                request["output_config"] = json{{"effort", kArchitectEffort}};
                request["fallbacks"] = "default";
                // The same bytes every turn, cached on their own; and the turn
                // so far, cached again at its end by the top-level marker, since
                // every tool call sends all of it again.
                request["system"] = json::array({json{{"type", "text"},
                                                      {"text", kArchitectSystemPrompt},
                                                      {"cache_control", json{{"type", "ephemeral"}}}}});
                request["tools"] = ProjectTools::Definitions();
                request["messages"] = messages;
                request["cache_control"] = json{{"type", "ephemeral"}};
                request["context_management"] =
                    json{{"edits", json::array({json{{"type", "compact_20260112"},
                                                      {"trigger", json{{"type", "input_tokens"},
                                                                       {"value", CompactionTokens()}}}}})}};

                json response;
                std::vector<size_t> unfinishedBlocks;
                std::string failure;
                SetLiveAnswer("");
                if (!AskArchitect(
                        apiKey, request, [this](const std::string& line) { QueueLog(line); },
                        [this](const std::string& written) { SetLiveAnswer(written); },
                        [this](const std::string& retry) { AddStep(retry); }, stopRequested, response,
                        unfinishedBlocks, failure))
                {
                    if (stopRequested.load())
                    {
                        isStopped = true;
                        break;
                    }
                    responseChatText = lastText.empty() ? failure : lastText + "\n\n" + failure;
                    isEndedByApi = true;
                    break;
                }
                QueueLog(UsageLine(requestIndex, response));
                {
                    std::lock_guard<std::mutex> lock(progressMutex);
                    ++progress.requests;
                }

                std::string stopReason = response.value("stop_reason", std::string());
                const json& content = response["content"];
                std::string text = TextOf(content);
                if (!text.empty())
                {
                    lastText = text;
                }

                // A classifier declined it and no fallback took it: what it
                // said, and why it stopped. Checked before the content is
                // used, as the API asks; nothing of it goes back.
                if (stopReason == "refusal")
                {
                    std::string category = response.value("stop_details", json::object()).value("category", "");
                    QueueLog("[AIService] The request was declined" +
                             (category.empty() ? std::string(".") : " (" + category + ")."));
                    responseChatText = (lastText.empty() ? std::string() : lastText + "\n\n") +
                                       "The request was declined" +
                                       (category.empty() ? std::string(".") : " (" + category + ").");
                    isEndedByApi = true;
                    break;
                }

                addMessage(json::object({{"role", "assistant"}, {"content", content}}));

                // The notes it wrote between its tool calls (display "updates"):
                // each a step of its own, ahead of the calls it explains.
                for (const json& block : content)
                {
                    std::string note = block.value("type", "") == "thinking" ? block.value("thinking", std::string())
                                                                           : std::string();
                    if (!note.empty())
                    {
                        AddStep(note);
                    }
                }

                // A turn the server paused (a long server-side step): sent back
                // as it is, and it carries on.
                if (stopReason == "pause_turn")
                {
                    continue;
                }

                // Every tool the response called, and all of their results in
                // one message, as the API asks. A call cut off by max_tokens
                // has an input that is not whole: it is not run, and says so.
                json results = json::array();
                for (size_t blockIndex = 0; blockIndex < content.size(); ++blockIndex)
                {
                    const json& block = content[blockIndex];
                    if (block.value("type", "") != "tool_use")
                    {
                        continue;
                    }
                    std::string name = block.value("name", "");
                    json input = block.contains("input") ? block["input"] : json::object();
                    bool isError = false;
                    std::string output;
                    json resultContent;
                    bool isCutOff = std::find(unfinishedBlocks.begin(), unfinishedBlocks.end(), blockIndex) !=
                                    unfinishedBlocks.end();
                    if (stopRequested.load())
                    {
                        // Stopped between calls: the rest are answered, not run,
                        // so the history stays whole for the next turn.
                        isStopped = true;
                        isError = true;
                        output = "Stopped by the user before this ran.";
                    }
                    else if (isCutOff)
                    {
                        isError = true;
                        output = "This call was cut off at the response's length limit before its input was whole, "
                                 "so it was not run. Do the same in smaller pieces: a shorter write_file, or "
                                 "several edit_file calls.";
                    }
                    else
                    {
                        resultContent = tools.RunForContent(name, input, isError);
                        output = resultContent.is_string() ? resultContent.get<std::string>()
                                                           : std::string("(a picture)");
                    }
                    if (!isStopped)
                    {
                        AddStep(StepText(name, input, isError, output));
                    }
                    std::string target = input.is_object() ? input.value("path", std::string()) : std::string();
                    QueueLog("[AIService] Tool " + name + (target.empty() ? "" : " " + target) +
                             (isError ? ": " + output.substr(0, output.find('\n')) : std::string()));

                    json result;
                    result["type"] = "tool_result";
                    result["tool_use_id"] = block.value("id", "");
                    result["content"] = resultContent.is_null() ? json(output) : resultContent;
                    if (isError)
                    {
                        result["is_error"] = true;
                    }
                    results.push_back(result);
                }

                if (!results.empty())
                {
                    addMessage(json::object({{"role", "user"}, {"content", results}}));
                    if (isStopped)
                    {
                        break;
                    }
                    continue;
                }

                // Cut off in the middle of what it was saying: said so.
                if (stopReason == "max_tokens" || stopReason == "model_context_window_exceeded")
                {
                    QueueLog("[AIService] The answer was cut off (" + stopReason + ").");
                    lastText += lastText.empty() ? "My answer was cut off." : " (cut off)";
                }

                // It stopped. Nothing written is nothing to check: an answer
                // to a question is only an answer.
                responseChatText = lastText;
                if (!tools.ChangedFiles())
                {
                    break;
                }

                bool lacksToolchain = false;
                AddStep("Checking the build");
                std::string problems = tools.Check(lacksToolchain);
                if (problems.empty())
                {
                    QueueLog("[AIService] The project builds" +
                             (repairTurns > 0 ? " after " + std::to_string(repairTurns) + " repair turn(s)." :
                                                std::string(".")));
                    break;
                }
                if (lacksToolchain)
                {
                    if (!hasToldNoCompiler.exchange(true))
                    {
                        // The check's own sentence: what is missing and what to
                        // install, in the platform's words (DeveloperTools::Find).
                        std::string compilerLine = problems.substr(0, problems.find('\n'));
                        std::istringstream problemLines(problems);
                        for (std::string line; std::getline(problemLines, line);)
                        {
                            if (line.find("needs a compiler") != std::string::npos)
                            {
                                compilerLine = line;
                                break;
                            }
                        }
                        responseChatText += "\n\n" + compilerLine;
                    }
                    break;
                }
                if (repairTurns == kRepairTurnLimit)
                {
                    QueueLog("[AIService] The project still does not build after " +
                             std::to_string(kRepairTurnLimit) + " repair turns: " + FirstError(problems));
                    responseChatText += "\n\nThe project doesn't build yet: " + FirstError(problems);
                    break;
                }

                ++repairTurns;
                AddStep("The build has problems: " + FirstError(problems).substr(0, 80));
                QueueLog("[AIService] The project does not build (" + FirstError(problems) + "); repair turn " +
                         std::to_string(repairTurns) + " of " + std::to_string(kRepairTurnLimit) + ".");
                addMessage(json::object({{"role", "user"}, {"content", RepairRequest(problems)}}));
            }
        }

        // A run the Architect started and left going is stopped, so the editor
        // is not left playing behind the developer's back; Stop puts the world
        // back as it always does.
        if (tools.HasPlayed())
        {
            CallEditor(capturedProjectDirectory, "command", "stop", json::object(), true);
        }
        // And the game's input is the developer's again (M5).
        CallEditor(capturedProjectDirectory, "end-drive", "", json::object(), true);

        // Stopped: what it said so far, and how far it got. What it wrote is
        // kept and built below, as any turn's is.
        if (stopRequested.load())
        {
            int stepCount = 0;
            {
                std::lock_guard<std::mutex> lock(progressMutex);
                stepCount = static_cast<int>(progress.steps.size());
            }
            QueueLog("[AIService] The turn was stopped after " + std::to_string(stepCount) + " step(s).");
            std::string said = ReadTurnProgress().answer;
            responseChatText = (said.empty() ? std::string() : said + "\n\n") + "Stopped after " +
                               std::to_string(stepCount) + (stepCount == 1 ? " step." : " steps.");
        }

        // What the turn left, made the project's: code that was trusted when
        // the turn began is trusted as it now is.
        if (tools.ChangedFiles())
        {
            if (codeWasTrusted)
            {
                ProjectService::TrustCode(capturedProjectDirectory, {ProjectBuilder::SourceTreeHash(capturedProject)});
            }
        }
        // The checkpoint (M6): a turn the API ended is taken back at once
        // (D5 b), its files and its part of the session; one that wrote
        // something can be undone later; one that wrote nothing keeps nothing.
        if (isEndedByApi && tools.ChangedFiles() && Checkpoint::Restore(capturedProjectDirectory, checkpoint))
        {
            if (codeWasTrusted)
            {
                ProjectService::TrustCode(capturedProjectDirectory, {ProjectBuilder::SourceTreeHash(capturedProject)});
            }
            Checkpoint::Discard(checkpoint);
            QueueLog("[AIService] The API ended the turn; its changes were taken back.");
            responseChatText += "\n\nNothing of this turn was kept: the project is as it was before it.";
        }
        else if (isEndedByApi)
        {
            // Nothing written, but its part of the session goes all the same.
            Checkpoint::Restore(capturedProjectDirectory, checkpoint);
            Checkpoint::Discard(checkpoint);
        }
        else if (tools.ChangedFiles())
        {
            Checkpoint::Seal(capturedProjectDirectory, checkpoint);
        }
        else
        {
            Checkpoint::Discard(checkpoint);
        }

        {
          ProjectService* threadProjectSvc = Contexts::Get<ProjectService>();
          std::lock_guard<std::mutex> lock(threadProjectSvc->projectMutex);

          bool appliesToActiveProject = (threadProjectSvc->activeProjectDirectory == capturedProjectDirectory);

          // The reply goes into the chat of the project the turn was in. Its
          // files are already on disk: the editor keeps no copy of them.
          if (appliesToActiveProject) {
              threadProjectSvc->chatHistory.push_back({"AI", responseChatText});
              threadProjectSvc->SaveCurrentProject();
          } else {
              for (auto& oldProject : threadProjectSvc->savedProjects) {
                  if (oldProject.directory == capturedProjectDirectory) {
                      oldProject.history.push_back({"AI", responseChatText});
                      LocalDataService::SaveProjectToDisk(oldProject);
                      break;
                  }
              }
          }

          // Built and reloaded on the main thread, for the project the turn
          // was in; one since left is built when it is opened again. Taking
          // pendingMutex inside projectMutex is safe — no path acquires them
          // in the reverse order.
          if (tools.ChangedFiles() && appliesToActiveProject) {
              std::lock_guard<std::mutex> pendingLock(pendingMutex);
              pendingBuilds.push_back(capturedProjectDirectory);
          }

          isAIGenerating = false;
        }
    });
}

AIService::TurnProgress AIService::ReadTurnProgress() const
{
    std::lock_guard<std::mutex> lock(progressMutex);
    TurnProgress copy = progress;
    copy.isStopping = stopRequested.load() && isAIGenerating.load();
    return copy;
}

bool AIService::RequestStop()
{
    if (!isAIGenerating.load())
    {
        return false;
    }
    stopRequested.store(true);
    LogService::Log("[AIService] Stop asked for.");
    return true;
}

void AIService::AddStep(const std::string& step)
{
    std::lock_guard<std::mutex> lock(progressMutex);
    progress.steps.push_back(step);
}

void AIService::SetLiveAnswer(const std::string& answer)
{
    std::lock_guard<std::mutex> lock(progressMutex);
    progress.answer = answer;
}

namespace
{
    // What a refused Architect call says of whoever holds the lock.
    std::string DescribeHolder(const std::string& holder)
    {
        if (holder == AgentServer::UserHolder)
        {
            return "The user took the editor over with a double Escape and is using it";
        }
        return "Another agent, " + holder + ", is driving the editor";
    }

    std::string Base64(const std::vector<unsigned char>& bytes)
    {
        static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string text;
        text.reserve(((bytes.size() + 2) / 3) * 4);
        for (size_t index = 0; index < bytes.size(); index += 3)
        {
            unsigned int group = static_cast<unsigned int>(bytes[index]) << 16;
            if (index + 1 < bytes.size())
            {
                group |= static_cast<unsigned int>(bytes[index + 1]) << 8;
            }
            if (index + 2 < bytes.size())
            {
                group |= static_cast<unsigned int>(bytes[index + 2]);
            }
            text += alphabet[(group >> 18) & 63];
            text += alphabet[(group >> 12) & 63];
            text += (index + 1 < bytes.size()) ? alphabet[(group >> 6) & 63] : '=';
            text += (index + 2 < bytes.size()) ? alphabet[group & 63] : '=';
        }
        return text;
    }

    // The widest the Architect's look is: about 1 300 input tokens a picture,
    // and as much as it needs to read a scene.
    const int kLookWidth = 1280;
}

struct AIService::EditorCall
{
    std::string projectDirectory;
    std::string kind;
    std::string name;
    json args;

    std::mutex mutex;
    std::condition_variable answered;
    bool isDone = false;
    json result;

    // The main thread's progress on it.
    bool isStarted = false;
    std::shared_ptr<CommandReply> reply;
    int framesToWait = 0;
    bool hasSwitchedView = false;
    GameView previousView = GameView::Scene;

    // An "input" call: the next of its events, and what the one it is on is
    // waiting for — frames still to pass, or the steps it asked for.
    size_t eventIndex = 0;
    int waitingFrames = -1;
    bool areStepsStarted = false;
    double gameSecondsAtStart = 0.0;
};

json AIService::CallEditor(const std::string& projectDirectory, const std::string& kind, const std::string& name,
                           const json& args, bool waitsThroughStop)
{
    auto call = std::make_shared<EditorCall>();
    call->projectDirectory = projectDirectory;
    call->kind = kind;
    call->name = name;
    call->args = args;
    {
        std::lock_guard<std::mutex> lock(editorCallsMutex);
        editorCalls.push_back(call);
    }

    // Ten minutes is the longest build the editor waits on, too.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    std::unique_lock<std::mutex> lock(call->mutex);
    while (!call->isDone)
    {
        if (stopRequested.load() && !waitsThroughStop)
        {
            return json{{"ok", false}, {"message", "Stopped."}};
        }
        if (std::chrono::steady_clock::now() > deadline)
        {
            return json{{"ok", false}, {"message", "The editor did not answer in ten minutes."}};
        }
        call->answered.wait_for(lock, std::chrono::milliseconds(100));
    }
    return call->result;
}

void AIService::ServeEditorCalls()
{
    std::vector<std::shared_ptr<EditorCall>> calls;
    {
        std::lock_guard<std::mutex> lock(editorCallsMutex);
        calls = editorCalls;
    }
    if (calls.empty())
    {
        return;
    }

    GameHost* gameHost = Contexts::Get<GameHost>();
    std::string openProject = ProjectBuilder::ActiveProject().directory;
    std::vector<std::shared_ptr<EditorCall>> finished;
    auto finish = [&finished](const std::shared_ptr<EditorCall>& call, const json& result)
    {
        {
            std::lock_guard<std::mutex> lock(call->mutex);
            call->result = result;
            call->isDone = true;
        }
        call->answered.notify_all();
        finished.push_back(call);
    };

    for (const std::shared_ptr<EditorCall>& call : calls)
    {
        // Whatever is open now: the keys it holds are let go regardless.
        if (call->kind == "end-drive")
        {
            EndGameDrive();
            // The editor is the developer's again too (input-layers.md M2).
            Contexts::Get<AgentServer>()->ReleaseLock(AgentServer::ArchitectDriver);
            finish(call, json{{"ok", true}});
            continue;
        }

        // A turn works on the project it began in; the editor may have moved on.
        if (call->projectDirectory != openProject || gameHost->ActiveGame() == nullptr)
        {
            finish(call, json{{"ok", false}, {"message", "The project this turn began in is not the one open now."}});
            continue;
        }

        if (call->kind == "commands")
        {
            finish(call, json{{"ok", true}, {"commands", Contexts::Get<CommandRegistry>()->Describe()}});
            continue;
        }

        // "editor-command" is run_command's: a command the Architect chose,
        // which, like any agent's, changes nothing while another agent holds
        // the lock.
        if (call->kind == "command" || call->kind == "editor-command")
        {
            if (!call->isStarted && call->kind == "editor-command")
            {
                std::string holder = Contexts::Get<AgentServer>()->LockHolder();
                const CommandSpec* spec = Contexts::Get<CommandRegistry>()->Find(call->name);
                if (!holder.empty() && holder != AgentServer::ArchitectDriver && spec != nullptr && !spec->readsOnly)
                {
                    finish(call, json{{"ok", false},
                                      {"message", DescribeHolder(holder) + "; only commands that read run now."}});
                    continue;
                }
            }
            if (!call->isStarted)
            {
                call->isStarted = true;
                CommandRegistry::Run run =
                    Contexts::Get<CommandRegistry>()->Execute(call->name, call->args, "architect");
                if (run.outcome != CommandRegistry::Run::Outcome::Ran)
                {
                    finish(call, json{{"ok", false},
                                      {"message", run.outcome == CommandRegistry::Run::Outcome::NoSuchCommand
                                                      ? "The editor has no command " + call->name + "."
                                                      : run.problem}});
                    continue;
                }
                call->reply = std::make_shared<CommandReply>(run.reply);
            }
            if (call->reply->IsDone())
            {
                finish(call, json{{"ok", call->reply->Succeeded()},
                                  {"message", call->reply->Message()},
                                  {"data", call->reply->Data()}});
            }
            continue;
        }

        if (call->kind == "input")
        {
            // A stopped turn plays no further.
            if (stopRequested.load())
            {
                finish(call, json{{"ok", false}, {"message", "Stopped."}});
                continue;
            }
            // The user took the game back with a double Escape: none of the
            // Architect's keys or clicks while the user holds it.
            if (Contexts::Get<AgentServer>()->IsUserHolding())
            {
                EndGameDrive();
                finish(call, json{{"ok", false},
                                  {"message", DescribeHolder(AgentServer::UserHolder) + "; try again later."}});
                continue;
            }
            if (!call->isStarted)
            {
                call->isStarted = true;
                call->gameSecondsAtStart = gameHost->SimulatedSeconds();
                isDrivingGame = true;
                // Its keys and clicks are the game's: the Game view is where
                // a game hears them.
                if (gameHost->ActiveView() != GameView::Game)
                {
                    gameHost->SetActiveView(GameView::Game);
                }
            }

            const json& events = call->args["events"];
            const GameViewport& viewport = gameHost->LastViewport();
            bool changedButtons[3] = {false, false, false};
            bool isWaiting = false;
            while (call->eventIndex < events.size() && !isWaiting)
            {
                const json& event = events[call->eventIndex];
                std::string type = event.value("type", "");
                if (type == "key")
                {
                    int key = event.value("key", 0);
                    int action = event.value("action", 1);
                    Input::RecordKey(key, action);
                    if (action == 1)
                    {
                        heldKeys.push_back(key);
                    }
                    else
                    {
                        heldKeys.erase(std::remove(heldKeys.begin(), heldKeys.end(), key), heldKeys.end());
                    }
                    ++call->eventIndex;
                }
                else if (type == "mouse")
                {
                    // 0 to 1 across and down the viewport the game is drawn in.
                    gamePointer.x = viewport.panelX + event.value("x", 0.5) * viewport.panelWidth;
                    gamePointer.y = viewport.panelY + event.value("y", 0.5) * viewport.panelHeight;
                    int action = event.value("action", 0);
                    int button = std::min(std::max(event.value("button", 0), 0), 2);
                    if (action == 1 || action == 2)
                    {
                        // A press and its release never in one frame: the game
                        // reads edges frame by frame.
                        if (changedButtons[button])
                        {
                            isWaiting = true;
                            continue;
                        }
                        bool isDown = (action == 1);
                        (button == 0 ? gamePointer.isLeftDown
                                     : (button == 1 ? gamePointer.isMiddleDown : gamePointer.isRightDown)) = isDown;
                        changedButtons[button] = true;
                    }
                    ++call->eventIndex;
                }
                else if (type == "steps")
                {
                    // A held run is stepped exactly, with whatever is held
                    // still held; one running free is given that many frames.
                    int count = std::min(std::max(event.value("count", 1), 1), 600);
                    if (gameHost->IsRunning() && gameHost->IsPaused())
                    {
                        if (!call->areStepsStarted)
                        {
                            call->areStepsStarted = gameHost->StepFrames(count, nullptr);
                        }
                        if (gameHost->StepsOwed() > 0)
                        {
                            isWaiting = true;
                            continue;
                        }
                        call->areStepsStarted = false;
                        ++call->eventIndex;
                    }
                    else
                    {
                        if (call->waitingFrames < 0)
                        {
                            call->waitingFrames = count;
                        }
                        if (call->waitingFrames > 0)
                        {
                            --call->waitingFrames;
                            isWaiting = true;
                            continue;
                        }
                        call->waitingFrames = -1;
                        ++call->eventIndex;
                    }
                }
                else
                {
                    ++call->eventIndex;
                }
            }
            if (call->eventIndex >= events.size())
            {
                bool isHeard = gameHost->IsRunning() && gameHost->ActiveView() == GameView::Game;
                finish(call, json{{"ok", true},
                                  {"heard", isHeard},
                                  {"gameSeconds", gameHost->SimulatedSeconds() - call->gameSecondsAtStart}});
            }
            continue;
        }

        if (call->kind == "editor-input")
        {
            if (stopRequested.load())
            {
                finish(call, json{{"ok", false}, {"message", "Stopped."}});
                continue;
            }
            AgentServer* agentServer = Contexts::Get<AgentServer>();
            const json& events = call->args["events"];
            bool isWaiting = false;
            bool isRefused = false;
            while (call->eventIndex < events.size() && !isWaiting)
            {
                const json& event = events[call->eventIndex];
                if (event.value("type", "") == "frames")
                {
                    if (call->waitingFrames < 0)
                    {
                        call->waitingFrames = std::max(event.value("count", 1), 1);
                    }
                    if (call->waitingFrames > 0)
                    {
                        --call->waitingFrames;
                        isWaiting = true;
                        continue;
                    }
                    call->waitingFrames = -1;
                    ++call->eventIndex;
                    continue;
                }
                std::string holder;
                if (!agentServer->InjectInput(AgentServer::ArchitectDriver, event.dump(), holder))
                {
                    finish(call, json{{"ok", false},
                                      {"message", holder.empty() ? "The editor did not take that event."
                                                                 : DescribeHolder(holder) + "; try again later."}});
                    isRefused = true;
                    break;
                }
                ++call->eventIndex;
            }
            if (!isRefused && call->eventIndex >= events.size())
            {
                finish(call, json{{"ok", true}});
            }
            continue;
        }

        if (call->kind == "look" && call->args.value("view", std::string()) == "window")
        {
            // The whole window, as the frame leaves it: asked for now, drawn
            // at this frame's end, taken at a later frame's start.
            AgentServer* agentServer = Contexts::Get<AgentServer>();
            WindowService* windowService = Contexts::Get<WindowService>();
            int windowWidth = 0;
            int windowHeight = 0;
            windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
            if (!call->isStarted)
            {
                call->isStarted = true;
                agentServer->RequestWindowImage(std::min(std::max(windowWidth, 1), kLookWidth));
                continue;
            }
            std::vector<unsigned char> png;
            int width = 0;
            int height = 0;
            if (!agentServer->TakeWindowImage(png, width, height))
            {
                continue;
            }
            finish(call, png.empty() ? json{{"ok", false}, {"message", "The window has not been drawn yet."}}
                                     : json{{"ok", true},
                                            {"png", Base64(png)},
                                            {"width", width},
                                            {"height", height},
                                            {"pointsPerPixel", width > 0 ? static_cast<double>(windowWidth) / width
                                                                         : 1.0}});
            continue;
        }

        if (call->kind == "look")
        {
            GameView wanted = call->args.value("view", std::string("game")) == "scene" ? GameView::Scene
                                                                                     : GameView::Game;
            if (!call->isStarted)
            {
                call->isStarted = true;
                call->previousView = gameHost->ActiveView();
                if (call->previousView != wanted)
                {
                    // Drawn this frame; read at the start of a later one.
                    gameHost->SetActiveView(wanted);
                    call->hasSwitchedView = true;
                    call->framesToWait = 2;
                }
            }
            if (call->framesToWait > 0)
            {
                --call->framesToWait;
                continue;
            }

            std::vector<unsigned char> png;
            int width = 0;
            int height = 0;
            bool isCaptured = gameHost->CaptureGameImage(kLookWidth, png, width, height);
            if (call->hasSwitchedView)
            {
                gameHost->SetActiveView(call->previousView);
            }
            finish(call, isCaptured ? json{{"ok", true}, {"png", Base64(png)}, {"width", width}, {"height", height}}
                                    : json{{"ok", false}, {"message", "The game has not been drawn yet."}});
            continue;
        }

        finish(call, json{{"ok", false}, {"message", "Nothing answers a call of kind " + call->kind + "."}});
    }

    if (!finished.empty())
    {
        std::lock_guard<std::mutex> lock(editorCallsMutex);
        for (const std::shared_ptr<EditorCall>& call : finished)
        {
            editorCalls.erase(std::remove(editorCalls.begin(), editorCalls.end(), call), editorCalls.end());
        }
    }
}

void AIService::YieldGameToUser()
{
    EndGameDrive();
}

void AIService::EndGameDrive()
{
    for (int key : heldKeys)
    {
        Input::RecordKey(key, 0);
    }
    heldKeys.clear();
    gamePointer = GamePointer();
    if (isDrivingGame)
    {
        LogService::Log("[AIService] The game's input is the developer's again.");
    }
    isDrivingGame = false;
}

AIService::UndoableTurn AIService::ReadUndoableTurn(const std::string& projectDirectory) const
{
    UndoableTurn turn;
    std::filesystem::path latest = Checkpoint::Latest(projectDirectory);
    if (latest.empty() || isAIGenerating.load())
    {
        return turn;
    }
    json manifest = Checkpoint::ReadManifest(latest);
    turn.exists = true;
    turn.prompt = manifest.value("prompt", std::string());
    turn.isChangedSince = manifest.value("after", std::string()) != Checkpoint::Fingerprint(projectDirectory);
    return turn;
}

bool AIService::UndoLastTurn(const std::string& projectDirectory, bool evenIfChanged, std::string& outMessage)
{
    if (isAIGenerating.load())
    {
        outMessage = "A turn is running; stop it first.";
        return false;
    }
    std::filesystem::path latest = Checkpoint::Latest(projectDirectory);
    if (latest.empty())
    {
        outMessage = "No turn of the Architect's is there to undo.";
        return false;
    }
    json manifest = Checkpoint::ReadManifest(latest);
    if (!evenIfChanged && manifest.value("after", std::string()) != Checkpoint::Fingerprint(projectDirectory))
    {
        outMessage = "The project's files changed since that turn; undoing it would throw those changes away too. "
                     "Undo again to do it anyway.";
        return false;
    }
    if (!Checkpoint::Restore(projectDirectory, latest))
    {
        outMessage = "The turn's files could not be put back.";
        return false;
    }
    if (manifest.value("trusted", false))
    {
        ProjectService::TrustCode(projectDirectory, {ProjectBuilder::SourceTreeHash(ProjectBuilder::ActiveProject())});
    }
    Checkpoint::Discard(latest);

    std::string prompt = manifest.value("prompt", std::string());
    outMessage = "Undid the turn \"" + prompt.substr(0, 60) + (prompt.size() > 60 ? "..." : "") + "\".";
    ProjectService* projectService = Contexts::Get<ProjectService>();
    {
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        projectService->chatHistory.push_back({"AI", outMessage});
        projectService->SaveCurrentProject();
    }
    LogService::Log("[AIService] " + outMessage);
    return true;
}
