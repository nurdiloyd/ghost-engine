#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// The particles of an object's ParticleSystem (scene-objects.md M4): data its
// game writes and moves itself — the grains a brush throws, the dust behind a
// wheel — which the engine draws and never simulates, as Unity's
// ParticleSystem would be with its emitter and its modules left to the game's
// code. The component (Components.h) says how they are drawn; these are what
// is drawn. Nothing here is saved: a load, a Stop and anything else that
// makes the object again starts it with none.

// How a system's particles are drawn.
enum class ParticleMode
{
    // Each a copy of one mesh in one material, as a MeshRenderer draws one:
    // lit and shadowed as an object is, culled a copy at a time and drawn in
    // one instanced call a pass.
    Mesh,
    // Each a round, soft puff facing the camera (dust, smoke), or one drawn
    // long along its stretch, a streak (rain, sands-engine.md E45), lit by the
    // sun and the fill, faded where it meets what is behind it, drawn after
    // everything else, back to front. A crisp system draws them as 2D
    // sprites, whole to their edges and lit by their own light, and a flat
    // one lays them flat instead of facing the camera (E55). A solid one's
    // are bits of the ground, lit as a surface is and not as dust (E56).
    Puff,
    // A veil of sand blown off a crest, which no number of puffs is from every
    // side: a volume along the crest's own line, marched a ray at a time, one
    // soft cloth with its far end in tongues down the wind (VeilLook). The game
    // says where the crest runs and how hard each place of it smokes
    // (VeilStretch).
    Veil
};

// Where a system's particles are, as Unity's simulation space: the world's
// (a grain stays where it was thrown when the object moves on), or the
// object's own (they move, turn and grow with it).
enum class ParticleSpace
{
    World,
    Local
};

// The names a scene file gives them. FromName is false, and leaves the value
// alone, for a name that is none of them.
inline const char* ParticleModeName(ParticleMode mode)
{
    return (mode == ParticleMode::Veil) ? "veil" : (mode == ParticleMode::Puff) ? "puff" : "mesh";
}

inline bool ParticleModeFromName(const std::string& name, ParticleMode& outMode)
{
    if (name == "mesh")
    {
        outMode = ParticleMode::Mesh;
        return true;
    }
    if (name == "puff")
    {
        outMode = ParticleMode::Puff;
        return true;
    }
    if (name == "veil")
    {
        outMode = ParticleMode::Veil;
        return true;
    }
    return false;
}

inline const char* ParticleSpaceName(ParticleSpace space)
{
    return (space == ParticleSpace::Local) ? "local" : "world";
}

inline bool ParticleSpaceFromName(const std::string& name, ParticleSpace& outSpace)
{
    if (name == "world")
    {
        outSpace = ParticleSpace::World;
        return true;
    }
    if (name == "local")
    {
        outSpace = ParticleSpace::Local;
        return true;
    }
    return false;
}

// One particle of a mesh system: a copy of its mesh.
struct MeshParticle
{
    glm::vec3 position = glm::vec3(0.0f);
    // A unit quaternion, as a Transform's rotation is.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    // Along the particle's own axes, as a Transform's scale is: 1 is the mesh
    // as made.
    glm::vec3 scale = glm::vec3(1.0f);
    // A "#RRGGBB"'s channels, 0 to 1, multiplied with the system's colour.
    glm::vec3 tint = glm::vec3(1.0f);
};

// One particle of a puff system.
struct PuffParticle
{
    glm::vec3 position = glm::vec3(0.0f);
    // Metres from its centre to where it has faded out.
    float radius = 0.5f;
    // Its colour as a surface's would be (a "#RRGGBB"'s channels, 0 to 1).
    glm::vec3 color = glm::vec3(1.0f);
    // How much of what is behind it its centre covers, 0 to 1.
    float opacity = 0.5f;
    // Metres from its centre to either end of the line it is drawn along, in
    // its system's space: a streak (sands-engine.md E45), a raindrop's fall
    // over a frame, its radius then its half width and its ends round. It is
    // drawn no thinner than about a pixel, and as much fainter as it is
    // thinner than that, so a fine streak far off does not flicker. None, a
    // round puff.
    glm::vec3 stretch = glm::vec3(0.0f);
    // Which cell of its system's flipbook it shows (graphics-quality.md M5),
    // counted left to right and top to bottom from 0 and going round past
    // the last; the fraction blends it into the next. Read only where the
    // system has an image.
    float frame = 0.0f;
    // How far it is turned about the way it is looked along (sands-engine.md
    // E115), in radians, against the clock: puffs of one picture, each turned
    // its own way, do not read as one stamp. A streak and a flat one are not.
    float turn = 0.0f;
};

// How a puff system's puffs are born, move and fade where the engine moves
// them (sands-engine.md E116), as Unity's ParticleSystem does by its modules:
// numbers a scene holds and the Inspector sets, seen at once while the game
// runs. What throws them is the game (SceneService::EmitParticles: where, which
// way, how hard and how many) or the system itself, so many a second at its
// object. "More" is at random, up to so much over the number beside it. Each
// field is a line of ParticleMotionFields.cpp, which the parser and the
// Inspector read.
struct ParticleMotion
{
    // So many a second at the object while the game runs, 0 none; and the most
    // at once, a birth past it not made.
    float perSecond = 0.0f;
    float most = 500.0f;
    // Where a puff is born about its throw: within so far of it across the
    // level, and so far over it.
    float placeMetres = 0.0f;
    float heightMetres = 0.0f;
    // How long it lives, in seconds.
    float lifeSeconds = 1.0f;
    float lifeSecondsMore = 0.5f;
    // From its centre to its edge as it is born and as it goes; one that grows
    // larger lives longer, by the same chance. It grows by its age's share to
    // the power `growth`: under 1 fast at first, as a puff of dust does.
    float startMetres = 0.2f;
    float startMetresMore = 0.1f;
    float endMetres = 1.0f;
    float endMetresMore = 0.5f;
    float growth = 0.5f;
    // Its colour, somewhere between the two; how much its centre covers; and
    // the shares of its life it comes in over and goes out over.
    glm::vec3 color = glm::vec3(1.0f);
    glm::vec3 otherColor = glm::vec3(1.0f);
    float opacity = 0.5f;
    float fadeIn = 0.1f;
    float fadeOut = 0.6f;
    // How fast it is thrown, in metres a second: along the throw's way, up, to
    // either side of that way, and out every way round.
    float alongSpeed = 0.0f;
    float alongSpeedMore = 0.0f;
    float upSpeed = 0.5f;
    float upSpeedMore = 0.5f;
    float sideSpeed = 0.2f;
    float outSpeed = 0.0f;
    // What the air does to it: how fast it takes the air's own motion (a share
    // a second), which is the wind's by a share, so much up, and a swirl so
    // fast in eddies so large; and how fast it falls, in metres a second a
    // second.
    float drag = 1.5f;
    float wind = 1.0f;
    float rise = 0.2f;
    float swirlSpeed = 0.0f;
    float swirlMetres = 1.0f;
    float gravity = 0.0f;
    // Whether it is born turned any way, and how fast it turns either way, in
    // degrees a second, slower as it ages.
    bool turned = true;
    float spinDegrees = 20.0f;
    // The flipbook's cell it is born on, at random up to so many on, and how
    // many it crosses over its life.
    float firstFrame = 0.0f;
    float firstFrameMore = 0.0f;
    float framesCrossed = 0.0f;
    // Drawn long along the way it goes, so many seconds of it either side.
    float streakSeconds = 0.0f;
    // Or a ball drawn long along the way it was thrown (sands-engine.md E121),
    // so many of its radii longer at either end for as long as it lives,
    // whichever way it then drifts: as wide as it is from every side and lit
    // as a round one is, where a streak is a line. 0, none.
    float longer = 0.0f;
    // The flipbook as so many books one after another (E121), each of
    // `bookFrames` cells: a puff is born in one of them at random, its
    // firstFrame and framesCrossed counted in it, so puffs of one picture are
    // not all one lump. 1, the whole flipbook one book.
    float books = 1.0f;
    float bookFrames = 0.0f;
};

// One puff a motion moves.
struct MovedPuff
{
    glm::vec3 position = glm::vec3(0.0f);
    glm::vec3 velocity = glm::vec3(0.0f);
    glm::vec3 color = glm::vec3(1.0f);
    float age = 0.0f;
    float life = 1.0f;
    float startRadius = 0.2f;
    float endRadius = 1.0f;
    float opacity = 0.5f;
    float turn = 0.0f;
    float spin = 0.0f;
    float firstFrame = 0.0f;
    // The way it was thrown, of length 1, which one drawn `longer` lies along.
    glm::vec3 along = glm::vec3(0.0f);
};

// A throw of a system with a motion's puffs (SceneService::EmitParticles).
struct ParticleThrow
{
    glm::vec3 position = glm::vec3(0.0f);
    // They are born anywhere along this, either side of the position: a
    // brush's width. None, all at the position.
    glm::vec3 reach = glm::vec3(0.0f);
    // The way they are thrown, of length 1, level as a rule; none, up alone.
    glm::vec3 way = glm::vec3(0.0f);
    // What they are thrown with besides: the velocity of what throws them.
    glm::vec3 carried = glm::vec3(0.0f);
    // How many: whole puffs, and one more by the chance of what is left over.
    float count = 1.0f;
    // What the motion's speeds, sizes and opacity are multiplied by.
    float strength = 1.0f;
    float size = 1.0f;
    float opacity = 1.0f;
};

// How a veil of sand looks (ParticleMode::Veil): numbers a scene holds and the
// Inspector sets, each a line of VeilLookFields.cpp. It is one soft cloth off
// the whole crest and not a smoke: thin where it leaves the brink, it swells
// as it goes, in broad folds, and its far end is rounded tongues combed the one
// way the wind goes, which thin out to nothing. Pale above and deeper under, so
// it is a shape against the sky and against the sand. It is seen to come off
// the sand (peelMetres) and to be sand (grain).
struct VeilLook
{
    glm::vec3 color = glm::vec3(1.0f, 0.84f, 0.60f);
    glm::vec3 underColor = glm::vec3(0.90f, 0.56f, 0.27f);
    // How much of what is behind it a metre of it takes, and how soft its
    // outside is, as a share of its thickness.
    float density = 4.0f;
    float softness = 0.9f;
    // How fast its folds go down the wind, in metres a second.
    float speed = 4.0f;
    // How far past the brink the longest tongue goes, and how thick it is at
    // its thickest, its middle to its outside.
    float reachMetres = 12.0f;
    float thickMetres = 0.5f;
    // The way it goes: up so much a metre at the brink, and down by this times
    // the metres squared; and how far it waves up and down on it.
    float rise = 0.13f;
    float fall = 0.0125f;
    float waveMetres = 1.1f;
    // How wide a tongue is, and a fold.
    float tongueMetres = 4.2f;
    float foldMetres = 1.5f;
    // How far before the brink it begins to come off the ground: a skin in
    // fingers and strips, laid on the ground as it is drawn, that slides up over
    // the sand and is one cloth by the brink. 0, it begins at the brink.
    float peelMetres = 0.0f;
    // The skin's colour: close to the ground's own, which it has hardly left.
    glm::vec3 skinColor = glm::vec3(0.91f, 0.62f, 0.34f);
    // How much of its edge is grains and not a soft fading, 0 to 1, each a pixel
    // or two wide, long down the wind and carried by it, and what colour they
    // are: sand and not a cloud.
    float grain = 0.0f;
    glm::vec3 grainColor = glm::vec3(0.86f, 0.52f, 0.25f);
    // The most steps a ray takes through one stretch of it: what it takes where
    // it goes along inside the cloth, few where it goes by it.
    float steps = 80.0f;
};

// A stretch of a crest a veil comes off, between two points on its brink, each
// with how hard it smokes there, 0 to 1, and how many times as large the veil
// is. One after another they are one crest: the end of one is the beginning of
// the next.
struct VeilStretch
{
    glm::vec3 from = glm::vec3(0.0f);
    glm::vec3 to = glm::vec3(0.0f);
    float fromStrength = 0.0f;
    float toStrength = 0.0f;
    float fromSize = 1.0f;
    float toSize = 1.0f;
    // How the ground goes down before the brink, against the wind: so many
    // metres lower for each metre back (x), and for each of them squared (y).
    glm::vec2 fromBack = glm::vec2(0.0f);
    glm::vec2 toBack = glm::vec2(0.0f);
};

// What a game writes into a system (SceneService::Particles): as many
// particles as it wants drawn, in the list its mode draws — the other is not
// read — whenever they move. The renderer reads them every raster frame. A
// system with a motion (above) writes its puffs itself.
struct ParticleSet
{
    std::vector<MeshParticle> meshes;
    std::vector<PuffParticle> puffs;
    // A veil's: its stretches, the way the wind blows it, level and of length
    // 1, and the seconds it has gone on for, which the game counts,
    // so a held game holds them.
    std::vector<VeilStretch> veils;
    glm::vec3 veilWay = glm::vec3(0.0f, 0.0f, 1.0f);
    float veilSeconds = 0.0f;
    // A system with a motion's: its puffs as they live, the share of one it
    // still owes of so many a second, and where its random numbers stand.
    std::vector<MovedPuff> moved;
    float owed = 0.0f;
    std::uint32_t seed = 2463534242u;
};

// The box round the particles a system of this mode draws, in their own space
// (the world's, or the object's): a mesh particle by the box its scale spans
// whichever way it is turned, its largest half-extent every way (a scale is a
// half-extent, as a Transform's is: the library's meshes span -1 to 1), a
// puff by its radius and its stretch (a streak's, E45). A particle that is no
// number is left out. False, and the box left alone, for none.
inline bool ParticleBox(const ParticleSet& particles, ParticleMode mode, glm::vec3& outMinimum,
                        glm::vec3& outMaximum)
{
    bool hasBox = false;
    auto take = [&hasBox, &outMinimum, &outMaximum](const glm::vec3& position, float reach)
    {
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
            !std::isfinite(reach))
        {
            return;
        }
        glm::vec3 low = position - glm::vec3(reach);
        glm::vec3 high = position + glm::vec3(reach);
        outMinimum = hasBox ? glm::min(outMinimum, low) : low;
        outMaximum = hasBox ? glm::max(outMaximum, high) : high;
        hasBox = true;
    };
    if (mode == ParticleMode::Puff)
    {
        for (const PuffParticle& puff : particles.puffs)
        {
            take(puff.position, std::abs(puff.radius) + glm::length(puff.stretch));
        }
    }
    else if (mode == ParticleMode::Veil)
    {
        for (const VeilStretch& stretch : particles.veils)
        {
            take(stretch.from, 1.0f);
            take(stretch.to, 1.0f);
        }
    }
    else
    {
        for (const MeshParticle& mesh : particles.meshes)
        {
            take(mesh.position,
                 std::max(std::abs(mesh.scale.x), std::max(std::abs(mesh.scale.y), std::abs(mesh.scale.z))));
        }
    }
    return hasBox;
}

// How many particles a system of this mode draws.
inline size_t ParticleCount(const ParticleSet& particles, ParticleMode mode)
{
    return (mode == ParticleMode::Veil)   ? particles.veils.size()
           : (mode == ParticleMode::Puff) ? particles.puffs.size()
                                          : particles.meshes.size();
}
