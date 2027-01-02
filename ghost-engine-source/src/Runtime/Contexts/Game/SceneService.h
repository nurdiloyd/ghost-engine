#pragma once
#include "Behaviour/BehaviourModule.h"
#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/Heightfield.h"
#include "Contexts/Game/Ragdoll.h"
#include "Contexts/Game/SceneSpec.h"
#include "Contexts/Game/ScenePicking.h"
#include "Contexts/Game/SceneViewMatrices.h"
#include "Contexts/Game/TransformHierarchy.h"
#include "Infrastructure/Components.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <entt/entt.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class PhysicsWorld;

// An object of the world, as a game keeps it to write it every frame
// (scene-objects.md D4): the entity, checked before every use, and the world
// it was made in. A name is looked up for every write; a handle is not, and a
// game that moves hundreds of objects a frame keeps their handles. A handle
// dies with its object, and with every ApplyScene (a load, a Stop), after
// which no handle of the world before answers: a game makes what it derives
// again in OnAuthoredSceneChanged, which follows every one. Null by default.
struct SceneObjectHandle
{
    entt::entity entity = entt::null;
    unsigned int world = 0;

    bool IsNull() const
    {
        return entity == entt::null;
    }
};

// A line of text as a TextRenderer lays it out (SceneService::MeasureText), in
// LINE units, where the line from its font's ascent to its descent is 1 high,
// so a text of size s measures s times these: its width; how far its font
// rises above the baseline and falls below it (negative), the two 1 apart;
// and where its baseline is, below the line's middle (negative), which is
// where a TextRenderer puts its object's origin.
struct TextMeasure
{
    float width = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    float baseline = 0.0f;
};

// How a game plays a clip on an object (SceneService::PlayClip,
// skeletal-animation.md D1): over how many seconds of the run it crosses from
// what was shown (0 cuts to it), how fast it plays (1 as made, below 0
// backwards), and whether it starts again at its end or holds its last frame.
struct ClipPlay
{
    float fadeSeconds = 0.0f;
    float speed = 1.0f;
    bool loop = true;
};

// What an object's Animator plays (SceneService::ReadAnimator): the clip as
// last asked, whether its mesh's rig has it, how far into it the run is and
// how long it is, its speed and looping, whether it ended (one that does not
// loop) and whether a fade is under way; every clip and every joint (the
// rig's nodes, parents first) its mesh has, by name; and the joints a game
// holds and writes over the clip (inverse-kinematics.md), in the order they
// were set, each reach with the middle and root joints its chain turns as the
// rig names them (both empty while the rig has no such chain); and the joints
// hung on springs.
struct AnimatorReading
{
    std::string clip;
    bool hasClip = false;
    float seconds = 0.0f;
    float clipSeconds = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    bool isFinished = false;
    bool isFading = false;
    std::vector<std::string> clips;
    std::vector<std::string> joints;
    std::vector<HeldJointReach> reaches;
    std::vector<HeldJointWrite> writes;
    std::vector<HeldJointSpring> springs;
};

// A ground a game hands over to the physics world (SceneService::
// AddGroundTile, sands-engine.md E94): a still ground of the game's own
// heights, which no object has and nothing draws. `samplesX` by `samplesZ`
// 16-bit samples, each `sampleMetres` from the next, the first at (originX,
// originZ) in the world; a sample of 0 stands `lowest` metres up and one of
// 65535 `lowest + range`, so a height is kept to range / 65535. Two triangles
// a square of samples. Two tiles that share a row of samples (the one's last,
// the other's first) meet with no gap, and with no bump either while they
// have one layer, friction and restitution: such tiles are one ground to
// what crosses them (PhysicsWorld::AddGroundTile). `layer` is a name of the
// scene's, or none for "Default".
struct GroundTileSpec
{
    int samplesX = 0;
    int samplesZ = 0;
    float sampleMetres = 1.0f;
    float originX = 0.0f;
    float originZ = 0.0f;
    float lowest = 0.0f;
    float range = 1.0f;
    float friction = 0.5f;
    float restitution = 0.0f;
    std::string layer;
};

// A ground tile, as a game keeps it: its number in its world, and that world.
// It dies when it is removed and with every ApplyScene (a load, a Stop), as a
// SceneObjectHandle does. Null by default.
struct GroundTileHandle
{
    std::uint64_t tile = 0;
    unsigned int world = 0;

    bool IsNull() const
    {
        return tile == 0;
    }
};

// One of a frame's writes into its ground tiles (SceneService::
// WriteGroundTiles): the tile, its whole grid of samples in the order
// AddGroundTile took it, and the rectangle of them to take in again.
struct GroundTileWrite
{
    GroundTileHandle tile;
    const std::uint16_t* grid = nullptr;
    HeightfieldRectangle rectangle;
};

// The weather on the screen itself (SceneService::SetScreenWeather), as if the
// game were seen through a pane: drawn along the edges of the finished Game
// view and under the game's UI, never over its middle
// (SceneRendererScreenWeather.cpp). Each share is 0 to 1, and the colours are
// the screen's own, so the game darkens them with its hours.
struct ScreenWeather
{
    // A mist all round the frame that running drops wipe clear in streaks: 0.3
    // a light one, 1 one that hides what is behind it.
    float mist = 0.0f;
    glm::vec3 mistColor = glm::vec3(0.82f, 0.81f, 0.89f);
    // A veil of blown sand at the sides and the bottom, and how many of its
    // grains fly at the screen, strike it and bounce off, in gusts.
    float sand = 0.0f;
    float strikes = 0.0f;
    glm::vec3 sandColor = glm::vec3(0.90f, 0.57f, 0.33f);
    // Its clock, the game's to move on, so it stands still with the game: up
    // to an hour, begun again while there is none of either.
    float seconds = 0.0f;
};

// Where a body is and how it moves, as the physics world has it after its
// last step (SceneService::ReadBody): not the pose a frame is drawn at between
// two steps, which is what the object's Transform holds while one is shown.
struct BodyReading
{
    glm::vec3 position = glm::vec3(0.0f);
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 velocity = glm::vec3(0.0f);
    glm::vec3 angularVelocity = glm::vec3(0.0f);
    bool isAwake = false;
};

// What a question of a game's met (SceneService::Raycast and the rest): the
// object whose body it is, or the ground tile, the other null; how far along
// the cast; where on its surface; and the direction out of that surface
// there. An overlap's has the body alone.
struct BodyHit
{
    SceneObjectHandle object;
    GroundTileHandle tile;
    float distance = 0.0f;
    glm::vec3 point = glm::vec3(0.0f);
    glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
};

// A wheel of a vehicle as the last step left it (SceneService::ReadVehicle,
// sands-engine.md E102): its object; whether it stands on something, and
// then that object's handle or the ground tile's, where, and the ground's
// normal there; `ride`, how far its suspension is pressed from hanging free,
// metres; its slip along, the share of the ground's speed its tread is
// faster (above 0, spinning) or slower (below, locking) by, and across, the
// degrees between where it points and where it goes; how fast it turns,
// radians a second; and how far it is steered, degrees, right positive.
struct WheelReading
{
    SceneObjectHandle wheel;
    bool isTouching = false;
    SceneObjectHandle touchedObject;
    GroundTileHandle touchedTile;
    glm::vec3 point = glm::vec3(0.0f);
    glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
    float ride = 0.0f;
    float slipAlong = 0.0f;
    float slipAcross = 0.0f;
    float turnSpeed = 0.0f;
    float steerAngle = 0.0f;
};

// A vehicle as the last step left it: the number of the vehicle the world
// holds for it (another once it was made again, 0 while it has none: its
// chassis is kinematic or has no wheels); its speed along its own facing
// and to its own right, metres a second; and its wheels, in the order the
// world has them.
struct VehicleReading
{
    std::uint64_t vehicle = 0;
    float speedAlong = 0.0f;
    float speedAcross = 0.0f;
    std::vector<WheelReading> wheels;
};

// A character as the last step left it (SceneService::ReadCharacter,
// sands-engine.md E105): the number of the character the world holds for it
// (another once it was made again, 0 while it has none: made since the last
// step or sync); where it is, which is not where a frame draws it between
// two steps (its Transform holds that while one is shown); the velocity it
// went that step by, what carried or shoved it in it; whether it stands on
// something and that ground's
// normal; what it stands or slides on, an object's handle or a ground
// tile's, both null in the air, with the ground's velocity there; and the
// moving body that came at it fastest in the steps of the last Step, null
// when none did, with that body's velocity where they met and how much of it
// was towards the character, metres a second.
struct CharacterReading
{
    std::uint64_t character = 0;
    glm::vec3 position = glm::vec3(0.0f);
    glm::vec3 velocity = glm::vec3(0.0f);
    bool isGrounded = false;
    glm::vec3 groundNormal = glm::vec3(0.0f, 1.0f, 0.0f);
    SceneObjectHandle groundObject;
    GroundTileHandle groundTile;
    glm::vec3 groundVelocity = glm::vec3(0.0f);
    SceneObjectHandle shovedBy;
    glm::vec3 shoveVelocity = glm::vec3(0.0f);
    float shoveSpeed = 0.0f;
};

// Two bodies that began touching in a frame's steps (SceneService::
// TouchesBegun): their objects, or the first's object and the ground tile it
// met (`second` null then); where; the direction from the first towards the
// second (into a tile's ground); the speed they closed at, metres a second;
// and whether one of the two is a trigger, which is passed through and not
// struck. Tiles that are one ground (GroundTileSpec) are one thing to touch:
// the tile is the one the touch began on, and going on to the next begins no
// new touch.
struct BodyTouch
{
    SceneObjectHandle first;
    SceneObjectHandle second;
    GroundTileHandle tile;
    glm::vec3 point = glm::vec3(0.0f);
    glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
    float speed = 0.0f;
    bool isTrigger = false;
};

// A wave of colour over the world (SceneService::SetColorWaves): whatever
// stands on a square of the ground is more richly coloured where the wave has
// just gone by, and as it was again behind it. Only how rich a colour is
// changes, never how light it is, so a wave is no flash; and it is the world's:
// it lies on what is drawn there by where that stands, and never on a sprite,
// a text or the game's UI.
struct ColorWave
{
    // The square's middle, level (x and z), and half its side, in metres.
    glm::vec2 middle = glm::vec2(0.0f);
    float half = 1.0f;
    // How far out from the middle it has come, in metres, where the colour is
    // richest, and how far its end has, where it is as it was: below 0 while
    // the middle itself is still coloured.
    float front = 0.0f;
    float back = -1.0f;
    // How much richer: 0.5 half as far again from grey, but no richer than an
    // orange sand in the sun, and a cold grey hardly.
    float amount = 0.0f;
    // How softly it begins and the square ends, and how near the camera it is
    // not drawn, in metres: what is in the player's hand is not in the wave.
    float soft = 0.2f;
    float nearMetres = 1.5f;
};

// The engine's world, as a game owns it: the live entity store (an
// entt::registry), the scene it was built from, its physics and its
// behaviours. Not a service: a SceneGame owns one, the way a game owns a
// MeshLibrary, so it lives exactly as long as the game that steps it
// (every-project-native.md D2). Everything here runs on the MAIN thread only:
// the registry, the behaviours, and every entity mutation.
class SceneService
{
public:
    SceneService();
    // Destroys every behaviour instance through the module that made it, then
    // the registry whose components point at them.
    ~SceneService();
    SceneService(const SceneService&) = delete;
    SceneService& operator=(const SceneService&) = delete;

    // One frame: the fixed-step physics and the behaviours while playing, and
    // nothing while not. Called from SceneGame::Update, on the main thread, in
    // the game phase, with the time the host handed the game: the frame's, or
    // exactly one fixed step while a held run is stepped (GameHost::StepFrames).
    void Step(float deltaTime, bool playing);

    // Apply a full-scene spec right now: the one write path into the registry.
    // Called by the game loading its project, and by Stop putting a run back.
    void ApplyScene(const SceneSpec& spec);

    // The behaviours of the module that made the game, by name
    // (ghost::ModuleBehaviours): what every object's Behaviour component is
    // found in. Given once, before the first scene is applied; a module whose
    // header does not match is refused with a log line, and the scene runs
    // without behaviours.
    void UseBehaviours(const ghost::ModuleBehaviours& behaviours);

    // What a run has to put back, and putting it back: the scene the registry
    // was built from when Play was pressed, re-applied whole on Stop through
    // ApplyScene, the one write path. Positions, velocities, behaviour state and
    // anything a run spawned or destroyed all go back with it — and so does an
    // editor edit made during the run, because the copy is taken before the
    // run can write into the authored scene. Public because GameHost calls them
    // through SceneGame when it starts and ends a run, so that one place
    // decides what a run owes the world for every game.
    void OnPlayStart();
    void OnPlayStop();

    // The spec the registry was last built from, plus whatever the editor has
    // changed since. ApplyScene is the only write path into the registry, so
    // this is always the scene the project should be storing — which is what
    // makes an editor edit something the next agent is shown rather than
    // something it silently overwrites.
    const SceneSpec& AuthoredScene() const { return authoredScene; }

    // The entity by this name, or entt::null, by an index rather than a search
    // through every entity: a city's every object is looked up by name each
    // time the objects are listed (sands-engine.md E5).
    entt::entity FindEntity(const std::string& name) const;

    // The entity the Game view is drawn through: the first object in the
    // authored scene's order with a Camera (camera-object.md D4) — the file's
    // order, which the registry's iteration is not. entt::null when the scene
    // has no camera. Asked afresh every frame; never kept across ApplyScene.
    entt::entity GameCamera();

    // Move an entity, in the registry AND in the authored scene above. Both,
    // because the registry is what is drawn and the spec is what is saved: a
    // write to one alone is an edit that either cannot be seen or cannot be
    // kept. The transform is the entity's own, in its parent's space when it
    // has one (TransformHierarchy.h); its children move with it. Main thread
    // only, like everything else here.
    void WriteAuthoredTransform(const std::string& name, const TransformComponent& transform);

    // An entity's own Transform: in its parent's space when it has one, and
    // where it is in the world when it is a root. False for no such name.
    bool ReadLocalTransform(const std::string& name, TransformComponent& outTransform) const;

    // The Transform of its own that would put the entity by this name where
    // `world` is: `world` itself for a root. False for no such name.
    bool WorldToLocal(const std::string& name, const TransformComponent& world, TransformComponent& outLocal) const;

    // The name of the entity's parent; false for a root or no such name.
    bool ReadParent(const std::string& name, std::string& outParent) const;

    // Makes the entity by this name a child of `parent`, or a root for an
    // empty one, in the registry AND the authored scene, keeping where it is in
    // the world (Unity's SetParent with worldPositionStays): its own Transform
    // is worked out again in its new parent's space. False, with why, for no
    // such entity or parent, or a parent that is the entity or below it.
    bool SetAuthoredParent(const std::string& name, const std::string& parent, std::string& outProblem);

    // The scene's light and sky. They live in the authored scene alone: the
    // renderer reads them from there every frame, so there is no registry half
    // to keep in step.
    void WriteAuthoredEnvironment(const EnvironmentSpec& environment);

    // Rename an entity, in the registry AND in the authored scene, for the
    // same reason. The caller has made sure `newName` is no other entity's.
    void RenameAuthoredEntity(const std::string& name, const std::string& newName);

    // One object at a time, for a game that builds its world from its own
    // tools (a road drawn, a building placed) rather than only from the file.
    // In the registry AND the authored scene, as the editor's writes are, so
    // what a game adds is saved with the scene, and taken back by Stop like
    // any edit made during a run. Not a full ApplyScene: every other entity,
    // its physics and its behaviour are left as they are.
    //
    // Add appends the object to the scene's order; false, and nothing made,
    // when its name is taken. Replace makes the object by that name what the
    // spec says — transform, components and fields — and is false for a name
    // that is no object's. Remove destroys it (its behaviour through its
    // registration first) and drops its game-made mesh; false when there was
    // none. Its children, and theirs, go with it, as a GameObject's do in
    // Unity.
    bool AddAuthoredEntity(const EntitySpec& entity);
    bool ReplaceAuthoredEntity(const EntitySpec& entity);
    bool RemoveAuthoredEntity(const std::string& name);
    // The authored object by this name and every authored object below it, in
    // the scene's order: what Remove takes away. Empty for no such object.
    std::vector<std::string> AuthoredSubtreeOf(const std::string& name) const;
    // Add at a place in the scene's order rather than at its end: an object
    // put back where it was taken from (an undone delete). An index past the
    // end appends. False, and nothing made, when its name is taken.
    bool InsertAuthoredEntity(const EntitySpec& entity, size_t index);

    // An object of the run's world only, never the authored scene: spawned
    // while the game plays (a car) and gone with the next ApplyScene, which
    // Stop is, as an object instantiated during Play is gone in Unity. It is
    // listed, drawn and picked while it exists. Its Transform's parent may be
    // any entity's, authored or spawned. Spawn is false when the name is
    // taken; Despawn destroys any entity by that name in the registry, and its
    // children with it, and leaves the authored scene alone.
    bool SpawnEntity(const EntitySpec& entity);
    bool DespawnEntity(const std::string& name);

    // Move an entity in the registry only: where it is in the run's world,
    // which the authored scene, and so the saved file, never hears of — a
    // camera rig flying the Main Camera during Play. The transform is the
    // entity's own, in its parent's space when it has one; its children move
    // with it. False for no such name.
    bool WriteEntityTransform(const std::string& name, const TransformComponent& transform);

    // The same, by handle (SceneObjectHandle), for a game that writes many
    // objects a frame (scene-objects.md M2). SpawnObject makes an object of
    // the run's world as SpawnEntity does — listed, drawn, picked, never
    // saved, gone with the next ApplyScene — under `parent` when one is given
    // (its Transform's parent then that object's name, its numbers in that
    // object's space), and answers a null handle when its name is taken or
    // the parent is dead. FindObject answers any object, authored or not.
    // Every write lands in the run's world only, as WriteEntityTransform's
    // does, and is false for a dead handle or, for a renderer's colour or
    // text, one the object lacks or a colour that is not "#RRGGBB". A write
    // costs what hangs below the object written, and nothing for the rest of
    // the world.
    SceneObjectHandle SpawnObject(const EntitySpec& entity, SceneObjectHandle parent = SceneObjectHandle());
    SceneObjectHandle FindObject(const std::string& name) const;
    // Whether the object by this name is one of the run's world only, made by
    // SpawnObject or SpawnEntity rather than by the scene.
    bool IsSpawned(const std::string& name) const;
    bool IsAlive(SceneObjectHandle handle) const;
    std::string NameOf(SceneObjectHandle handle) const;
    bool Despawn(SceneObjectHandle handle);
    bool WriteTransform(SceneObjectHandle handle, const TransformComponent& transform);
    // Where it is in the world, and its own Transform (in its parent's space).
    bool ReadTransform(SceneObjectHandle handle, TransformComponent& outWorld) const;
    bool ReadLocalTransform(SceneObjectHandle handle, TransformComponent& outLocal) const;
    bool WriteText(SceneObjectHandle handle, const std::string& text);
    bool WriteSpriteColor(SceneObjectHandle handle, const std::string& colorHex);
    bool WriteMeshColor(SceneObjectHandle handle, const std::string& colorHex);
    // How far its MeshRenderer's pictures are slid, in repeats of them
    // (MeshRendererSpec::uvOffsetX, sands-engine.md E103): a screen's picture
    // moved along by a game writing it each frame. False, nothing written,
    // for a dead handle, an object without a MeshRenderer or a number that
    // is not finite.
    bool WriteMeshUvOffset(SceneObjectHandle handle, float uvOffsetX, float uvOffsetY);
    // A line round what is seen of the object's mesh, over the finished
    // picture of the Game view (OutlineComponent): set once and kept until it
    // is written again, cleared, or the object goes; written each frame where
    // it fades. False, nothing written, for a dead handle, an object without
    // a MeshRenderer, a colour that is not "#RRGGBB" or a number that is not
    // finite. ClearOutline takes it off, false where there was none.
    bool WriteOutline(SceneObjectHandle handle, const OutlineComponent& outline);
    bool ClearOutline(SceneObjectHandle handle);
    // A SpriteRenderer or a TextRenderer written whole (game-ui.md D6): a
    // game's UI, its shapes, fonts, opacities and orders, written each frame
    // it changes. False, and nothing written, for a dead handle, an object
    // without that renderer, or a colour that is not "#RRGGBB".
    bool WriteSpriteRenderer(SceneObjectHandle handle, const SpriteRendererSpec& spriteRenderer);
    bool WriteTextRenderer(SceneObjectHandle handle, const TextRendererSpec& textRenderer);
    // A Decal written whole, as it fades in or its picture changes; the same
    // answers.
    bool WriteDecal(SceneObjectHandle handle, const DecalSpec& decal);

    // A line of text measured as a TextRenderer in `font` lays it out
    // (game-ui.md D5): a .ttf or .otf of the project's, empty for the
    // runtime's own face. False when the font cannot be read.
    bool MeasureText(const std::string& font, const std::string& text, TextMeasure& outMeasure) const;
    // The same for a TextRenderer as it would be drawn: its font, its text and
    // its spacing, letter spacing and figures of one width (game-ui.md M6).
    bool MeasureText(const TextRendererSpec& textRenderer, TextMeasure& outMeasure) const;

    // The particles of the object's ParticleSystem (Particles.h,
    // scene-objects.md M4), which the game writes in place — as many as it
    // wants drawn, in the list the system's mode draws — whenever they move;
    // the renderer reads them every raster frame. Null for a dead handle or
    // an object with no ParticleSystem. The set lives as long as its object,
    // and starts empty whenever the object is made again (a load, a Stop), so
    // a game keeps the handle and asks for its set each frame (an index, as
    // every write by handle is), never the pointer.
    ParticleSet* Particles(SceneObjectHandle handle);
    // A ParticleSystem with a motion (sands-engine.md E116): the engine moves
    // its puffs each frame of a run, and the game only throws them, where,
    // which way, how hard and how many (ParticleThrow). How many were thrown:
    // none for a dead handle, a system with no motion or one at its most.
    int EmitParticles(SceneObjectHandle handle, const ParticleThrow& thrown);
    // Takes every particle of a system away, the game's or a motion's.
    void ClearParticles(SceneObjectHandle handle);
    // The weather on the screen from the next frame on (ScreenWeather), in
    // place of what it was: a game hands it each frame, and none when it is
    // over. Gone with the world (ApplyScene).
    void SetScreenWeather(const ScreenWeather& weather) { screenWeather = weather; }
    const ScreenWeather& CurrentScreenWeather() const { return screenWeather; }
    // The wind every motion's puffs drift on, in metres a second.
    void SetParticleWind(const glm::vec3& metresPerSecond) { particleWind = metresPerSecond; }
    // The waves of colour over the world from the next frame on (ColorWave),
    // in place of those before, the first MostColorWaves of them: a game moves
    // them on itself, each frame, and hands none when they are over. Gone with
    // the world (ApplyScene).
    static constexpr int MostColorWaves = 4;
    void SetColorWaves(std::vector<ColorWave> waves) { colorWaves = std::move(waves); }
    const std::vector<ColorWave>& ColorWaves() const { return colorWaves; }
    // A stopped world's system with a motion shown moving (IGame::PreviewObject):
    // as many a second as it throws itself, or enough to have some thirty about
    // where only the game throws them, the way its object looks. The one shown
    // before is emptied. False for an object that has none.
    bool PreviewParticles(const std::string& name, float deltaTime);

    // Skeletal animation (skeletal-animation.md D1): an object whose
    // MeshRenderer draws a rigged .glb or .gltf and which has an Animator
    // plays the clips its file carries. PlayClip plays one from its start,
    // crossing from what was shown over `play.fadeSeconds` of the run, at its
    // speed and looping or not: played again, a clip starts again, so a
    // one-off (a stamp) is one call. SetClipSpeed and SetClipLooping change
    // the clip playing without starting it again. Each is the run's world
    // only, as WriteTransform is, so Stop puts back the scene's clip; and
    // false, nothing changed, for a dead handle, an object with no Animator,
    // a mesh with no rig, or a clip its rig has not. A clip's time moves only
    // while the game plays (Step).
    bool PlayClip(SceneObjectHandle handle, const std::string& clip, const ClipPlay& play = ClipPlay());
    bool SetClipSpeed(SceneObjectHandle handle, float speed);
    bool SetClipLooping(SceneObjectHandle handle, bool loop);
    // What it plays (AnimatorReading). False for a dead handle or no Animator.
    bool ReadAnimator(SceneObjectHandle handle, AnimatorReading& outReading);
    // Where a joint (any node of the rig, by its name) is in the world now:
    // its position and turn, and its scale times the object's — what a prop
    // held in a hand is written to each frame. An object with a rigged mesh
    // and no Animator answers its rest pose. False for a dead handle, a mesh
    // with no rig or no node by that name.
    bool ReadJoint(SceneObjectHandle handle, const std::string& joint, TransformComponent& outWorld);
    // Joints a game holds and writes over the clip (inverse-kinematics.md D1,
    // D2). ReachJoint holds `joint` (a hand) on `reach.target`, a point in the
    // world, by turning the two joints above it (or those the reach names)
    // after the clip: the elbow toward `reach.pole` when it has one, the hand
    // turned to `reach.rotation` when it has one (JointReach, Animation.h).
    // WriteJoint writes a joint's turn and its scale over its clip
    // (JointWrite). Each is kept until it is set again or cleared, and solved
    // whenever the pose is worked out — when the frame is drawn and when a
    // joint is read (ReadJoint) — against where the object is then, so a hand
    // stays on a point that moves every frame however the object moved; the
    // same goal set again changes nothing. The writes come first, then the
    // reaches in the order they were first set. The run's world only, as
    // PlayClip is: never saved, gone when the object is made again (a load, a
    // Stop). False, nothing changed, for a dead handle, an object with no
    // Animator (one with no clip stands in its rest, to be written), a mesh
    // with no rig, a joint its rig has not, a chain that is not one or a
    // number that is not finite; `outProblem`, when given, says which.
    bool ReachJoint(SceneObjectHandle handle, const std::string& joint, const JointReach& reach,
                    std::string* outProblem = nullptr);
    bool WriteJoint(SceneObjectHandle handle, const std::string& joint, const JointWrite& write,
                    std::string* outProblem = nullptr);
    // Lets go of the reaches and the writes of the joints by these names, or
    // of every one when none is named: the clip's pose again. False for a
    // dead handle or an object with no Animator.
    bool ClearJoints(SceneObjectHandle handle, const std::vector<std::string>& joints = std::vector<std::string>());
    // A joint hung on a spring (JointSpring, Animation.h), so that what it
    // carries comes after the rest of it: a belly as he runs, a moustache as he
    // lands. Kept, refused and gone as a write is, but no part of the pose: it
    // is ClearSprings that lets go of it, the joint named or every one, and
    // never ClearJoints. What swings it is read off the poses drawn, so every
    // machine works it out for itself and nothing of it is a game's to keep.
    bool SpringJoint(SceneObjectHandle handle, const std::string& joint, const JointSpring& spring,
                     std::string* outProblem = nullptr);
    bool ClearSprings(SceneObjectHandle handle, const std::string& joint = std::string());
    // A rigged figure let go limp (Ragdoll.h): from the pose it is drawn in,
    // each limb of `spec` becomes a body of the physics world's, the whole of
    // it setting out as `thrown` says, and the figure is drawn as they lie,
    // wherever its own object is put meanwhile; its clip, its reaches and the
    // turns written over it are not seen. Its limbs are met, asked for by a
    // cast and told of by a touch (TouchesBegun) as this object. False,
    // nothing changed, for a dead handle, an object with no Animator or no
    // rig, one that is limp already, or a spec its rig cannot take;
    // `outProblem`, when given, says which.
    //
    // StopRagdoll takes the bodies away and leaves it in the pose it lay in,
    // which moves with its object from then on: put the object where it is
    // to get up first, then stop it, then play the clip it gets up by, which
    // crosses over from there. PushRagdoll changes every limb's velocity at
    // once, metres a second. ReadRagdoll answers for a limp one alone. The
    // run's world only: gone when the object is made again (a load, a Stop).
    bool StartRagdoll(SceneObjectHandle handle, const RagdollSpec& spec, const RagdollThrow& thrown = RagdollThrow(),
                      std::string* outProblem = nullptr);
    bool StopRagdoll(SceneObjectHandle handle);
    bool PushRagdoll(SceneObjectHandle handle, const glm::vec3& velocity);
    bool ReadRagdoll(SceneObjectHandle handle, RagdollReading& outReading) const;
    // Every Animator's pose worked out where it changed: the clip the scene or
    // a write named started, the rig its mesh carries now (a file read again)
    // taken up, and the joints a game holds and writes over it, where the
    // object is now. The renderer calls it before it draws; ReadJoint poses
    // the one it reads by itself.
    void PoseAnimators();

    // Goes up whenever an object is made, destroyed, renamed or given another
    // parent, and never comes back to a value any world had: what the
    // Hierarchy keeps its rows by, so a frame that changed none of these
    // reads no list (IGame::ObjectsVersion).
    unsigned long long ObjectsVersion() const { return objectsVersion; }

    // A TextRenderer's words and a SpriteRenderer's colour, in the run's world
    // only, as WriteEntityTransform moves one: a label a game rewrites each
    // frame ("Road Mode: ON"), a button it lights while its tool is on. Stop
    // puts back what the scene says. False for no such name, no such
    // component, or a colour that is not "#RRGGBB".
    bool WriteEntityText(const std::string& name, const std::string& text);
    bool WriteEntitySpriteColor(const std::string& name, const std::string& colorHex);

    // The mesh a game made for the object by this name, whose MeshRenderer
    // names GeneratedMeshName (GeneratedMesh.h): drawn, shadowed and picked in
    // place of a named mesh from now on, and kept by name, so an entity made
    // again by ApplyScene — a load, a Stop — gets it back without the game
    // handing it over again. Replaces the one before — unless it is the same
    // mesh, vertex for vertex, which keeps the one before and its version, so
    // a game may hand every mesh over again when one changed and nothing is
    // made again for the rest. Clearing it leaves the object with nothing to
    // draw. Neither is saved: the mesh is derived from the game's own data,
    // which is.
    void SetGeneratedMesh(const std::string& name, GeneratedMesh mesh);
    void ClearGeneratedMesh(const std::string& name);

    // A mesh a game made once for many objects to draw (GeneratedMesh.h), as
    // Unity's objects share one Mesh: every MeshRenderer that names
    // `meshName`, which starts with SharedMeshPrefix ("generated:robot-far"),
    // and every lod that does (MeshLod.h), draws it from now on, and objects
    // that draw it in one material are drawn together, an instanced call a
    // pass (scene-objects.md M3). An object that draws it carries it as its
    // GeneratedMeshComponent, so it is picked, outlined and traced as a mesh
    // made for it alone is. Kept by name across ApplyScene, as a game-made
    // mesh is; the same mesh again keeps the one before and its version;
    // never saved. False, and nothing kept, for a name without the prefix.
    // Clearing it leaves those objects with nothing to draw.
    bool SetSharedMesh(const std::string& meshName, GeneratedMesh mesh);
    void ClearSharedMesh(const std::string& meshName);
    // The one by that name, or null.
    const GeneratedMeshComponent* SharedMesh(const std::string& meshName) const;
    const std::map<std::string, GeneratedMeshComponent>& SharedMeshes() const { return sharedMeshes; }

    // A layer lying on the ground of the object by this name (GroundLayer.h):
    // drawn on its MeshRenderer's faces that look up from now on, every chunk
    // Full until the game writes it. Kept by name as a game-made mesh is, so
    // an entity made again by ApplyScene — a load, a Stop — carries it without
    // the game handing it over again, and never saved: the game writes it from
    // its own data, which is. Replaces the layer the object had. The game
    // writes what changes into the layer this answers, which it keeps rather
    // than finding the object by name each frame. Null, and nothing changed,
    // for a spec with a GroundLayer::Problem.
    //
    // An object with a GroundLayer component (ground-layer-component.md D4)
    // has the layer in that component's look, whatever look `spec` gives:
    // the game's spec is its layout, and its look only where the object has
    // none. One with the component and no layer a game laid has one the
    // engine lays, whole everywhere, which goes with the component.
    std::shared_ptr<GroundLayer> SetGroundLayer(const std::string& name, const GroundLayerSpec& spec);
    void ClearGroundLayer(const std::string& name);
    // Why the layer kept by this name, or the one the engine would lay for
    // the object, would refuse this look (GroundLayer::Problem with its
    // layout); empty when it would take it.
    std::string GroundLayerLookProblem(const std::string& name, const GroundLayerLook& look) const;

    // Ground that rises and falls (Heightfield.h, sands-engine.md E3b), drawn
    // in place of the mesh of the object by this name from now on, in its
    // MeshRenderer's material and under the ground layer it carries; every
    // sample 0 until the game writes them. Kept by name and never saved, as
    // a ground layer is, and replaces the heightfield the object had. The
    // game writes its heights into the heightfield this answers. Null, and
    // nothing changed, for a spec with a Heightfield::Problem. Clearing it
    // draws the object's own mesh again.
    std::shared_ptr<Heightfield> SetHeightfield(const std::string& name, const HeightfieldSpec& spec);
    void ClearHeightfield(const std::string& name);

    // An entity's components beside its transform, as the inspector shows them:
    // read from the registry, so a run's speeds are the live ones, with its
    // behaviour as the authored scene names it. The transform in outEntity is
    // left as it is. False for a name that is no entity's.
    bool ReadEntityComponents(const std::string& name, EntitySpec& outEntity) const;

    // An entity's MeshRenderer, Collider, Rigidbody and Behaviour made to be
    // `entity`'s — added, changed or removed to match, its transform left
    // alone — in the registry AND the authored scene, as WriteAuthoredTransform
    // does and for its reason. A behaviour that goes is destroyed through its
    // registration first; one given a name is made from the module if the
    // module has a behaviour by it.
    void WriteAuthoredComponents(const std::string& name, const EntitySpec& entity);

    // ---- The bodies, for a game's own C++ (sands-engine.md E94 to E97) ----
    //
    // A behaviour reaches its own body through GhostBehaviour.h. A game's own
    // code reaches any object's by its handle, here, and Jolt is in none of
    // it (jolt-physics.md D4). Each is the run's world only, as every write
    // by handle is, and false, nothing done, for a dead handle.

    // A ground tile made in the physics world from `grid`, the whole tile row
    // after row along +X, the rows along +Z (GroundTileSpec). The grid is
    // copied: the game's own may go. Met by bodies, characters, wheels, rays,
    // casts and overlaps like any Collider, on its layer. Made and removed
    // while the game runs, tens at a time; null, with a line in the log, for
    // a spec of fewer than two samples a side, no metres or no grid, or a
    // full world.
    GroundTileHandle AddGroundTile(const GroundTileSpec& spec, const std::uint16_t* grid);
    // The samples of a rectangle of it taken in again from `grid`, the whole
    // tile in the same order, of which only the rectangle is read (so a game
    // may fill one scratch grid for every tile); what rested there is woken.
    // False for a dead handle, no grid or a rectangle not inside the tile.
    // Every awake body resting on a tile of the same ground loses its kept
    // contacts for a step (PhysicsWorld::UpdateGroundTiles).
    bool WriteGroundTile(GroundTileHandle tile, const std::uint16_t* grid, const HeightfieldRectangle& rectangle);
    // As WriteGroundTile for each of `count` writes, a frame's at once: the
    // tiles' shapes are written side by side on the physics world's threads
    // (most of a write's cost; Sands' G87 p7). A tile may be named in more
    // than one. Each grid is read before this returns. How many were
    // written; a dead handle, no grid or a rectangle not inside its tile is
    // left out.
    int WriteGroundTiles(const GroundTileWrite* writes, std::size_t count);
    // Gone from the world, what rested on it woken. False for a dead handle.
    bool RemoveGroundTile(GroundTileHandle tile);
    bool IsAlive(GroundTileHandle tile) const;
    int GroundTileCount() const { return static_cast<int>(groundTiles.size()); }

    // The bodies held at the game's word (E95): while they are, Step moves no
    // body, runs no behaviour and takes no time into its fixed steps, so
    // nothing is owed when they are let go; the clips still advance, the
    // frames are drawn where the bodies stood, and the registry and the world
    // are still made to agree (an object made, a body placed), as in a
    // stopped world. A game's own menu over its world. Held until let go: no
    // load and no Stop lets go for the game.
    void HoldBodies(bool isHeld) { areBodiesHeld = isHeld; }
    bool AreBodiesHeld() const { return areBodiesHeld; }

    // A body put somewhere at once, with its velocities (E96): a placement,
    // a world read from a save. The object's Transform is written (in the
    // world; its own, under a parent, is worked back) and its Rigidbody's
    // velocities, and the body is there before the call returns, with no
    // sweep for a kinematic one and nothing pushed on the way; it is not
    // drawn between where it was and where it was put. The velocities are a
    // dynamic body's; a character is put at the position alone. False for an
    // object with no Collider, Rigidbody or CharacterController, or a number
    // that is not finite.
    bool PlaceBody(SceneObjectHandle handle, const glm::vec3& position, const glm::quat& rotation,
                   const glm::vec3& velocity = glm::vec3(0.0f), const glm::vec3& angularVelocity = glm::vec3(0.0f));
    // The body as the world has it (BodyReading). False for an object whose
    // body is not made: one with neither a Collider nor a Rigidbody, or made
    // since the last step or sync.
    bool ReadBody(SceneObjectHandle handle, BodyReading& outReading) const;
    // A change of velocity of impulse over mass, at once, at the centre of
    // mass; and a force (newtons) and a torque for every step the next Step
    // takes, and none after it: a game that pushes a body calls it each
    // frame, and the push is the same at any frame rate. A frame that takes
    // no step, or holds the bodies, drops them. A dynamic body's: false for
    // any other.
    bool AddImpulse(SceneObjectHandle handle, const glm::vec3& impulse);
    bool AddForce(SceneObjectHandle handle, const glm::vec3& force);
    bool AddTorque(SceneObjectHandle handle, const glm::vec3& torque);
    // A dynamic body woken, and one put to sleep where it is, standing: it
    // wakes when something meets it. False for a body not made or not dynamic.
    bool WakeBody(SceneObjectHandle handle);
    bool SleepBody(SceneObjectHandle handle);
    // An impulse at a point of the world, which turns the body as it moves
    // it, and one that only turns it (newton metre seconds about the
    // world's axes): at once, as AddImpulse is. A dynamic body's whose body
    // is made: false for any other.
    bool AddImpulseAt(SceneObjectHandle handle, const glm::vec3& impulse, const glm::vec3& point);
    bool AddAngularImpulse(SceneObjectHandle handle, const glm::vec3& impulse);
    // Its Rigidbody made kinematic or dynamic again. Taken in at the next
    // step or sync, as a Rigidbody's `isKinematic` written any other way is:
    // the same body where Jolt allows it, with its joints and touches kept
    // (PhysicsWorld::SetMotion), and made again where it does not (a mesh's
    // triangles, every axis frozen). False for an object with no Rigidbody.
    bool SetBodyKinematic(SceneObjectHandle handle, bool isKinematic);

    // A vehicle driven and read by its chassis' handle (E102), as a
    // behaviour's entity.vehicle is: the pedal (-1 back to 1 ahead), the
    // steering (-1 left to 1 right), the brake (0 to 1) and the hand brake,
    // held until written again; and what the last step left
    // (VehicleReading). SetWheelGrip scales one wheel's grip along and
    // across, by that wheel's own handle, 1 as it is made: what the ground
    // under it is to its tyre, written as often as a game likes, the
    // vehicle never made again for it. Each false for a dead handle or an
    // object with no Vehicle (no Wheel), or a number that is not finite.
    bool DriveVehicle(SceneObjectHandle chassis, float throttle, float steering, float brake, bool handbrake);
    bool SetWheelGrip(SceneObjectHandle wheel, float along, float across);
    bool ReadVehicle(SceneObjectHandle chassis, VehicleReading& outReading) const;

    // A character moved and read by its handle (E105), as a behaviour's
    // entity.character is. MoveCharacter writes the velocity it is to go
    // by across the ground, metres a second, held until written again;
    // LaunchCharacter the upward speed it holds from the next step on, once
    // (a jump), which gravity then takes; SetCharacterClimb its slope limit
    // (degrees) and its step (metres), taken where it stands with no
    // character made again; ReadCharacter what the last step left
    // (CharacterReading). Each false for a dead handle or an object with no
    // CharacterController, or a number that is not finite.
    bool MoveCharacter(SceneObjectHandle handle, float velocityX, float velocityZ);
    bool LaunchCharacter(SceneObjectHandle handle, float upwardSpeed);
    bool SetCharacterClimb(SceneObjectHandle handle, float slopeLimit, float stepHeight);
    bool ReadCharacter(SceneObjectHandle handle, CharacterReading& outReading) const;

    // The questions (E96), as a behaviour's Scene::Raycast, SphereCast,
    // BoxCast, OverlapSphere and OverlapBox ask them, answered with handles:
    // the nearest body a ray, a ball or a box swept from `origin` along
    // `direction` meets within `maxDistance`, and every body a ball or a box
    // overlaps, in the order the bodies were made. Among the layers of
    // `layers` (LayerMask; every layer by default), `ignored`'s own body left
    // out. Against the bodies where the last step or sync left them, and a
    // PlaceBody since: an object made this frame has no body yet.
    static constexpr unsigned int AllLayers = 0xffffffffu;
    // The bit of the layer by this name, to OR into a mask; 0 for a name the
    // scene has not.
    unsigned int LayerMask(const std::string& layerName) const;
    bool Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, BodyHit& outHit,
                 unsigned int layers = AllLayers, SceneObjectHandle ignored = SceneObjectHandle()) const;
    bool SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
                    BodyHit& outHit, unsigned int layers = AllLayers,
                    SceneObjectHandle ignored = SceneObjectHandle()) const;
    bool BoxCast(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                 const glm::vec3& direction, float maxDistance, BodyHit& outHit, unsigned int layers = AllLayers,
                 SceneObjectHandle ignored = SceneObjectHandle()) const;
    int OverlapSphere(const glm::vec3& center, float radius, std::vector<BodyHit>& outHits,
                      unsigned int layers = AllLayers, SceneObjectHandle ignored = SceneObjectHandle()) const;
    int OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                   std::vector<BodyHit>& outHits, unsigned int layers = AllLayers,
                   SceneObjectHandle ignored = SceneObjectHandle()) const;

    // What began touching in the steps the last Step took (E97), in the
    // order the steps told them: read by a game after SceneGame::Update. A
    // pair is told once, when it begins, as a behaviour's OnCollisionEnter
    // and OnTriggerEnter are. Empty for a frame that took no step. A touch
    // whose object has gone since is left out. What a step costs for it is a
    // copy of its few began touches; the handles are found when this is asked.
    const std::vector<BodyTouch>& TouchesBegun();

    // The ray a behaviour's Scene::Raycast asks for: the one the editor picks
    // with, leaving out the entity whose behaviour is running. Public because
    // the table handed to behaviour modules reaches it: through the scene whose
    // behaviour is running, which is the only one a call can come from.
    // The questions a behaviour asks (GhostBehaviour.h's Scene), answered by
    // the physics world: `kind` 0 a ray, 1 a ball of `halfExtents.x`, 2 a
    // box. The asking entity is never met.
    bool CastForBehaviour(int kind, const glm::vec3& origin, const glm::vec3& halfExtents,
                          const glm::quat& rotation, const glm::vec3& direction, float maxDistance,
                          unsigned int layers, ghost::RayHit& outHit);
    int OverlapForBehaviour(bool isBox, const glm::vec3& center, const glm::vec3& halfExtents,
                            const glm::quat& rotation, unsigned int layers, std::vector<std::string>& outNames);
    unsigned int LayerMaskForBehaviour(const std::string& layerName) const;

    // The camera the Game view was last drawn through and the rectangle it was
    // drawn into, in window POINTS (GameViewport::panel*): what turns the
    // pointer into a place on the view and a ray into the world for
    // behaviours. Handed over by SceneGame after each Render; a view that is
    // not valid (the Scene view, or no camera) leaves the pointer off the view.
    void UsePointerView(const SceneViewMatrices& view, float panelX, float panelY, float panelWidth,
                        float panelHeight);

    // The pointer on the Game view, as fractions of it (0..1, left to right
    // and top to bottom). False — and both -1 — when it is off the view, there
    // is no view, or Input's gate is shut, which parks the pointer off it.
    bool PointerOnView(float& outX, float& outY) const;

    // The first entity with a Collider under the pointer, the asking entity
    // included (Scene::PointerOver): a ray through the pointer from the
    // camera, met as Raycast meets colliders.
    bool PointerOverForBehaviour(std::string& outName);

    // The Transform of the camera the Game view is drawn through (GameCamera).
    // False with none.
    bool GameCameraTransform(TransformComponent& outTransform);

    // Read access for the renderer (Stage 3b). Main thread only. Callers must
    // iterate a fresh view every frame and never cache entt::entity handles,
    // because ApplyScene() calls registry.clear() which recycles ids.
    entt::registry& GetRegistry() { return registry; }

private:
    // Physics / play-mode (Stage 4). The fixed-timestep accumulator decouples
    // the integration from the jumpy per-frame dt; each substep is the
    // behaviours, SceneBodies::SyncIn, the physics world's step and SyncOut.
    void StepPhysics(float deltaTime);
    // The world's bodies made to agree with the components (SceneBodies::
    // SyncIn), outside a step: after a scene is applied, and every frame a
    // stopped world is shown, so an edit's body is where the edit put it.
    void SyncBodies();
    // SceneBodies::SyncIn with this scene's settings, its meshes' corners and
    // its names: `stepSeconds` the step about to be taken, 0 for none.
    void SyncBodiesIn(float stepSeconds);
    // A PhysicsBodyComponent going, with its entity or alone: its body
    // leaves the world.
    void OnBodyComponentDestroyed(entt::registry& changedRegistry, entt::entity entity);
    // And a PhysicsCharacterComponent: its character leaves the world.
    void OnCharacterComponentDestroyed(entt::registry& changedRegistry, entt::entity entity);
    void OnRagdollComponentDestroyed(entt::registry& changedRegistry, entt::entity entity);
    // After the solver: each child body's own Transform worked back from where
    // the solver left it, and what hangs below each body the step moved
    // placed under it. A step that moved none places nothing (E98).
    void FollowMovedBodies(const std::vector<entt::entity>& moved);

    // Contacts. The pairs that began touching this substep are the ones that
    // did not touch the last, and each side's OnCollision is called once for
    // them — after the solver and outside every registry iteration, so a
    // callback that moves something is not moving it under a loop.
    // The step's touches told to the behaviours that ask (jolt-physics.md
    // D10): Enter for each that began, Stay for each that stood through it,
    // Exit for each that ended, to both entities of each.
    void DispatchCollisions();
    // `normal` runs out of `other`, towards `entity`.
    void CallCollision(entt::entity entity, entt::entity other, int callback, const glm::vec3& point,
                       const glm::vec3& normal, float speed);
    // What a behaviour's Rigidbody calls collected, applied as its callback
    // returns: the impulse into the velocity, the force and torque onto the
    // body for the next step, the move into the Transform.
    void ApplyBehaviourPhysics(entt::entity entity, RigidbodyComponent& rigidbody,
                               const ghost::Rigidbody& rigidbodyView);
    // Whether any behaviour of the world defines OnCollisionStay: without
    // one, the touches standing are not walked at all.
    bool hasStayBehaviour = false;

    // Behaviour instances, made from the module for every entity whose
    // behaviour it has, and destroyed through it before the registry is
    // cleared.
    void CreateBehaviourInstances();
    void DestroyBehaviourInstances();

    // One entity made from its spec: its name, transform, the components it
    // names and its game-made mesh if one is kept for it. Its behaviour's
    // instance is made by CreateBehaviourInstances, which the caller runs.
    entt::entity CreateEntity(const EntitySpec& entitySpec);

    // Destroying an entity, its behaviour through the module that made it
    // first, and its children's, and theirs, before it.
    void DestroyEntity(entt::entity entity);

    // Parents (TransformHierarchy.h). ResolveParents finds each child's parent
    // by the name it was given, after any change of which entities there are,
    // and cuts a child from a parent that is gone or that would close a loop.
    // PlaceChildren works out every child's world Transform from its parent's
    // and its own, parents first; PlaceChildrenOf only those below one entity,
    // after it alone has moved. A world with no children costs one empty view.
    void ResolveParents();
    void PlaceChildren();
    void PlaceChildrenOf(entt::entity parent);
    void PlaceChild(entt::entity child);
    // Whether `ancestor` is `entity` or above it.
    bool IsSelfOrAbove(entt::entity ancestor, entt::entity entity) const;
    // The entity's own Transform, wherever it is kept: the ParentComponent's
    // for a child, the TransformComponent for a root.
    TransformComponent& OwnTransform(entt::entity entity);
    // Every child of the entity, in the order they were linked.
    std::vector<entt::entity> ChildrenOf(entt::entity parent) const;
    // The index of children (childrenByParent) kept with each ParentComponent:
    // Link sets the child's parent and lists it under the parent, Unlink takes
    // it off the list and clears its parent, the component staying.
    void LinkChild(entt::entity child, entt::entity parent);
    void UnlinkChild(entt::entity child);

    // ObjectsVersion's step, for a made, destroyed, renamed or reparented
    // object.
    void NoteObjectsChanged();
    // Puts on the entity the game-made mesh its MeshRenderer draws: the
    // shared one it names, or else its own by its name; or takes off the
    // one it has when there is none.
    void PutMadeMesh(entt::entity entity);

    // A handle of this world for the entity, and the entity of a handle that
    // is still alive in it (entt::null otherwise).
    SceneObjectHandle HandleOf(entt::entity entity) const;
    entt::entity EntityOf(SceneObjectHandle handle) const;

    // The name index's bookkeeping (entitiesByName), for an entity made with
    // a name, and one that is going or giving its name up.
    void IndexName(const std::string& name, entt::entity entity);
    void UnindexName(const std::string& name, entt::entity entity);

    // Each behaviour's Update, once per substep, before physics.
    void RunBehaviours(float step);

    // An Animator's state made to match its component and its mesh: the rig
    // the mesh carries now, and the component's clip if it is not the one
    // playing (cut to, logged when the rig lacks it). Then its pose, false
    // with no rig. Every clip moved on by a frame of the run.
    void RefreshAnimator(entt::entity entity, AnimatorComponent& animator);
    bool PoseAnimator(entt::entity entity);
    void AdvanceAnimators(float deltaTime);
    // Every system with a motion (E116) moved on by a frame of the run; the
    // wind they share, and the seconds they have been moved.
    void MoveParticles(float deltaTime);
    // One system's: `perSecond` thrown at its object, and all of it moved on.
    void MoveSystem(entt::entity entity, float perSecond, float deltaTime);
    // The system a stopped world shows moving, by name, empty for none.
    std::string previewedParticles;
    ScreenWeather screenWeather;
    glm::vec3 particleWind = glm::vec3(0.0f);
    std::vector<ColorWave> colorWaves;
    float particleSeconds = 0.0f;
    // The Animator of a live handle's object, made to match its mesh, whose
    // rig a game may hold and write the joints of; null, with why, for a dead
    // handle, no Animator or no rig.
    AnimatorComponent* RiggedAnimatorOf(SceneObjectHandle handle, std::string& outProblem);

    // One call into a behaviour: the entity's components copied INTO a
    // ghost::Entity, the call, and what it may write copied back OUT and
    // checked on the way. A C++ exception out of the call is caught here,
    // logged with the entity's name, and turns that one instance off; its
    // writes from the failed call are dropped. False when it threw.
    bool InvokeBehaviour(entt::entity entity, BehaviourComponent& behaviour, const char* callbackName,
                         const std::function<void(ghost::Behaviour&, ghost::Entity&)>& call);

    // Before the registry, whose BehaviourComponents hold instances made from
    // it. The destructor destroys them itself; the order only means a
    // component never outlives what it would be destroyed through.
    BehaviourModule behaviourModule;
    entt::registry registry;

    // What the registry was built from, kept so it can be written back out.
    // There is no registry serializer by design (it would bake simulated state
    // into the saved scene), so the spec is the authored truth and every editor
    // edit is applied to it as well as to the entity.
    SceneSpec authoredScene;

    float physicsAccumulator = 0.0f;

    // Counts PlaceChildren's passes (ParentComponent::placedInPass).
    unsigned int placementPass = 0;

    // Every parent's children, linked (LinkChild), so placing what hangs
    // below a written entity walks only that; and the children whose parent
    // was not there when they were made, which ResolveParents looks for again.
    // Both emptied with the registry.
    std::unordered_map<entt::entity, std::vector<entt::entity>> childrenByParent;
    std::vector<entt::entity> waitingChildren;

    // This world's number, new with every ApplyScene, which a handle carries
    // (SceneObjectHandle), and ObjectsVersion's value.
    unsigned int worldGeneration = 0;
    unsigned long long objectsVersion = 0;

    // The entity whose behaviour is running, for the length of the call, and
    // entt::null otherwise: what Scene::Raycast leaves out, so a ray cast from
    // inside its own box finds what is beyond it rather than itself.
    entt::entity behaviourEntity = entt::null;

    // UsePointerView's camera and rectangle.
    SceneViewMatrices pointerView;
    float pointerPanelX = 0.0f;
    float pointerPanelY = 0.0f;
    float pointerPanelWidth = 0.0f;
    float pointerPanelHeight = 0.0f;

    // Every mesh a game has made, by the name of the object it is for, with
    // what goes on that entity: what ApplyScene puts back on each entity it
    // makes. The versions count up across every mesh this world has been given.
    std::map<std::string, GeneratedMeshComponent> generatedMeshes;
    unsigned long long nextGeneratedMeshVersion = 1;
    // Every mesh a game shares among objects, by the name they draw it by
    // (SetSharedMesh), versioned with the meshes above.
    std::map<std::string, GeneratedMeshComponent> sharedMeshes;

    // Every ground layer a game has laid, by the name of the object it lies
    // on: what ApplyScene puts back on each entity it makes.
    std::map<std::string, GroundLayerComponent> groundLayers;
    // The look of an object's GroundLayer component, or its absence, onto
    // the layer kept by its name (ground-layer-component.md D4, D5): the
    // layer there changed in place, or one laid with the default layout
    // (every chunk Full, Full past them), or one the engine laid taken away.
    // The kept map only: its caller puts the entity's component.
    void PutGroundLayerLook(const std::string& name, const std::optional<GroundLayerLook>& look);

    // Every heightfield a game has made, by the name of the object it is for.
    std::map<std::string, HeightfieldComponent> heightfields;

    // Every entity by its name, for FindEntity (sands-engine.md E5). Kept
    // where an entity is made, goes or is renamed — CreateEntity,
    // DestroyEntity, RenameAuthoredEntity and the clears — which are the only
    // places those happen. A name more than one entity has (a scene written
    // by hand) answers the last made, as the search through every entity
    // that this replaced did, and counts how many have it.
    struct NamedEntity
    {
        entt::entity entity = entt::null;
        int count = 0;
    };
    std::unordered_map<std::string, NamedEntity> entitiesByName;

    // The authored scene as Play found it. A spec, not a registry copy: the
    // registry is rebuilt from it on Stop, so no entt id or behaviour instance has to
    // survive the run — none could, since ids are recycled.
    SceneSpec sceneAtPlayStart;

    // The world's bodies as Jolt Physics steps them (PhysicsWorld.h,
    // jolt-physics.md): made again with every ApplyScene and kept in step with
    // the registry by SceneBodies. Last, and behind a pointer, so nothing of
    // Jolt's is in this header.
    std::unique_ptr<PhysicsWorld> physicsWorld;
    // True while the whole registry is cleared and the world with it: no
    // body is taken out of a world that is about to go.
    bool isWorldGoing = false;
    // The world's steps since it was made, and the bodies' true poses put
    // back where a frame was drawn between two steps (SceneBodies::
    // ShowBetween), with their children placed under them again.
    unsigned long long physicsStepNumber = 0;
    // The corners a hull or a mesh Collider is made of (SceneBodies::
    // PointsSource): the mesh its Collider names, or its MeshRenderer's, a
    // file's or one the game made, three corners a triangle. Kept by their
    // key, so a mesh is walked once however many objects collide as it.
    bool ColliderPoints(entt::entity entity, const ColliderComponent& collider,
                        std::shared_ptr<const std::vector<glm::vec3>>& outPoints, std::uint64_t& outKey);
    std::unordered_map<std::uint64_t, std::shared_ptr<const std::vector<glm::vec3>>> colliderPoints;
    void RestoreSimulatedBodies();

    // The ground tiles a game handed over (AddGroundTile), by the number of
    // the body each is in this world, which is its handle's: gone with the
    // world.
    // Each with its samples, kept so a rectangle written is taken in with
    // the samples round it (the world takes whole blocks of them).
    struct GroundTile
    {
        GroundTileSpec spec;
        std::vector<std::uint16_t> samples;
    };
    std::unordered_map<std::uint64_t, GroundTile> groundTiles;
    // HoldBodies' word.
    bool areBodiesHeld = false;
    // The entities the step just taken moved (FollowMovedBodies), kept
    // between steps for its room alone.
    std::vector<entt::entity> movedBodies;
    // The forces and torques a game gave for the next Step's steps
    // (AddForce, AddTorque), dropped when it returns.
    struct BodyPush
    {
        entt::entity entity = entt::null;
        glm::vec3 force = glm::vec3(0.0f);
        glm::vec3 torque = glm::vec3(0.0f);
    };
    std::vector<BodyPush> bodyPushes;
    void ApplyBodyPushes();
    // The touches the last Step's steps began, as the world told them, and
    // the same as handles once a game has asked (TouchesBegun).
    struct BegunTouch
    {
        std::uint64_t firstBody = 0;
        std::uint64_t secondBody = 0;
        std::uint64_t firstOwner = 0;
        std::uint64_t secondOwner = 0;
        glm::vec3 point = glm::vec3(0.0f);
        glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
        float speed = 0.0f;
        bool isTrigger = false;
    };
    std::vector<BegunTouch> begunTouches;
    std::vector<BodyTouch> touchesBegun;
    bool areTouchesFound = false;
    // The body of a handle's object in the world, 0 for none: its own, or
    // the one its character is met as.
    std::uint64_t BodyOf(SceneObjectHandle handle) const;
    // What a body of the world is to a game: its object's handle, or its
    // ground tile's. False for one that is neither any more.
    bool NameBody(std::uint64_t body, std::uint64_t owner, SceneObjectHandle& outObject,
                  GroundTileHandle& outTile) const;
};
