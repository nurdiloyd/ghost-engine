#pragma once
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/Animation.h"
#include "Infrastructure/GeneratedMesh.h"
#include "Infrastructure/MeshLod.h"
#include "Infrastructure/Particles.h"
#include "Infrastructure/Rotation.h"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

// The pure data structures that the AI will generate and the engine will process.
// Note how there is NO logic in these structs.

struct NameComponent {
    std::string name = "Unknown";
};

// An object of the run's world only (SceneService::SpawnObject), which no
// scene names: never saved, gone with the next ApplyScene, and listed as the
// run's in the Hierarchy (scene-objects.md M2).
struct SpawnedComponent {
};

// Where an entity is, how it is turned, and how big it is. The scale is a
// HALF-EXTENT along the entity's own axes, so it is applied before the turn:
// scaleX is half the width of a box however it has been turned.
struct TransformComponent {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    // A unit quaternion (Rotation.h); no turn by default.
    Rotation rotation;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float scaleZ = 1.0f;
};

// An object is a name and a Transform, always; everything else is a component
// it has or has not, as in Unity (components.md). A component that is absent is
// absent: an object with no MeshRendererComponent is not drawn, one with no
// ColliderComponent touches nothing, one with no RigidbodyComponent is never
// moved by the solver.

// What the object looks like: the mesh and its material. Unity's MeshFilter and
// MeshRenderer in one, because nothing here has one without the other.
struct MeshRendererComponent {
    std::string meshName = "cube.obj";
    std::string colorHex = "#FFFFFF";
    // A file in the project's assets folder, or empty for a flat colour. The
    // colour still multiplies the texture, so white leaves it as it was drawn
    // and anything else tints it.
    std::string textureName = "";
    // How the texture is laid over the mesh: how many times it repeats across
    // the mesh's UV range on each axis, 1 being once, as the mesh's UVs put it
    // — a cube's face is one showing, so a 200 m ground with a 4 m tile is 50.
    // And whether the repeats are hidden: laid down stochastically, the texture
    // is cut into hexagonal cells, each showing it turned and shifted by its
    // own random amount and blended with its neighbours where they meet, so
    // grass, soil, sand or stone never shows the tile it is made of. Off, the
    // default, the tile repeats as drawn, which is what bricks, planks and a
    // chessboard want.
    float tilingX = 1.0f;
    float tilingY = 1.0f;
    bool stochastic = false;
    // How far its pictures are slid across the mesh, in repeats of them on
    // each axis (MeshRendererSpec::uvOffsetX): a game slides a screen's
    // picture by writing it each frame (SceneService::WriteMeshUvOffset).
    float uvOffsetX = 0.0f;
    float uvOffsetY = 0.0f;
    // Drawn as a ground layer's road (MeshRendererSpec::groundRoad).
    bool groundRoad = false;
    // What the surface is made of, beyond its colour. Each default is the plain
    // matte, unlit, opaque surface every entity was before it could say.
    // 0 is glossy (a small, sharp highlight from the sun), 1 is matte (none).
    float roughness = 1.0f;
    // "#RRGGBB" light the surface gives off, added after the lighting and
    // unaffected by shadow. Empty for none.
    std::string emissiveHex = "";
    // What that colour is multiplied by: 1 is the colour as written, a lamp
    // 5 to 50. The raster renderer draws a brighter glow, rolled off by its
    // tone curve, and lights nothing with it; the path tracer lights the
    // neighbours (path-tracing.md D5).
    float emissiveIntensity = 1.0f;
    // 1 hides what is behind the entity; 0.5 lets half of it through.
    float opacity = 1.0f;
    // 0 is a dielectric (paint, plastic, stone: a white highlight over its
    // colour), 1 a metal (its colour is its reflection, and it has no diffuse).
    float metallic = 0.0f;
    // A tangent-space normal map in the project's assets, glTF's convention
    // (+Y up the texture), empty for none; how far its bumps tilt the normal,
    // 1 being as drawn. And a glTF metallic-roughness map, empty for none:
    // green times roughness, blue times metallic. Both read as data and laid
    // on as the texture is, its tiling and all.
    std::string normalMapName = "";
    float normalScale = 1.0f;
    std::string metallicRoughnessMapName = "";
    // Glass: how much of the light it does not reflect passes through it, 0
    // for none, and how much it bends there (its index of refraction, 1.5
    // for glass). A traced scene refracts through it and shadows tinted by
    // it; raster draws it see-through.
    float transmission = 0.0f;
    float ior = 1.5f;
    // What it is made of past its numbers (materials.md M2): a clear coat of
    // its own, its weight and roughness (-1 the scene's coat, 0 none); a soft
    // sheen at its edge, as cloth and rubber have, its weight (0 none) and
    // roughness; and its micro detail, a relief finer than any map, near
    // the camera: its kind ("" none, "grain", "brushed"), its size in
    // millimetres and its strength (0 none).
    float coat = -1.0f;
    float coatRoughness = 0.03f;
    float sheen = 0.0f;
    float sheenRoughness = 0.5f;
    std::string detail = "";
    float detailMillimetres = 1.0f;
    float detailStrength = 0.0f;
    // Coarser meshes for further away (MeshLod.h), nearest first, at most
    // MaximumMeshLods; and how far from the camera it is drawn at all, in
    // metres, 0 for no limit, as Unity's LOD Group culls; and whether a
    // shadow falls from it, the sun's (scene-objects.md M3) and a lamp's
    // (sands-engine.md E82).
    std::vector<MeshLod> lods;
    float drawDistance = 0.0f;
    bool castsShadows = true;
    // Whether a camera's feed draws it (scene-objects.md, Camera feeds): false
    // is a thing the eye sees and a monitor does not. The Game view draws it
    // either way.
    bool showsInFeeds = true;
    // A mesh file its shadow is cast from, empty for none (sands-engine.md
    // E82): the sun's cascades and the lamps' maps draw it in place of the
    // object's own mesh, which the picture still draws. For a dense mesh
    // the camera stands beside, where a level by distance is the nearest
    // one for the shadow passes too.
    std::string shadowMeshName = "";
};

// What the object collides as (SceneSpec.h's ColliderSpec, field for field):
// the unit box, ball or capsule times `size` times the Transform's scale,
// about `center`. With no RigidbodyComponent beside it, it is a wall — never
// moved by the solver, still touched, still told of a touch.
struct ColliderComponent {
    std::string shape = "box"; // "box", "sphere", "capsule", "cylinder", "convexHull" or "mesh"
    // For a hull or a mesh: the mesh file it is of; empty is the MeshRenderer's.
    std::string mesh = "";
    float sizeX = 1.0f;
    float sizeY = 1.0f;
    float sizeZ = 1.0f;
    float centerX = 0.0f;
    float centerY = 0.0f;
    float centerZ = 0.0f;
    float friction = World::DefaultFriction;
    // How much of its speed into a surface a body keeps coming off it, 0 to 1.
    float restitution = World::DefaultRestitution;
    // A layer of the scene's "physics" by name; empty is "Default".
    std::string layer = "";
    // Touches and pushes nothing; told of what enters and leaves it.
    bool isTrigger = false;
};

// What moves the object: gravity and its velocity, and pushes from what it
// touches. A kinematic body is moved only by its behaviour and never pushed.
// With no ColliderComponent beside it, it touches nothing, the ground included.
struct RigidbodyComponent {
    float mass = 1.0f;
    // Metres per second.
    float velocityX = 0.0f;
    float velocityY = 0.0f;
    float velocityZ = 0.0f;
    // Radians per second about each world axis.
    float angularVelocityX = 0.0f;
    float angularVelocityY = 0.0f;
    float angularVelocityZ = 0.0f;
    bool isKinematic = false;
    bool useGravity = true;
    float linearDamping = World::DefaultLinearDamping;
    float angularDamping = World::DefaultAngularDamping;
    bool freezePositionX = false;
    bool freezePositionY = false;
    bool freezePositionZ = false;
    bool freezeRotationX = false;
    bool freezeRotationY = false;
    bool freezeRotationZ = false;
    bool interpolate = true;
    // "discrete" or "continuous" (its path swept each step).
    std::string collisionDetection = "discrete";
};

// What the Game view is drawn through: the lens. The camera stands where its
// Transform puts it and looks down its own -Z, its own +Y up; the first object
// in the scene with one is the one drawn through (camera-object.md D3, D4).
struct CameraComponent {
    // The vertical field of view, in degrees.
    float fieldOfView = World::CameraFovDegrees;
    float nearPlane = World::CameraNear;
    float farPlane = World::CameraFar;
    // Its feed (CameraSpec::feedWidth): a picture of its own, that many
    // pixels, drawn each frame whether or not the Game view is drawn through
    // this camera; none while either is 0. And how it is shown: "" as drawn,
    // "cctv" as a security camera's.
    int feedWidth = 0;
    int feedHeight = 0;
    std::string feedLook = "";
};

// A lamp (graphics-quality.md M4; SceneSpec.h's LightSpec): from the object's
// place, every way or in a cone down its own -Z.
struct LightComponent {
    bool isSpot = false;
    std::string colorHex = "#FFFFFF";
    float intensity = 1000.0f;
    float range = 10.0f;
    float spotAngle = 60.0f;
    float innerSpotAngle = 40.0f;
    bool castsShadows = false;
};

// A picture painted on a surface (SceneSpec.h's DecalSpec, SceneDecals.h), as
// wide and as high as a sprite of the object's scale would be.
struct DecalComponent {
    std::string imageName = "";
    std::string colorHex = "#FFFFFF";
    float opacity = 1.0f;
    float roughness = 0.9f;
    float wear = 0.0f;
    float reach = 0.05f;
    std::string surfaceName = "";
    int order = 0;
};

// Which layer a sprite or a text is drawn in (game-ui.md D3). The world's is
// among what is seen through, farthest first, hidden by what stands in front
// of it. The UI's is drawn last in the Game view, after the bloom and the
// shimmer, in its order, with no depth test, so nothing hides it; in the
// Scene view it is drawn as the world's is, where it stands.
enum class RenderLayer
{
    World,
    Ui,
};

// "world" or "ui"; false, and `outLayer` as it was, for any other name.
inline bool RenderLayerFromName(const std::string& name, RenderLayer& outLayer)
{
    if (name == "world")
    {
        outLayer = RenderLayer::World;
        return true;
    }
    if (name == "ui")
    {
        outLayer = RenderLayer::Ui;
        return true;
    }
    return false;
}

inline const char* RenderLayerName(RenderLayer layer)
{
    return (layer == RenderLayer::Ui) ? "ui" : "world";
}

// A flat shape or image in the object's own XY plane, facing its own +Z, the
// quad its scale spans (ui-objects.md D2). Unlit, seen from both sides, blended
// over what is behind it, and never in the shadow map. Its shape's measures
// are shares of the quad's shorter half side, so a shape is the same at any
// scale and under any parent (game-ui.md D4).
struct SpriteRendererComponent {
    // "square", "circle", "rounded" or "arc", which the shader draws at any
    // size; any other name is an image file in the project's assets folder.
    std::string spriteName = "square";
    // Multiplies the image; white leaves it as it was drawn.
    std::string colorHex = "#FFFFFF";
    float opacity = 1.0f;
    // How round a square's, a rounded box's or an image's corners are, 0
    // (square) to 1; below 0, the shape's own: 0.5 for "rounded", else 0.
    float cornerRadius = -1.0f;
    // An arc: the ring inscribed in the quad, swept clockwise as the sprite
    // is seen from its front from startDegrees to endDegrees (0 to the right,
    // 90 down), its band `thickness` of the radius, its ends round. A sweep
    // of 360 or more is the whole ring.
    float startDegrees = 0.0f;
    float endDegrees = 360.0f;
    float thickness = 0.2f;
    // An edge drawn inside the shape, `outlineWidth` wide (0 for none), in
    // its own colour; and whether the inside is drawn at all, so a ring or a
    // box can be its outline alone.
    float outlineWidth = 0.0f;
    std::string outlineColorHex = "#FFFFFF";
    bool fill = true;
    // How far in from its edge the shape fades out: a shadow's or a scrim's
    // soft edge. 0 is the pixel's own.
    float softness = 0.0f;
    // On the UI layer in the Game view, the standard deviation in world
    // units of the blur laid behind it, within its shape, of what was drawn
    // before it (SpriteRendererSpec; game-ui.md M8). 0, none.
    float backdropBlur = 0.0f;
    RenderLayer layer = RenderLayer::World;
    // On the UI layer, the order it is drawn in: higher over lower.
    int order = 0;
};

// A line round what is seen of the object's mesh in the Game view, over the
// finished picture and under its UI layer: what a game points out to whoever
// plays (the thing their key would take up). A run's own, written by the game
// (SceneService::WriteOutline) and never the scene's file. The object's own
// mesh alone, not its children's, unless a `group` joins them. Raster only.
struct OutlineComponent {
    // "#RRGGBB", as the screen shows it, whatever lights the object.
    std::string colorHex = "#FFFFFF";
    // How much of all of it is drawn, 0 (nothing) to 1.
    float opacity = 1.0f;
    // Widths on the picture, in points of a view 1,080 points high, so it
    // looks the same at every size of the picture: the line's, and how far
    // beyond it a soft dark edge reaches, which parts it from what is light.
    float linePoints = 2.5f;
    float edgePoints = 2.5f;
    std::string edgeColorHex = "#000000";
    float edgeOpacity = 0.5f;
    // How much of the line's colour is laid over the object itself.
    float fillOpacity = 0.0f;
    // What stands in front of the object by about this much hides the line
    // as it hides the object; the ground at its foot, nearer, does not.
    float inFrontMetres = 0.4f;
    // Objects of one group (0: none) have one line round all of them together
    // and none where one of them meets another: what is made of parts, a
    // vehicle, drawn as the one thing it is. The numbers are one of theirs:
    // write the same on each.
    unsigned int group = 0;
    // Drawn into the world instead of over the finished picture: as a dark
    // edge of the thing itself, which the dust before it, the glow and the
    // curve go over as they do over the thing. Its colour is then a matt
    // surface's in the sky's light, so it is as dark by night as what it is
    // round, and there is no dark edge beyond it.
    bool isInWorld = false;
    // The widest the line is in the world, metres; 0, no limit. Far off it is
    // finer than `linePoints`, and under a pixel it fades, so a small thing
    // in the distance is not all line.
    float mostMetres = 0.0f;
};

// One line of text in the object's own XY plane, facing its own +Z
// (ui-objects.md D3), drawn by the runtime's text package (Text/) after the
// object's sprite. Placed by the Transform's position and rotation and NOT
// its scale: its size is its own.
struct TextRendererComponent {
    // UTF-8.
    std::string text = "Text";
    std::string colorHex = "#FFFFFF";
    // The line's height, ascent to descent, in world units.
    float size = 0.5f;
    // "left", "center" or "right": where the origin sits on the line.
    std::string align = "center";
    // A .ttf or .otf in the project's assets; empty for the runtime's own
    // face (game-ui.md D5).
    std::string font;
    float opacity = 1.0f;
    RenderLayer layer = RenderLayer::World;
    int order = 0;
    // The room between two letters in ems of the font, and figures in cells
    // of one width (TextRendererSpec; game-ui.md M6).
    float letterSpacing = 0.0f;
    bool tabularFigures = false;
    // How soft its letters' edges are, as a share of the line, up to what
    // the glyphs' field holds (TextRendererSpec; game-ui.md M7).
    float softness = 0.0f;
};

// Particles its game writes as data (Particles.h, scene-objects.md M4): every
// grain a brush throws, all the dust behind the wheels, one object. How they
// are drawn is here; the particles are the ParticleSet the game writes
// through SceneService::Particles, which lives as long as the entity does
// and is never saved.
struct ParticleSystemComponent {
    ParticleMode mode = ParticleMode::Mesh;
    ParticleSpace space = ParticleSpace::World;
    // A mesh system's mesh and material, as an object's MeshRenderer names
    // them: its lods, its castsShadows, and its colour, which each particle's
    // tint multiplies. Its drawDistance is the system's in either mode: how
    // far from the camera a particle is drawn at all, 0 for no limit. Its
    // opacity and transmission are not read (mesh particles are opaque), and
    // a mesh of the object's own, GeneratedMeshName, draws nothing: particles
    // draw a shared one, "generated:<name>" (SceneService::SetSharedMesh).
    MeshRendererComponent meshRenderer;
    // A puff system's: how far behind a puff what is drawn must be for the
    // puff to be whole there, nearer fading it where they meet; and how much
    // brighter the sun makes a puff seen toward it, 0 none, 1 twice as bright
    // looking straight at the sun.
    float softMetres = 0.5f;
    float sunGlow = 1.0f;
    // A puff system drawn as 2D sprites (sands-engine.md E55): `crisp` draws
    // each puff whole to its edge, cut there over about a pixel, where a puff
    // is soft from its middle out; `glow` (0 to 1) is how much of its light
    // is its own, at 1 `brightness` times as light as its colour on level
    // ground in the sun, whatever shades it, as a sprite is drawn, and at 0
    // lit as dust is.
    bool crisp = false;
    float glow = 0.0f;
    float brightness = 1.0f;
    // Whether its puffs lie flat instead of facing the camera (E55): a
    // streak in the plane of its line and the level across it, so it lies
    // along the ground under it as that slopes, and a round one level.
    bool flat = false;
    // Whether its puffs are solid (sands-engine.md E56): bits of the ground
    // they lie on (grains pouring down a bank) and not dust in the air. A
    // puff is lit as fine dust is, by 0.6 of the sun's light and the fill's
    // as it comes; a solid one as a face turned to the sun is, by the sun's
    // light whole and the fill's in the scene's shade colour (its light's
    // `shadeColor` and `shadeAmount`, E27) as a surface's share of it is, so
    // in the shade it is the hue of the ground under it: under a ground layer
    // (GroundLayer), one that is not `flat` is a bit of that layer, and has the
    // layer's own shade and night.
    bool solid = false;
    // How far in front of a puff what is drawn may stand and the puff still
    // be seen through it (sands-engine.md E60), 0 none: a puff is hidden
    // where anything is drawn nearer the camera than it, and one of a system
    // with this is drawn whole through what stands within this many metres
    // in front of it (a tool lying on the ground it marks) and hidden behind
    // what stands farther in front (a dune, a hand near the camera).
    float seenThroughMetres = 0.0f;
    // How much of the sun's light the middle of a whole puff takes from what
    // is behind it (sands-engine.md E121), 0 none to near 1: the ground, what
    // stands in the dust and the dust itself are shaded by it (DustShadow),
    // less the fainter the puff is drawn. Raster only.
    float dustShade = 0.0f;
    // Within this many metres of the camera a puff fades away (E121), gone at
    // a third of it, so a cloud the camera flies through does not close the
    // picture; 0, only within its own radius. A veil fades the same, and not at
    // all at 0.
    float nearMetres = 0.0f;
    // A puff system's picture (graphics-quality.md M5): a project's image
    // drawn over each puff's square in place of the round soft dot, its
    // alpha the puff's shape and its colour times the puff's; empty for the
    // dot. Cut into imageColumns by imageRows cells, a flipbook read left to
    // right and top to bottom, each puff showing the cell its `frame` names
    // (PuffParticle), blended into the next by the fraction. A puff of a
    // system whose picture is not in yet is not drawn.
    std::string image;
    int imageColumns = 1;
    int imageRows = 1;
    // Whether its puffs are lit across their face as a ball is (M5): brighter
    // on the side toward the sun and each lamp, darker away, where a puff is
    // otherwise lit the same all over. A round puff facing the camera only:
    // a streak's and a flat one's light is as it was.
    bool litAcross = false;
    // Whether its picture is lit from six ways (sands-engine.md E115): twice
    // as wide as its flipbook, the left half's red, green and blue how much
    // of a light from the right, from above and from behind reaches the eye
    // off each texel, its alpha the shape; the right half's the light from
    // the left, from below and from the front. A puff is then lit by the sun,
    // the sky, the ground and each lamp as the volume it was baked from is,
    // its colour the puff's. In place of litAcross; as that, a round puff
    // facing the camera only.
    bool litSixWays = false;
    // Whether its puffs are dust off the ground they fly over: where the
    // frame draws a ground layer (GroundLayer), their light has the hue of the
    // layer's own shade where the sun does not reach them, and of its night,
    // each as bright as it was, where under a blue sky's fill alone dust off
    // orange sand is grey. Steam, smoke and rain are not. A solid puff that is
    // not flat is a bit of the layer already.
    bool ofGround = false;
    // How a veil looks (ParticleMode::Veil); its sunGlow, drawDistance and
    // ofGround are the system's own, as a puff's are.
    VeilLook veil;
    // How its puffs are born, move and fade where the engine moves them
    // (sands-engine.md E116); none, the game writes them every frame. A puff
    // system in the world's space only.
    std::optional<ParticleMotion> motion;
    // Never null on an entity: made with it, kept when its settings are
    // written, gone with it.
    std::shared_ptr<ParticleSet> particles;
};

// Which clip of its MeshRenderer's rigged mesh the object plays
// (AnimatorSpec, skeletal-animation.md D2): authored, and saved as the scene
// says it, though a game's PlayClip and a behaviour change it in the run's
// world. The run's playing of it — the time, the fade, the pose — is its
// state, never saved and never null on an entity: made with it, kept when
// the component is written, gone with it.
struct AnimatorComponent {
    std::string clip;
    float speed = 1.0f;
    bool loop = true;
    std::shared_ptr<AnimatorState> state;
};

// The mesh a game made for an entity whose MeshRenderer names
// GeneratedMeshName (GeneratedMesh.h), with the box around it in the entity's
// own space. Put on the entity by SceneService, which keeps every game-made
// mesh by name and puts it back whenever the entity is made again, so nothing
// else holds one across an ApplyScene. Shared and never changed: a new mesh is
// a new pointer and a new version, which is what tells the renderer to upload.
struct GeneratedMeshComponent {
    std::shared_ptr<const GeneratedMesh> mesh;
    glm::vec3 boundsMinimum = glm::vec3(0.0f);
    glm::vec3 boundsMaximum = glm::vec3(0.0f);
    unsigned long long version = 0;
};

class GroundLayer;

// The layer a game laid on an entity's ground (GroundLayer.h), or the engine
// laid for its GroundLayer component (ground-layer-component.md D4). Put on
// the entity by SceneService, which keeps every layer by name and puts it
// back whenever the entity is made again, as it does a game-made mesh. The
// layer is the game's to write and the renderer's to draw.
struct GroundLayerComponent {
    std::shared_ptr<GroundLayer> layer;
    // Whether the entity has the GroundLayer component, whose look is then
    // the layer's (its Spec's GroundLayerLook), whoever laid it.
    bool isFromScene = false;
    // Whether the engine laid it, for the component, with no game's layout:
    // it goes with the component.
    bool isLaidByScene = false;
};

class Heightfield;

// The ground a game made for an entity (Heightfield.h), drawn in place of its
// MeshRenderer's mesh. Kept by name and put back by SceneService as a ground
// layer is.
struct HeightfieldComponent {
    std::shared_ptr<Heightfield> heightfield;
};

namespace ghost
{
    class Behaviour;
}

// An entity's compiled behaviour (native-behaviours.md): which source it is,
// and the instance a behaviour module made of it. The instance belongs to that
// module and is destroyed through it (SceneService::DestroyBehaviourInstances)
// before the registry is cleared or the module is closed, so this pointer never
// outlives an ApplyScene — like an entt::entity, it is never kept elsewhere.
struct BehaviourComponent {
    // The name the entity's Behaviour component gives: what the game's module
    // registered the behaviour under (GHOST_BEHAVIOUR).
    std::string name;
    // Null when the module has no behaviour by that name.
    ghost::Behaviour* instance = nullptr;
    // The ghost::detail callback bits the behaviour defines.
    int callbacks = 0;
    // It threw once and is not called again until the scene is built again.
    bool isDisabled = false;
    // A refused write (a colour that does not parse, a position that is not a
    // number) is logged once per instance, not once per step.
    bool hasReportedRefusedWrite = false;
};
