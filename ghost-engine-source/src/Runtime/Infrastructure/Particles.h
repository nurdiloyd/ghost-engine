#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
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
    Puff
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
    return (mode == ParticleMode::Puff) ? "puff" : "mesh";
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
};

// What a game writes into a system (SceneService::Particles): as many
// particles as it wants drawn, in the list its mode draws — the other is not
// read — whenever they move. The renderer reads them every raster frame.
struct ParticleSet
{
    std::vector<MeshParticle> meshes;
    std::vector<PuffParticle> puffs;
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
    return (mode == ParticleMode::Puff) ? particles.puffs.size() : particles.meshes.size();
}
