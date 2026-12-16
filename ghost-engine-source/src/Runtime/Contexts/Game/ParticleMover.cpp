#include "Contexts/Game/ParticleMover.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kTwoPi = 6.28318530718f;

    // 0 to 1, from the set's own seed: the picture's alone.
    float Random(ParticleSet& set)
    {
        set.seed ^= set.seed << 13;
        set.seed ^= set.seed >> 17;
        set.seed ^= set.seed << 5;
        return static_cast<float>(set.seed & 0xFFFFFFu) / static_cast<float>(0x1000000);
    }

    float EitherWay(ParticleSet& set)
    {
        return Random(set) * 2.0f - 1.0f;
    }

    float Ease(float share)
    {
        const float clamped = std::clamp(share, 0.0f, 1.0f);
        return clamped * clamped * (3.0f - 2.0f * clamped);
    }

    // The swirl's way at a place, about 1 long: two sizes of eddies that draw
    // nothing together and push nothing apart (an ABC flow, whose divergence is
    // 0), drifting, so puffs roll round each other and do not bunch up.
    glm::vec3 Swirl(const glm::vec3& place, float metres, float seconds)
    {
        glm::vec3 way(0.0f);
        float waves = kTwoPi / std::max(metres, 0.01f);
        float strength = 0.45f;
        float drift = seconds * 0.7f;
        for (int size = 0; size < 2; ++size)
        {
            const glm::vec3 at = place * waves + glm::vec3(drift, 1.7f - 0.6f * drift, 4.1f + 0.8f * drift);
            way += strength * glm::vec3(std::sin(at.z) + std::cos(at.y), std::sin(at.x) + std::cos(at.z),
                                        std::sin(at.y) + std::cos(at.x));
            waves *= 2.3f;
            strength *= 0.5f;
            drift = -1.4f * drift;
        }
        return way;
    }
}

int ParticleMover::Throw(const ParticleMotion& motion, const ParticleThrow& thrown, ParticleSet& set)
{
    if (!std::isfinite(thrown.count) || thrown.count <= 0.0f)
    {
        return 0;
    }
    const float atOnce = std::max(motion.most, 0.0f);
    const int owed = static_cast<int>(std::min(thrown.count, atOnce) + Random(set));
    // To either side of the way it is thrown.
    const glm::vec3 side = glm::cross(thrown.way, glm::vec3(0.0f, 1.0f, 0.0f));
    int made = 0;
    for (; made < owed && static_cast<float>(set.moved.size()) < atOnce; ++made)
    {
        MovedPuff puff;
        const float around = Random(set) * kTwoPi;
        const glm::vec3 outward(std::cos(around), 0.0f, std::sin(around));
        puff.position = thrown.position + thrown.reach * EitherWay(set) +
                        outward * (motion.placeMetres * thrown.size * std::sqrt(Random(set))) +
                        glm::vec3(0.0f, motion.heightMetres * thrown.size, 0.0f);
        const glm::vec3 own = thrown.way * (motion.alongSpeed + motion.alongSpeedMore * Random(set)) +
                              side * (motion.sideSpeed * EitherWay(set)) + outward * motion.outSpeed +
                              glm::vec3(0.0f, motion.upSpeed + motion.upSpeedMore * Random(set), 0.0f);
        puff.velocity = thrown.carried + own * thrown.strength;
        const glm::vec3 lies = (glm::length(thrown.along) > 0.001f) ? thrown.along : own;
        const float liesLength = glm::length(lies);
        puff.along = (liesLength > 0.001f) ? lies / liesLength : glm::vec3(0.0f, 1.0f, 0.0f);
        // A puff that grows larger lives longer, by one throw of the dice,
        // most of them small.
        const float large = Random(set);
        puff.life = std::max(motion.lifeSeconds + motion.lifeSecondsMore * large, 0.01f);
        puff.startRadius = (motion.startMetres + motion.startMetresMore * Random(set)) * thrown.size;
        puff.endRadius = (motion.endMetres + motion.endMetresMore * large * large) * thrown.size;
        puff.opacity = std::clamp(motion.opacity * thrown.opacity, 0.0f, 1.0f);
        puff.color = glm::mix(motion.color, motion.otherColor, Random(set));
        puff.turn = motion.turned ? Random(set) * kTwoPi : 0.0f;
        puff.spin = glm::radians(motion.spinDegrees) * EitherWay(set);
        puff.firstFrame = motion.firstFrame + std::floor(motion.firstFrameMore * Random(set));
        if (motion.books > 1.0f)
        {
            puff.firstFrame += std::floor(std::floor(motion.books) * Random(set)) * std::floor(motion.bookFrames);
        }
        set.moved.push_back(puff);
    }
    return made;
}

void ParticleMover::Step(const ParticleMotion& motion, const glm::vec3& wind, float seconds, float deltaTime,
                         ParticleSet& set)
{
    const float step = std::clamp(deltaTime, 0.0f, 0.1f);
    const glm::vec3 air = wind * motion.wind + glm::vec3(0.0f, motion.rise, 0.0f);
    const float taken = 1.0f - std::exp(-std::max(motion.drag, 0.0f) * step);
    const float growth = std::max(motion.growth, 0.01f);
    const bool isLongBall = DrawsLongBalls(motion);
    set.puffs.clear();
    size_t kept = 0;
    for (size_t index = 0; index < set.moved.size(); ++index)
    {
        MovedPuff puff = set.moved[index];
        puff.age += step;
        if (puff.age >= puff.life)
        {
            continue;
        }
        glm::vec3 drift = air;
        if (motion.swirlSpeed > 0.0f)
        {
            drift += Swirl(puff.position, motion.swirlMetres, seconds) * motion.swirlSpeed;
        }
        puff.velocity += (drift - puff.velocity) * taken;
        puff.velocity.y -= motion.gravity * step;
        puff.position += puff.velocity * step;
        const float share = puff.age / puff.life;
        puff.turn += puff.spin * step * (1.0f - share);
        set.moved[kept++] = puff;

        PuffParticle drawn;
        drawn.position = puff.position;
        const float grown = std::pow(share, growth);
        drawn.radius = puff.startRadius + (puff.endRadius - puff.startRadius) * grown;
        drawn.color = puff.color;
        const float comesIn = (motion.fadeIn > 0.0f) ? Ease(share / motion.fadeIn) : 1.0f;
        const float goesOut = (motion.fadeOut > 0.0f) ? Ease((1.0f - share) / motion.fadeOut) : 1.0f;
        drawn.opacity = puff.opacity * comesIn * goesOut;
        drawn.frame = puff.firstFrame + motion.framesCrossed * share;
        drawn.turn = puff.turn;
        const float longer = motion.longer + (motion.longerEnd - motion.longer) * grown;
        drawn.stretch = isLongBall ? puff.along * (drawn.radius * longer) : puff.velocity * motion.streakSeconds;
        set.puffs.push_back(drawn);
    }
    set.moved.resize(kept);
}
