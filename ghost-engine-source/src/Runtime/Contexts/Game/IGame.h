#pragma once

// A game hosted by the editor — the one shape everything in the viewport has.
//
// Every project's game is one, made by the project's own module. Most are a
// SceneGame — the engine's world of entities read from scene.json, physics, the
// renderer and per-entity behaviours from the module — and a game such as
// CitiesGame owns its own world, its own systems and its own renderer. Either
// way the editor only lends it a window, a viewport rectangle and a clock;
// its screens are objects of its own (game-ui.md D1). GameHost runs exactly
// one at a time, and the
// editor draws the same bar around whichever it holds: Home, the Scene/Game
// toggle, the project's title, Play/Stop and Export, in that order and always.
// Nothing here is asked what the editor should offer, and nothing here is asked
// what the frame around the game should look like either: the viewport's shape
// is the editor's own default, the same for every project that opens in it.
//
// Everything declared here is called on the MAIN thread, inside the editor's
// frame, and may therefore touch GL. The two render hooks are called from
// EditorUIProjectScene::DrawGamePanel, inside the editor's GUI frame.

#include "Contexts/Game/GameGizmos.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/GhostApi.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

// The slice of the window a hosted game is shown in, in both coordinate systems
// the frame uses. Handing over both is deliberate: the 3D pass needs the
// framebuffer rectangle glViewport/glScissor expect, and the pointer and the
// editor's GUI are in window points, and deriving one from the other at every
// call site is how the two drift apart.
struct GameViewport
{
    // Framebuffer PIXELS, bottom-left origin (the glViewport/glScissor convention).
    //
    // In IGame::Render these describe the TARGET the pass is drawn into, not the
    // window: GameHost draws every game into a multisampled framebuffer of its
    // own, the size of the viewport, so X and Y are zero there and the width and
    // height are the target's. Everywhere else — what the editor hands GameHost
    // — they are where that target lands in the window.
    int framebufferX = 0;
    int framebufferY = 0;
    int framebufferWidth = 0;
    int framebufferHeight = 0;

    // The same rectangle in window POINTS, top-left origin, as Input's mouse is.
    float panelX = 0.0f;
    float panelY = 0.0f;
    float panelWidth = 0.0f;
    float panelHeight = 0.0f;
};

// Which of the two views the viewport is showing. Every game has both, and the
// editor's toggle switches between them for all of them alike: the Game view is
// the game's own — its camera, its framing, what a player would see — and the
// Scene view is the editor's, the same world looked at from wherever the editor
// camera has been flown.
enum class GameView
{
    Scene,
    Game
};

// The editor's camera for the Scene view, as the two points a view matrix is
// built from. Up is world +Y by contract, so there is nothing else to agree on.
//
// The editor drives this and every game is drawn through it, which is what makes
// the Scene view mean the same thing in all of them. A game reads it only for
// GameView::Scene; in the Game view it uses its own camera and ignores this.
struct SceneCamera
{
    glm::vec3 eyePosition = glm::vec3(0.0f);
    glm::vec3 focusPoint = glm::vec3(0.0f);
    // Which way is up on screen, for the view's lookAt. The world's up but for
    // a view snapped straight down or up Y (EditorCamera::UpDirection), where
    // the world's up is the line of sight and cannot say.
    glm::vec3 upDirection = glm::vec3(0.0f, 1.0f, 0.0f);

    // The projection that view is drawn with. It lives here rather than in each
    // game's renderer because the editor builds its picking ray from these same
    // numbers: a game that projected the Scene view its own way would be
    // selected by a ray that does not match the picture the user clicked on.
    float verticalFovDegrees = World::CameraFovDegrees;
    float nearPlane = World::CameraNear;
    float farPlane = World::CameraFar;
};

// Where the editor is pointing in the Scene view, in world space. Built by
// GameHost from the pointer and the camera above, so a game is handed the
// question rather than the trigonometry.
struct SceneRay
{
    glm::vec3 origin = glm::vec3(0.0f);
    // Unit length.
    glm::vec3 direction = glm::vec3(0.0f, 0.0f, -1.0f);
};

// An object's placement: where it is, how it is turned, and how big it is.
//
// The rotation is a unit quaternion, no turn by default, so a game that never
// turns anything need not set it. Whatever an editor edit did not change is
// handed back as it was read: the editor writes the whole of this, and a Move
// of a turned object must not straighten it.
//
// Scale is a HALF-EXTENT along the object's own axes, the way every other
// reader of a transform in this engine treats it — and the box
// a Collider with no size of its own collides as.
struct ObjectTransform
{
    glm::vec3 position = glm::vec3(0.0f);
    // glm takes w first: this is no turn.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 scale = glm::vec3(1.0f);
};

// One value of an object's component, as the inspector shows and edits it.
// The game says what kind of value it is and the editor draws the matching
// control: a number field, a text field, a switch, a button that steps through
// `choices`, a colour (ColorField: a swatch that opens the picker card, which
// holds the hex), or text that is shown and not edited. A Color field's value
// is its hex in `text`, "#RRGGBB", or "" for none where the game allows it. A ReadOnly field still
// carries its whole value in `text` — the Behaviour's source, shown as a line
// count — so that writing a component back (an undo) puts it back as it was.
struct ComponentField
{
    enum class Kind
    {
        Number,
        Text,
        Toggle,
        Choice,
        Color,
        ReadOnly
    };

    std::string name;
    Kind kind = Kind::Number;
    float number = 0.0f;
    std::string text;
    bool toggle = false;
    std::vector<std::string> choices;
    // The group the Inspector folds it in, empty for none: a card with many
    // rows (a GroundLayer's, ground-layer-component.md D9) shows its first
    // group open and the rest folded.
    std::string group;
    // The range a number takes, where the game knows one (a GroundLayer's,
    // its Problem's bounds): least to most, and above least alone when
    // isAboveLeast (a width of "more than nothing"). Unbounded by default.
    // The Inspector writes no typed number outside it, and set_component_field
    // refuses one, saying the range.
    float least = -std::numeric_limits<float>::infinity();
    float most = std::numeric_limits<float>::infinity();
    bool isAboveLeast = false;

    bool HasRange() const { return std::isfinite(least) || std::isfinite(most); }
    bool IsInRange(float value) const
    {
        return std::isfinite(value) && (isAboveLeast ? value > least : value >= least) && value <= most;
    }
};

// One component of an object beside its transform, which has fields of its
// own (ReadTransform): its type, and its fields in the order to show them.
struct ObjectComponent
{
    std::string type;
    std::vector<ComponentField> fields;
};

// A joint of an object's rig held on a point in the world, and one written
// over its clip (inverse-kinematics.md M3), as the reach_joint and write_joint
// commands ask for them and read_animator lists them: SceneService's
// JointReach and JointWrite with the joint's name. A reach turns the end
// joint's parent and grandparent, or the middle and root joints it names
// (which read_animator fills in as the rig names them); a write's turn is in
// the joint's parent's space, added after the clip's when `isAdded`.
struct ObjectJointReach
{
    std::string joint;
    glm::vec3 target = glm::vec3(0.0f);
    bool hasRotation = false;
    // glm takes w first: this is no turn.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    bool hasPole = false;
    glm::vec3 pole = glm::vec3(0.0f);
    float weight = 1.0f;
    std::string middleJoint;
    std::string rootJoint;
};

struct ObjectJointWrite
{
    std::string joint;
    bool hasRotation = false;
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    bool isAdded = false;
    bool hasScale = false;
    glm::vec3 scale = glm::vec3(1.0f);
    // Linear, times the material's own colour, on what the joint carries.
    bool hasTint = false;
    glm::vec3 tint = glm::vec3(1.0f);
    float weight = 1.0f;
};

// A joint hung on a spring, as the spring_joint command asks for it and
// read_animator lists it: SceneService's JointSpring with the joint's name, and
// how far along the joint's own axes it is from where the pose has it.
struct ObjectJointSpring
{
    std::string joint;
    float swingsPerSecond = 2.5f;
    float damping = 0.3f;
    float share = 1.0f;
    glm::vec3 reach = glm::vec3(0.03f);
    glm::vec3 tip = glm::vec3(0.0f);
    glm::vec3 offset = glm::vec3(0.0f);
};

// What an object's Animator plays (skeletal-animation.md M5): the clip as
// last asked and whether its mesh's rig has it, the seconds into it and its
// length, its speed and looping, whether it ended and whether a fade is under
// way; every clip and joint (the rig's nodes) its mesh has, by name; and the
// joints held, written over the clip and hung on springs, in the order they
// were set.
struct ObjectAnimator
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
    std::vector<ObjectJointReach> reaches;
    std::vector<ObjectJointWrite> writes;
    std::vector<ObjectJointSpring> springs;
};

// The box around an object, for the editor to outline: its centre, its
// half-extents along its OWN axes, and how those axes are turned. No turn by
// default, so a game whose boxes stand straight need not set the rotation and
// is outlined exactly as before rotations existed.
struct ObjectBounds
{
    glm::vec3 center = glm::vec3(0.0f);
    glm::vec3 halfExtents = glm::vec3(0.0f);
    // glm takes w first: this is no turn.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    // What stands inside the box, for a collider's outline
    // (ReadColliderBounds): the box itself, the ball of its largest half
    // extent, or a capsule along its own Y, as wide as the larger of its X
    // and Z. Bounds of anything else are a box.
    enum class Shape
    {
        Box,
        Sphere,
        Capsule,
        Cylinder
    };
    Shape shape = Shape::Box;
};

// A camera an object carries, for the editor to outline in the Scene view: where
// it stands, how it is turned — it looks down its own -Z with its own +Y up —
// and how wide it sees. Its aspect is the Game view's (GameViewAspectWidth:
// Height), the same for every game, so it is not asked.
struct ObjectCamera
{
    glm::vec3 position = glm::vec3(0.0f);
    // glm takes w first: this is no turn.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    float verticalFovDegrees = World::CameraFovDegrees;
    // Whether the Game view is drawn through it, rather than through another.
    bool isRendering = false;
};

// What the Scene view opens on: a point to look at, and the radius around it
// worth fitting in the panel. The editor camera is a turntable with no idea how
// big anything is, so without this it opens at the same distance over a stage
// four metres across and a city two hundred metres across, and the second one
// starts with the camera's nose in the ground.
//
// The default is the engine scene's stage. Asked after Load(), so a game that
// sizes itself from what it read answers with what it actually built.
struct SceneFraming
{
    glm::vec3 focusPoint = glm::vec3(0.0f, World::CameraFrameCenterY, 0.0f);
    float radius = World::CameraFrameRadius;
};

// What the editor is showing this frame. Handed to the game's step as well as
// its draw, because which view is live decides more than what a frame looks
// like: a game must not spend the wheel on its own camera while the editor is
// spending it on the Scene view's.
struct GameFrame
{
    GameView view = GameView::Scene;
    SceneCamera sceneCamera;

    // Whether the game is running. A stopped game is still stepped and still
    // drawn, so a project opens on its world and Stop puts that world back on
    // screen — but it is handed no input, its HUD answers to nothing, and
    // nothing that counts as the game happening should happen: the AI scene
    // holds its physics, a city holds its traffic. Play is what brings it to
    // life, the way it does in Unity, and Stop undoes the run.
    bool isPlaying = false;

    // Whether the game's UI layer is drawn apart, after its picture is made
    // larger to the window, at the window's own pixels (graphics-quality.md
    // M2): the host sets it where the picture is drawn smaller than it is
    // shown (a render scale under 1). A game that keeps it draws no UI layer
    // in Render and draws it in RenderUiLayer instead.
    bool isUiLayerDeferred = false;

    // Whether something of the host's still lies over the game's picture: a
    // player's splash, behind which the run has begun and is stepped and
    // drawn until its first picture is whole. Nobody sees or plays it yet, so
    // what should begin with it, its music, waits for this to be false.
    // Never in the editor.
    bool isCovered = false;
};

// How the editor shapes the viewport for the running game. Which shape each
// view gets is settled below, once, for every game alike.
enum class ViewportShape
{
    // The whole column, square to the edges — a workspace meant to be worked in,
    // which is what the Scene view is whatever is running in it.
    Column,
    // A 16:9 screen (GameViewAspectWidth:Height), inset on a rounded surface with a frame.
    // What the Game view is whatever is running in it.
    Frame
};

// Width over height of the framed Game view, for the editor's panel and a
// player's window alike, so a scene is framed the same in both.
constexpr float GameViewAspectWidth = 16.0f;
constexpr float GameViewAspectHeight = 9.0f;

// The shape a view is given unless the game running in it says otherwise, which
// none does. Free rather than living only inside IGame::Shape so that whoever
// draws the frame can ask about a game that has not been loaded yet and get the
// frame the loaded one will want, instead of the viewport changing shape under a
// project switch.
inline ViewportShape DefaultViewportShape(GameView view)
{
    return (view == GameView::Game) ? ViewportShape::Frame : ViewportShape::Column;
}

// One command a game offers beside the editor's (IGame::ListCommands), which
// GameHost registers as "game_" + name. The name is ^[a-z][a-z0-9_]{0,58}$, so
// the whole is a command and a tool name; the description is what a model reads
// to choose it, as an editor command's is; the schema is a JSON Schema object as
// text, {"type":"object","properties":{..},"required":[..]}, or empty for a
// command that takes no arguments.
struct GameCommand
{
    std::string name;
    std::string description;
    std::string inputSchemaJson;
    // It changes nothing: served while another agent holds the lock, and not
    // logged.
    bool readsOnly = false;
};

// GHOST_API: a module derives from this, so on Windows its vtable and inline
// defaults come from the runtime's image (GhostApi.h).
class GHOST_API IGame
{
public:
    virtual ~IGame() = default;

    // Shown wherever the editor names the running game.
    virtual const char* Name() const = 0;

    // What shape to give the viewport for the view being shown. The answer is
    // the editor's, not the game's, and it is the same for every project: the
    // Game view is a 16:9 frame and the Scene view is the whole column. A
    // project that framed its viewport differently from the others looked like a
    // different editor, which is the thing this default replaced.
    //
    // It stays virtual because a game the 16:9 aspect would letterbox is a real
    // case and this is where it would be answered. Nothing overrides it today.
    virtual ViewportShape Shape(GameView view) const { return DefaultViewportShape(view); }

    // Where to point the Scene view's camera when this game is opened.
    virtual SceneFraming Framing() const { return SceneFraming(); }

    // ---- Authoring, asked only for the Scene view -------------------------
    //
    // The editor has to change a world it does not own: the AI scene's entities
    // live in SceneService, a city's live inside the city. So it asks. The
    // defaults below answer "there is nothing here", which is a true answer for
    // a game that has not implemented any of this — its inspector is empty, the
    // same way its HUD is empty in the Scene view. It is not a different editor.
    //
    // An object is addressed by NAME, not by a handle the editor caches.
    // Applying a scene calls registry.clear() and entt recycles ids, so a
    // remembered entity is a dangling selection by the next AI reply; a name
    // survives because the AI scene's own play snapshot is keyed by one.
    // A game whose objects have no names of their own is free to make them up,
    // as long as the same object answers to the same string for as long as it
    // exists.

    // What the ray hits first, if anything. What answers is the game's to say:
    // the scene answers with what is seen there, or an empty marker in front of
    // it, and with dust or an invisible wall only where nothing else is
    // (ScenePicking::Raycast).
    virtual bool Pick(const SceneRay& ray, std::string& outName) const { return false; }

    // The box around an object, turned as the object is, for the editor to
    // outline it with: a turned plank is outlined along its own edges, not by
    // the larger box that stands straight around it.
    virtual bool ReadBounds(const std::string& name, ObjectBounds& outBounds) const { return false; }

    // The box around what the game's physics takes the object to be, for the
    // editor's collider outlines. The object's bounds unless the game says
    // otherwise, which is right for a game whose bodies are the boxes it draws;
    // one whose solver sees something else — a sphere of the object's largest
    // half-extent, or a box it does not turn — answers with that.
    // An object's Animator (skeletal-animation.md M5), for the play_clip and
    // read_animator commands: a clip played from its start over a fade, in the
    // run's world only, false with why (no such object, no Animator, no such
    // clip); what it plays; and a joint's place in the world. The defaults
    // answer that the game plays no clips.
    virtual bool PlayClip(const std::string& name, const std::string& clip, float fadeSeconds, float speed, bool loop,
                          std::string& outProblem)
    {
        outProblem = "This game plays no clips.";
        return false;
    }
    virtual bool ReadAnimator(const std::string& name, ObjectAnimator& outAnimator) const { return false; }
    virtual bool ReadJoint(const std::string& name, const std::string& joint, ObjectTransform& outTransform) const
    {
        return false;
    }
    // Its joints held on points and written over its clip
    // (inverse-kinematics.md M3), for the reach_joint, write_joint and
    // clear_joints commands: kept until set again or cleared, in the run's
    // world only; false with why (no such object, no Animator, no rig, no
    // such joint, a chain that is not one). Clearing no joints by name clears
    // every one. The defaults answer that the game holds no joints.
    virtual bool ReachJoint(const std::string& name, const ObjectJointReach& reach, std::string& outProblem)
    {
        outProblem = "This game holds no joints.";
        return false;
    }
    virtual bool WriteJoint(const std::string& name, const ObjectJointWrite& write, std::string& outProblem)
    {
        outProblem = "This game writes no joints.";
        return false;
    }
    virtual bool ClearJoints(const std::string& name, const std::vector<std::string>& joints, std::string& outProblem)
    {
        outProblem = "This game holds no joints.";
        return false;
    }
    // A joint of it hung on a spring, and let go again (every one for an empty
    // name), for the spring_joint command.
    virtual bool SpringJoint(const std::string& name, const ObjectJointSpring& spring, std::string& outProblem)
    {
        outProblem = "This game hangs no joints on springs.";
        return false;
    }
    virtual bool ClearSprings(const std::string& name, const std::string& joint, std::string& outProblem)
    {
        outProblem = "This game hangs no joints on springs.";
        return false;
    }

    virtual bool ReadColliderBounds(const std::string& name, ObjectBounds& outBounds) const
    {
        return ReadBounds(name, outBounds);
    }

    // The camera the object carries, if it carries one. The editor outlines
    // every object that answers, selected or not, because a camera has nothing
    // of its own to draw and is otherwise invisible in the Scene view.
    virtual bool ReadCamera(const std::string& name, ObjectCamera& outCamera) const { return false; }

    // The object's placement in the WORLD, and putting a new one back: what a
    // gizmo drag, a focus and /objects work in. Write runs on the main thread
    // inside the frame like everything else here; an object that has a parent
    // keeps it, its own Transform worked out again to land where it was put.
    virtual bool ReadTransform(const std::string& name, ObjectTransform& outTransform) const { return false; }
    virtual void WriteTransform(const std::string& name, const ObjectTransform& transform) {}

    // The object's own Transform, in its parent's space when it has one
    // (scene-objects.md M1), as Unity's inspector shows localPosition: what the
    // inspector's fields read and write. A game whose objects have no parents
    // answers with the world's, which is the same thing.
    virtual bool ReadLocalTransform(const std::string& name, ObjectTransform& outTransform) const
    {
        return ReadTransform(name, outTransform);
    }
    virtual void WriteLocalTransform(const std::string& name, const ObjectTransform& transform)
    {
        WriteTransform(name, transform);
    }

    // Everything selectable, in whatever order the game keeps it. For the list
    // the editor draws beside the inspector — a thing hidden behind another one
    // is otherwise unselectable.
    virtual void ListObjects(std::vector<std::string>& outNames) const {}

    // The object's parent, for the Hierarchy to draw it under: false for a
    // root, and for every object of a game without parents.
    virtual bool ReadParent(const std::string& name, std::string& outParent) const { return false; }

    // Whether the object is the run's alone — one the game made while it
    // runs, from its own state, which no scene names and nothing saves — as
    // Unity lists a GameObject instantiated during Play (scene-objects.md M2).
    // The Hierarchy lists it dimmed.
    virtual bool IsRunObject(const std::string& name) const { return false; }

    // A number that changes whenever an object is made, destroyed, renamed or
    // given another parent, and is never one this game or another had before:
    // the Hierarchy reads the list again only when it changes. 0 for a game
    // that cannot say, whose list is read every frame.
    virtual unsigned long long ObjectsVersion() const { return 0; }

    // Makes the object a child of `parent`, or a root for an empty one,
    // keeping where it is in the world, as Unity's SetParent does: the
    // Hierarchy's drag and set_parent, and their undo. False, saying why in
    // `outProblem`, for a parent that is the object or below it, or a game
    // whose objects have no parents. Like WriteTransform, it lands on the world
    // whether or not a run is on, and the editor persists it only when none is.
    virtual bool SetParent(const std::string& name, const std::string& parent, std::string& outProblem)
    {
        outProblem = "This game's objects have no parents.";
        return false;
    }

    // Whether the object's name is the user's to change, and changing it — the
    // inspector's title, and its undo. A name is how the editor addresses an
    // object, so a new one that is empty or another object's is refused, and
    // false is answered when nothing was renamed. Like WriteTransform, a rename
    // lands on the world whether or not a run is on, and the editor persists it
    // only when none is. A game whose objects are named for it answers false.
    virtual bool CanRename(const std::string& name) const { return false; }
    virtual bool RenameObject(const std::string& name, const std::string& newName) { return false; }

    // Whether the object is the user's to delete, deleting it, and putting it
    // back — the editor's Delete key and its undo. Deleting hands back, in
    // `outRestore`, what RestoreObject needs to make the same object again at
    // the same place in the game's order; only the game reads it. Like
    // WriteTransform, a delete lands on the world whether or not a run is on,
    // and the editor persists it only when none is. A game whose objects are
    // made for it answers false.
    virtual bool CanDeleteObject(const std::string& name) const { return false; }
    virtual bool DeleteObject(const std::string& name, std::string& outRestore) { return false; }
    virtual bool RestoreObject(const std::string& restore) { return false; }

    // Making an object, and copying one — the editor's create_object,
    // duplicate_object and the Hierarchy menu (agent-tools.md M4). CreateObject
    // takes one object in the scene file's own shape ({"name", "components"}),
    // so a command and a file never disagree on what an object is; a copy is
    // the object as it stands, put right after it in the game's order. A name
    // already taken gets " (1)", " (2)", ... and the name that landed comes back
    // in `outName`; a false answer says why in `outProblem`. Undone through
    // DeleteObject. Like WriteTransform, it lands on the world whether or not a
    // run is on, and the editor persists it only when none is. A game whose
    // objects are made for it answers false.
    virtual bool CreateObject(const std::string& objectJson, std::string& outName, std::string& outProblem)
    {
        outProblem = "This game makes its own objects.";
        return false;
    }
    virtual bool DuplicateObject(const std::string& name, std::string& outName, std::string& outProblem)
    {
        outProblem = "This game makes its own objects.";
        return false;
    }

    // An object shown to be looked at, never kept (modelling-pipeline.md M3 b):
    // read as CreateObject reads one, but made in the run's world alone, as an
    // object a run spawns is — listed (dimmed, IsRunObject), drawn in the
    // scene's light, never in the authored scene, so never saved, and gone
    // with the next load or Stop. It is no edit: no undo step, nothing
    // written. A name already taken gets " (1)" as CreateObject's does; a
    // parent it names may be a shown object. HideObject takes a shown object
    // away, its children with it, and is false for a name that is not one.
    virtual bool ShowObject(const std::string& objectJson, std::string& outName, std::string& outProblem)
    {
        outProblem = "This game makes its own objects.";
        return false;
    }
    virtual bool HideObject(const std::string& name) { return false; }

    // The object's components beside its transform, for the inspector to draw
    // a section of each (components.md D5). A game with none answers false, and
    // its inspector shows the transform alone.
    virtual bool ReadComponents(const std::string& name, std::vector<ObjectComponent>& outComponents) const
    {
        return false;
    }

    // The component types the object could be given and has not got, for the
    // inspector's Add Component menu.
    virtual std::vector<std::string> AddableComponents(const std::string& name) const
    {
        return {};
    }

    // Writing one component's fields back (an inspector edit, an undo), giving
    // the object a component with its defaults, and taking one away. A value
    // the game cannot use is refused and the old one kept; false when nothing
    // was written. Like WriteTransform, an edit lands on the world whether or
    // not a run is on, and the editor persists it only when none is.
    virtual bool WriteComponent(const std::string& name, const ObjectComponent& component) { return false; }
    virtual bool AddComponent(const std::string& name, const std::string& type) { return false; }
    virtual bool RemoveComponent(const std::string& name, const std::string& type) { return false; }

    // The scene's own settings, which belong to no object — its sky, how it is
    // lit — as fields the way a component's are, for the editor's settings popup. A game
    // with none answers false, and the popup offers nothing. Writing them back
    // keeps any value the game cannot use, as WriteComponent does, and lands on
    // the world whether or not a run is on; the editor persists it only when
    // none is.
    virtual bool ReadEnvironment(std::vector<ComponentField>& outFields) const { return false; }

    // Whether the picture the game drew last asks to have frames made between
    // it and the next (photoreal.md M7b, a player's frame interpolation), and
    // the camera it was drawn through, its view and projection as GL takes
    // them. A game that answers false is shown as it draws, a frame a frame.
    virtual bool ReadInterpolatedCamera(glm::mat4& outView, glm::mat4& outProjection) const { return false; }
    virtual bool WriteEnvironment(const std::vector<ComponentField>& fields) { return false; }

    // ---- The game's own commands ------------------------------------------
    //
    // What a game offers agents beside the editor's commands (editor-commands.md,
    // "A game's own commands"). GameHost asks once the game has loaded, registers
    // each as `game_<name>` — run like any other command, from /command, MCP and
    // the palette — and drops them before the game goes, in the editor and in a
    // player alike. Text crosses here rather than JSON values, so the module and
    // the runtime share no library type in a signature; the SDK's nlohmann reads
    // and writes it on the game's side.

    // The game's commands. Asked once, after Load. None by default.
    virtual void ListCommands(std::vector<GameCommand>& outCommands) const {}

    // Runs one, by the name it listed (without "game_"), with its arguments as
    // a JSON object in text, already checked against its schema. True when it
    // did it, with a sentence saying so in `outMessage`; false with why it could
    // not. `outDataJson` is a JSON object as text — the numbers an agent checks
    // the answer by — or empty. Main thread, at the start of a frame, like every
    // command.
    virtual bool RunCommand(const std::string& name, const std::string& argumentsJson, std::string& outMessage,
                            std::string& outDataJson)
    {
        outMessage = "This game has no commands.";
        return false;
    }

    // Called once when the game becomes active, with the GL context current and
    // the project's own directory to build itself from. Build GL resources here
    // rather than in the constructor: a game is constructed by whoever hands it
    // to GameHost, which is not a GL moment.
    //
    // The directory is where this game keeps whatever it needs beside the
    // project's other files — a SceneGame reads its scene.json there, Cities
    // its city.json.
    virtual void Load(const std::string& projectDirectory) {}

    // The rest of a load that does not fit in one frame (game-loads-aside.md
    // D1): asked right after Load and then once a frame, before anything else
    // of the game's, until it answers true. Until then the game is LOADING:
    // GameHost neither updates nor draws it, the editor's views say "No
    // view", its commands are not registered, and the editor goes on drawing
    // its own frames. So a game whose world takes seconds to make starts that
    // work on threads of its own in Load, and here checks whether it is done
    // without waiting (`wait_for(0)`), doing what is left on the main thread
    // a piece a frame. Leaving the project, Play and a player's run finish a
    // load at once, calling this until it answers true, so Save, Snapshot
    // and Unload only ever meet a game that has loaded. A game made in one
    // frame answers true, which the default does.
    virtual bool ContinueLoading() { return true; }

    // Where this game keeps its saves (sands-engine.md E7): a folder of its
    // own, made before this is called, which GameHost hands over just before
    // Load. A player's is in the game's own data folder, named for its title
    // ("<title>-dev" for a development export's, E7a), and there the one of the
    // Steam account that plays; the editor's Play has one of the editor's own,
    // kept from one Play to the next. Never the project's directory: what a
    // player does is not what the project is (the game's D8).
    // SaveFiles.h writes into it without ever leaving a file half written.
    virtual void UseSaveDirectory(const std::string& saveDirectory) {}

    // Write whatever changed back into the project's files: the game's own,
    // which the editor never reads or writes (every-project-native.md). Called
    // by GameHost just before Unload(), which is to say on the way Home, at
    // shutdown and before a rebuilt game replaces this one, and by the editor
    // after every authoring edit (GameHost::SaveActiveGame), so an edit is on
    // disk before anything else can read the file. A game with nothing
    // changed since it loaded or last saved writes nothing: a file someone
    // else rewrote meanwhile — an agent — is not overwritten with what
    // this game loaded before it.
    virtual void Save(const std::string& projectDirectory) {}

    // Hold on to everything Stop will have to put back, and put it back.
    // GameHost calls these when it starts and ends an undoable run, so a run is
    // something that can be watched and undone rather than something that
    // happens to the project. A player's run is not undoable and gets neither.
    //
    // A game keeps the snapshot itself, in whatever form it already serializes
    // in — there is no one form, and asking for a string would mean the AI scene
    // inventing a registry serializer it deliberately does not have.
    virtual void Snapshot() {}
    virtual void Restore() {}

    // The game phase of the frame, once per frame with the frame's delta in
    // seconds. This is the only place the viewport's world advances: a game that
    // is not active is not stepped at all.
    virtual void Update(float deltaTime, const GameFrame& frame) {}

    // A stopped game's object, selected in the Scene view, shown moving where it
    // only moves in a run: a particle system with a motion, which throws its
    // puffs while it is looked at, so its numbers are set on what they do
    // (sands-engine.md E116). Called once a frame while the game is stopped,
    // with an empty name for nothing; what the last one showed is put away when
    // the name changes. True while there is something moving to draw.
    virtual bool PreviewObject(const std::string& name, float deltaTime) { return false; }

    // A second update pass, after every system has had its Update. Work that has
    // to see the settled state of the frame goes here — rebuilding geometry from
    // what the tools just changed, most of all.
    virtual void LateUpdate() {}

    // The 3D pass, through the given view. GameHost has already bound its own
    // multisampled target the size of the viewport, set the viewport and the
    // scissor to all of it, and cleared its depth and its colour — to whatever the
    // editor draws behind the viewport, so an undrawn sky shows what it always
    // did. The viewport handed here is the target's: (0, 0) and its size.
    // GameHost resolves the target into the window afterwards and restores the
    // window's state, so this should draw and nothing else; whatever GL state
    // it leaves lands on the target, never on the window's frame. A game's
    // screens are objects it draws here too (game-ui.md D1): nothing of a
    // game's is drawn over its picture afterwards.
    //
    // The frame's camera is the editor's, and is what GameView::Scene means: a
    // game that ignores it in that view is not showing the editor's Scene view,
    // it is showing its own with another name.
    virtual void Render(const GameViewport& viewport, const GameFrame& frame) {}

    // The UI layer Render left out under GameFrame::isUiLayerDeferred, drawn
    // into the framebuffer bound, in the rectangle `viewport` names in its
    // pixels: once into the window at its own size, and once into the
    // picture at the picture's, for what reads the picture back (a
    // screenshot, a recording). Nothing by default.
    virtual void RenderUiLayer(const GameViewport& viewport) {}

    // The game's gizmos (sands-engine.md E53): lines over its world that show
    // what is not drawn, as Unity's OnDrawGizmos does — a game's own data,
    // its regions, what its systems are working on. Called right after Render
    // with the same frame, and only while gizmos are on for the view being
    // drawn (the editor's Gizmos button, set_gizmos: on in the Scene view and
    // off in the Game view until asked); `gizmos` is empty. The editor draws
    // what is added over the picture, faint where the world stands in front.
    // None by default.
    virtual void DrawGizmos(GameGizmos& gizmos, const GameFrame& frame) {}

    // The camera the last Render drew the world through, its view and
    // projection as GL takes them, whichever view it was: what the gizmos
    // are drawn through in the Game view. A game that answers false has none
    // drawn there.
    virtual bool ReadDrawnCamera(glm::mat4& outView, glm::mat4& outProjection) const { return false; }

    // What the Game view says in words where it has no picture to show, as
    // "No camera" for a scene with none; empty when it has one. The editor
    // draws it over its Game view (game-ui.md M4); a player shows nothing.
    virtual std::string GameViewNotice() const { return std::string(); }

    // Called when the game stops being active, with the GL context current.
    // Release every GL object taken in Load().
    virtual void Unload() {}
};
