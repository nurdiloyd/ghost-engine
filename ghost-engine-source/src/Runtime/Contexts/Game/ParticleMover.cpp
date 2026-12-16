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
        puff.velocity = thrown.carried +
                        (thrown.way * (motion.alongSpeed + motion.alongSpeedMore * Random(set)) +
                         side * (motion.sideSpeed * EitherWay(set)) + outward * motion.outSpeed +
                         glm::vec3(0.0f, motion.upSpeed + motion.upSpeedMore * Random(set), 0.0f)) *
                            thrown.strength;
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
        drawn.radius = puff.startRadius + (puff.endRadius - puff.startRadius) * std::pow(share, growth);
        drawn.color = puff.color;
        const float comesIn = (motion.fadeIn > 0.0f) ? Ease(share / motion.fadeIn) : 1.0f;
        const float goesOut = (motion.fadeOut > 0.0f) ? Ease((1.0f - share) / motion.fadeOut) : 1.0f;
        drawn.opacity = puff.opacity * comesIn * goesOut;
        drawn.frame = puff.firstFrame + motion.framesCrossed * share;
        drawn.turn = puff.turn;
        drawn.stretch = puff.velocity * motion.streakSeconds;
        set.puffs.push_back(drawn);
    }
    set.moved.resize(kept);
}

int ParticleMover::HoldRibbon(const ParticleMotion& motion, const ParticleThrow& thrown, ParticleSet& set)
{
    if (thrown.ribbon == 0 || !std::isfinite(thrown.position.x + thrown.position.y + thrown.position.z))
    {
        return 0;
    }
    ParticleRibbon* ribbon = nullptr;
    size_t places = 0;
    for (ParticleRibbon& other : set.ribbons)
    {
        places += other.places.size();
        if (other.isHeld && other.name == thrown.ribbon)
        {
            ribbon = &other;
        }
    }
    const bool isFull = static_cast<float>(places) >= motion.most;
    if (ribbon == nullptr)
    {
        if (isFull)
        {
            return 0;
        }
        ParticleRibbon begun;
        begun.name = thrown.ribbon;
        begun.seed = Random(set);
        begun.rollWay = (Random(set) < 0.5f) ? -1.0f : 1.0f;
        begun.isHeld = true;
        set.ribbons.push_back(begun);
        ribbon = &set.ribbons.back();
    }
    ribbon->isFresh = true;

    RibbonPlace head;
    head.position = thrown.position + glm::vec3(0.0f, motion.heightMetres * thrown.size, 0.0f);
    head.velocity = thrown.carried +
                    (thrown.way * motion.alongSpeed + glm::vec3(0.0f, motion.upSpeed, 0.0f)) * thrown.strength;
    head.life = std::max(motion.lifeSeconds, 0.01f);
    head.startRadius = motion.startMetres * thrown.size;
    head.endRadius = motion.endMetres * thrown.size;
    head.opacity = std::clamp(motion.opacity * thrown.opacity, 0.0f, 1.0f);
    head.size = std::max(thrown.size, 0.05f);
    if (!ribbon->places.empty())
    {
        // In its own measure, a ribbon twice as large having folds twice as
        // long. One laid whole is counted as it will lie once its places have
        // gone half as far apart as they go.
        const RibbonPlace& last = ribbon->places.back();
        const float apart =
            thrown.lays ? 0.5f * glm::length(head.velocity - last.velocity) / std::max(motion.drag, 0.5f) : 0.0f;
        ribbon->metres += (glm::length(head.position - last.position) + apart) / head.size;
    }
    head.metres = ribbon->metres;
    // One colour to the other and back as it goes, never place by place.
    head.color = glm::mix(motion.color, motion.otherColor,
                          0.5f + 0.5f * std::sin(0.9f * ribbon->metres / std::max(motion.foldMetres, 0.05f) +
                                                 kTwoPi * ribbon->seed));

    // The last place is the head, which stands where it is held. The one
    // before it was let go: once the head is far enough from that, where the
    // head is now is let go too, and the head goes on from it.
    const bool isFirst = ribbon->places.empty();
    if (isFirst || thrown.lays)
    {
        ribbon->places.push_back(head);
        return 1;
    }
    ribbon->places.back() = head;
    const size_t count = ribbon->places.size();
    if (count < 2 || (!isFull && glm::length(head.position - ribbon->places[count - 2].position) >=
                                     std::max(motion.placeEveryMetres, 0.02f)))
    {
        ribbon->places.push_back(head);
        return 1;
    }
    return 0;
}

void ParticleMover::StepRibbons(const ParticleMotion& motion, const glm::vec3& wind, float seconds, float deltaTime,
                                ParticleSet& set)
{
    const float step = std::clamp(deltaTime, 0.0f, 0.1f);
    const glm::vec3 air = wind * motion.wind + glm::vec3(0.0f, motion.rise, 0.0f);
    const float taken = 1.0f - std::exp(-std::max(motion.drag, 0.0f) * step);
    const float smoothed = 0.5f * (1.0f - std::exp(-std::max(motion.smoothing, 0.0f) * step));
    const float growth = std::max(motion.growth, 0.01f);
    for (ParticleRibbon& ribbon : set.ribbons)
    {
        if (step > 0.0f)
        {
            if (!ribbon.isFresh)
            {
                ribbon.isHeld = false;
            }
            ribbon.isFresh = false;
        }
        std::vector<RibbonPlace>& places = ribbon.places;
        // The head stands where it is held.
        const size_t moving = (ribbon.isHeld && !places.empty()) ? places.size() - 1 : places.size();
        for (size_t index = 0; index < moving; ++index)
        {
            RibbonPlace& place = places[index];
            place.age += step;
            glm::vec3 drift = air;
            if (motion.swirlSpeed > 0.0f)
            {
                drift += Swirl(place.position, motion.swirlMetres, seconds) * motion.swirlSpeed;
            }
            place.velocity += (drift - place.velocity) * taken;
            place.velocity.y -= motion.gravity * step;
            place.position += place.velocity * step;
        }
        if (smoothed > 0.0f)
        {
            glm::vec3 before = places.empty() ? glm::vec3(0.0f) : places.front().position;
            for (size_t index = 1; index + 1 < places.size(); ++index)
            {
                const glm::vec3 was = places[index].position;
                if (index < moving)
                {
                    places[index].position += (0.5f * (before + places[index + 1].position) - was) * smoothed;
                }
                before = was;
            }
        }
        // It goes from its oldest end; one place that is over before those
        // behind it is drawn as nothing.
        size_t over = 0;
        while (over < places.size() && places[over].age >= places[over].life)
        {
            ++over;
        }
        places.erase(places.begin(), places.begin() + static_cast<std::ptrdiff_t>(over));

        for (RibbonPlace& place : places)
        {
            const float share = std::min(place.age / place.life, 1.0f);
            place.radius = place.startRadius + (place.endRadius - place.startRadius) * std::pow(share, growth);
            const float comesIn = (motion.fadeIn > 0.0f) ? Ease(share / motion.fadeIn) : 1.0f;
            const float goesOut = (motion.fadeOut > 0.0f) ? Ease((1.0f - share) / motion.fadeOut) : 1.0f;
            place.covers = place.opacity * comesIn * goesOut;
        }
        // Its way at each place, from about its radius behind to as far ahead:
        // read over a step alone, a ribbon that bends within its own width
        // turns inside out, and its strip is torn into spikes.
        for (size_t index = 0; index < places.size(); ++index)
        {
            const float reach = std::max(places[index].radius, 0.1f);
            glm::vec3 ends[2];
            for (int side = 0; side < 2; ++side)
            {
                size_t at = index;
                float gone = 0.0f;
                while (gone < reach && (side == 0 ? at > 0 : at + 1 < places.size()))
                {
                    const size_t next = (side == 0) ? at - 1 : at + 1;
                    gone += glm::length(places[next].position - places[at].position);
                    at = next;
                }
                ends[side] = places[at].position;
            }
            const glm::vec3 across = ends[1] - ends[0];
            const float length = glm::length(across);
            places[index].way = (length > 0.02f) ? across / length
                                : (index > 0)    ? places[index - 1].way
                                                 : glm::vec3(0.0f, 0.0f, 1.0f);
        }
        // One shorter than it is wide is no ribbon yet but a patch: it comes in
        // as it grows out of that.
        float whole = 0.0f;
        for (size_t index = 1; index < places.size(); ++index)
        {
            whole += glm::length(places[index].position - places[index - 1].position);
        }
        for (RibbonPlace& place : places)
        {
            place.covers *= Ease(whole / std::max(3.0f * place.radius, 0.01f));
        }
        // Round at either end, over so many of its radii, and thinner there.
        if (motion.endRadii > 0.0f)
        {
            auto roundEnd = [&](bool isHead)
            {
                float gone = 0.0f;
                for (size_t from = 0; from < places.size(); ++from)
                {
                    RibbonPlace& place = places[isHead ? places.size() - 1 - from : from];
                    if (from > 0)
                    {
                        gone += glm::length(place.position -
                                            places[isHead ? places.size() - from : from - 1].position);
                    }
                    const float over = std::max(place.radius * motion.endRadii, 0.01f);
                    if (gone >= over)
                    {
                        break;
                    }
                    const float part = gone / over;
                    place.radius *= std::max(std::sqrt(part * (2.0f - part)), 0.05f);
                    place.covers *= Ease(part);
                }
            };
            roundEnd(true);
            roundEnd(false);
        }
    }
    set.ribbons.erase(std::remove_if(set.ribbons.begin(), set.ribbons.end(),
                                     [](const ParticleRibbon& ribbon)
                                     {
                                         return ribbon.places.empty() || (!ribbon.isHeld && ribbon.places.size() < 2);
                                     }),
                      set.ribbons.end());
}
