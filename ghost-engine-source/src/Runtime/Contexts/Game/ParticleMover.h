#pragma once

#include "Infrastructure/Particles.h"

// The puffs and the ribbons of a ParticleSystem with a motion (Particles.h,
// sands-engine.md E116, E121), thrown, moved and laid out to be drawn: on a
// system's own data alone, with no scene and no GL, on the main thread as the
// registry is.
namespace ParticleMover
{
    // Throws as many as `thrown` says, no more than the motion's most at once.
    // How many were.
    int Throw(const ParticleMotion& motion, const ParticleThrow& thrown, ParticleSet& set);

    // Moves them on by `deltaTime` in a wind (metres a second), takes away
    // those whose life is over, and writes set.puffs as they are now.
    // `seconds` is the run's time, which the swirl's eddies drift by.
    void Step(const ParticleMotion& motion, const glm::vec3& wind, float seconds, float deltaTime, ParticleSet& set);

    // A ribbon system's, in their place (E121): holds the head of the ribbon
    // `thrown` names where it says, letting go of a place behind it as it
    // goes; and moves what was let go, the ribbons not held since the last
    // step let go whole. How many places were made.
    int HoldRibbon(const ParticleMotion& motion, const ParticleThrow& thrown, ParticleSet& set);
    void StepRibbons(const ParticleMotion& motion, const glm::vec3& wind, float seconds, float deltaTime,
                     ParticleSet& set);
}
