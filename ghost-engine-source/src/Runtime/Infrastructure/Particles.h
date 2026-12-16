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
    // Ribbons of dust (sands-engine.md E121): each one whole body from end to
    // end, round across and as long as what trails it went, in place of puffs
    // laid close. A system with a motion's alone: the game holds each ribbon's
    // head where it comes from, frame after frame (ParticleThrow::ribbon), and
    // what it has let go drifts, widens and fades.
    Ribbon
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
// alone, for a name that is neither.
inline const char* ParticleModeName(ParticleMode mode)
{
    return (mode == ParticleMode::Ribbon) ? "ribbon" : (mode == ParticleMode::Puff) ? "puff" : "mesh";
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
    if (name == "ribbon")
    {
        outMode = ParticleMode::Ribbon;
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
    // A ribbon system's (E121). How far behind its head a ribbon lets go of a
    // place; how much of the way to the middle of the two beside it each is
    // drawn in a second, which keeps it a smooth line; and how many of its
    // radii its ends are rounded over.
    float placeEveryMetres = 0.2f;
    float smoothing = 0.0f;
    float endRadii = 1.0f;
    // The folds its edge billows in: how long one is along it, in a ribbon of
    // size 1, and how many there are across it; how far in from its edge they
    // wear it as it is born and as it goes (0 a smooth rope, 1 tufts to its
    // middle), how many a second it changes by, and how fast it rolls about its
    // length, in degrees a second, each ribbon its own way round.
    float foldMetres = 2.5f;
    float foldsAcross = 1.5f;
    float fold = 0.2f;
    float foldEnd = 0.8f;
    float foldSpeed = 0.15f;
    float rollDegrees = 0.0f;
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
};

// One place along a ribbon (E121): let go of where its head was, and moved as
// a puff is.
struct RibbonPlace
{
    glm::vec3 position = glm::vec3(0.0f);
    glm::vec3 velocity = glm::vec3(0.0f);
    glm::vec3 color = glm::vec3(1.0f);
    float age = 0.0f;
    float life = 1.0f;
    float startRadius = 0.2f;
    float endRadius = 1.0f;
    float opacity = 0.5f;
    // The throw's size, and how far along the ribbon it was let go, in metres
    // of a ribbon of size 1, which its folds lie by: they go where the dust
    // goes, and are as much longer as the ribbon is larger.
    float size = 1.0f;
    float metres = 0.0f;
    // As it is drawn now: its radius, how much its middle covers, and the way
    // the ribbon goes there, of length 1, toward its head.
    float radius = 0.0f;
    float covers = 0.0f;
    glm::vec3 way = glm::vec3(0.0f, 0.0f, 1.0f);
};

// One ribbon, its oldest place first and its head last.
struct ParticleRibbon
{
    // The game's name for it, the same as long as it is held.
    std::uint64_t name = 0;
    // Where its folds start, and which way round it rolls.
    float seed = 0.0f;
    float rollWay = 1.0f;
    float metres = 0.0f;
    // Whether the game still holds its head, and has since it last moved.
    bool isHeld = false;
    bool isFresh = false;
    std::vector<RibbonPlace> places;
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
    // A ribbon system's: which ribbon's head this holds, any number but 0 that
    // is the game's name for it. Held again every frame it goes on; not held
    // for one, it is let go, and the same name begins another. Its count, and
    // the motion's "more"s, are not read: what differs along a ribbon differs
    // smoothly, or it is lumps again. `lays` lets go of this place at once,
    // for a ribbon whose places are all thrown in one frame (a ring).
    std::uint64_t ribbon = 0;
    bool lays = false;
};

// What a game writes into a system (SceneService::Particles): as many
// particles as it wants drawn, in the list its mode draws — the other is not
// read — whenever they move. The renderer reads them every raster frame. A
// system with a motion (above) writes its puffs itself.
struct ParticleSet
{
    std::vector<MeshParticle> meshes;
    std::vector<PuffParticle> puffs;
    // A system with a motion's: its puffs as they live, the share of one it
    // still owes of so many a second, and where its random numbers stand.
    std::vector<MovedPuff> moved;
    // A ribbon system's ribbons (E121).
    std::vector<ParticleRibbon> ribbons;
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
    if (mode == ParticleMode::Ribbon)
    {
        for (const ParticleRibbon& ribbon : particles.ribbons)
        {
            for (const RibbonPlace& place : ribbon.places)
            {
                take(place.position, place.radius);
            }
        }
    }
    else if (mode == ParticleMode::Puff)
    {
        for (const PuffParticle& puff : particles.puffs)
        {
            take(puff.position, std::abs(puff.radius) + glm::length(puff.stretch));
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

// How many particles a system of this mode draws: of a ribbon one, the places
// along them.
inline size_t ParticleCount(const ParticleSet& particles, ParticleMode mode)
{
    if (mode == ParticleMode::Ribbon)
    {
        size_t places = 0;
        for (const ParticleRibbon& ribbon : particles.ribbons)
        {
            places += ribbon.places.size();
        }
        return places;
    }
    return (mode == ParticleMode::Puff) ? particles.puffs.size() : particles.meshes.size();
}
