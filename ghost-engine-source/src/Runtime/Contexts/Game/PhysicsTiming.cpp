#include "Contexts/Game/PhysicsTiming.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <vector>

namespace
{
    // A second of substeps at the fixed step's rate.
    constexpr std::size_t kRecentSubsteps = 60;

    struct Timing
    {
        std::deque<PhysicsTiming::Substep> recent;
        PhysicsTiming::Substep last;
        int lastFrameSubsteps = 0;
        bool isHeld = false;
        int groundTiles = 0;

        // Since the editor began.
        unsigned long long substeps = 0;
        unsigned long long frames = 0;
        double behaviourMicroseconds = 0.0;
        double stepMicroseconds = 0.0;
        double syncMicroseconds = 0.0;
        double followMicroseconds = 0.0;
        double dispatchMicroseconds = 0.0;

        bool isWindowOpen = false;
        std::vector<PhysicsTiming::Substep> window;
    };

    Timing timing;

    nlohmann::json Summarize(std::vector<double> samples)
    {
        if (samples.empty())
        {
            return nlohmann::json();
        }

        std::sort(samples.begin(), samples.end());
        double sum = 0.0;
        for (double sample : samples)
        {
            sum += sample;
        }
        std::size_t last = samples.size() - 1;
        std::size_t ninetyFifth = std::min(last, static_cast<std::size_t>(0.95 * static_cast<double>(samples.size())));
        return {{"median", samples[samples.size() / 2]},
                {"p95", samples[ninetyFifth]},
                {"max", samples[last]},
                {"mean", sum / static_cast<double>(samples.size())},
                {"samples", samples.size()}};
    }

    template <typename Substeps>
    nlohmann::json SummarizeParts(const Substeps& substeps)
    {
        std::vector<double> behaviour;
        std::vector<double> step;
        std::vector<double> sync;
        std::vector<double> follow;
        std::vector<double> dispatch;
        std::vector<double> whole;
        for (const PhysicsTiming::Substep& substep : substeps)
        {
            behaviour.push_back(substep.behaviourMicroseconds);
            step.push_back(substep.stepMicroseconds);
            sync.push_back(substep.syncMicroseconds);
            follow.push_back(substep.followMicroseconds);
            dispatch.push_back(substep.dispatchMicroseconds);
            whole.push_back(substep.behaviourMicroseconds + substep.stepMicroseconds + substep.syncMicroseconds + substep.followMicroseconds +
                            substep.dispatchMicroseconds);
        }
        return {{"behaviourMicroseconds", Summarize(behaviour)},
                {"stepMicroseconds", Summarize(step)},
                {"syncMicroseconds", Summarize(sync)},
                {"followMicroseconds", Summarize(follow)},
                {"dispatchMicroseconds", Summarize(dispatch)},
                {"substepMicroseconds", Summarize(whole)}};
    }

    nlohmann::json DescribeCounts(const PhysicsTiming::Substep& substep)
    {
        return {{"colliders", substep.colliders},
                {"rigidbodies", substep.rigidbodies},
                {"moving", substep.moving},
                {"asleep", substep.asleep},
                {"touching", substep.touching}};
    }
}

void PhysicsTiming::NoteSubstep(const Substep& substep)
{
    timing.last = substep;
    timing.recent.push_back(substep);
    if (timing.recent.size() > kRecentSubsteps)
    {
        timing.recent.pop_front();
    }

    ++timing.substeps;
    timing.behaviourMicroseconds += substep.behaviourMicroseconds;
    timing.stepMicroseconds += substep.stepMicroseconds;
    timing.syncMicroseconds += substep.syncMicroseconds;
    timing.followMicroseconds += substep.followMicroseconds;
    timing.dispatchMicroseconds += substep.dispatchMicroseconds;

    if (timing.isWindowOpen)
    {
        timing.window.push_back(substep);
    }
}

void PhysicsTiming::NoteFrame(int substeps, bool isHeld, int groundTiles)
{
    timing.lastFrameSubsteps = substeps;
    timing.isHeld = isHeld;
    timing.groundTiles = groundTiles;
    ++timing.frames;
}

nlohmann::json PhysicsTiming::Describe()
{
    nlohmann::json described;
    described["solver"] = "Jolt Physics";
    described["bodies"] = DescribeCounts(timing.last);
    described["substepsLastFrame"] = timing.lastFrameSubsteps;
    described["held"] = timing.isHeld;
    described["groundTiles"] = timing.groundTiles;
    described["recent"] = SummarizeParts(timing.recent);
    described["sinceStart"] = {{"substeps", timing.substeps},
                               {"frames", timing.frames},
                               {"behaviourMicroseconds", timing.behaviourMicroseconds},
                               {"stepMicroseconds", timing.stepMicroseconds},
                               {"syncMicroseconds", timing.syncMicroseconds},
                               {"followMicroseconds", timing.followMicroseconds},
                               {"dispatchMicroseconds", timing.dispatchMicroseconds}};
    return described;
}

void PhysicsTiming::BeginWindow()
{
    timing.isWindowOpen = true;
    timing.window.clear();
}

nlohmann::json PhysicsTiming::EndWindow()
{
    if (!timing.isWindowOpen)
    {
        return nlohmann::json();
    }

    nlohmann::json described = SummarizeParts(timing.window);
    described["substeps"] = timing.window.size();
    described["bodies"] = timing.window.empty() ? nlohmann::json() : DescribeCounts(timing.window.back());
    timing.isWindowOpen = false;
    timing.window.clear();
    return described;
}
