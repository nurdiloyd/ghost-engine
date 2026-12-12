#include "Contexts/Game/AtmosphereBuilder.h"
#include "Contexts/Services/WindowService.h"

#include <chrono>
#include <utility>

AtmosphereBuilder::~AtmosphereBuilder()
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        isStopping = true;
    }
    wake.notify_all();
    if (thread.joinable())
    {
        thread.join();
    }
}

void AtmosphereBuilder::Request(const Atmosphere& atmosphere, const glm::vec3& sunDirection)
{
    if (!atmosphere.IsComputed())
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        // The sun's light alone changed is the same air: the build is made
        // at the light the thread holds, and scaled when it is taken.
        if (!holdsAir || !Atmosphere::IsSameAir(heldParameters, atmosphere.Parameters()))
        {
            requestedAir = std::make_unique<Atmosphere>(atmosphere);
            heldParameters = atmosphere.Parameters();
            holdsAir = true;
        }
        requestedSun = sunDirection;
        hasRequest = true;
        if (!thread.joinable())
        {
            thread = std::thread(&AtmosphereBuilder::Run, this);
        }
    }
    wake.notify_one();
}

void AtmosphereBuilder::RequestWhole(const AtmosphereParameters& parameters, const glm::vec3& sunDirection)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        wholeParameters = parameters;
        wholeSun = sunDirection;
        hasWholeRequest = true;
        if (!thread.joinable())
        {
            thread = std::thread(&AtmosphereBuilder::Run, this);
        }
    }
    wake.notify_one();
}

bool AtmosphereBuilder::TakeWhole(Atmosphere& atmosphere, const AtmosphereParameters& parameters,
                                  float& outMilliseconds)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (wholeFinished == nullptr)
    {
        return false;
    }
    std::unique_ptr<Atmosphere> made = std::move(wholeFinished);
    if (wholeFinishedParameters != parameters)
    {
        return false;
    }
    atmosphere = std::move(*made);
    outMilliseconds = wholeMilliseconds;
    return true;
}

bool AtmosphereBuilder::TakeFinished(Atmosphere& atmosphere, float& outMilliseconds)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (!hasFinished)
    {
        return false;
    }
    hasFinished = false;
    if (!atmosphere.IsComputed() || !Atmosphere::IsSameAir(finishedParameters, atmosphere.Parameters()))
    {
        return false;
    }
    // Made at the light it had when it was asked for, and brought to the
    // light the atmosphere has now (sands-engine.md E42).
    float wantedIlluminance = atmosphere.Parameters().sunIlluminance;
    if (finishedParameters.sunIlluminance != wantedIlluminance)
    {
        if (finishedParameters.sunIlluminance <= 0.0f)
        {
            return false;
        }
        Atmosphere::ScaleSunTables(finished, wantedIlluminance / finishedParameters.sunIlluminance);
        finishedParameters.sunIlluminance = wantedIlluminance;
    }
    atmosphere.SwapSunTables(finished);
    outMilliseconds = finishedMilliseconds;
    return true;
}

void AtmosphereBuilder::Wait()
{
    std::unique_lock<std::mutex> lock(mutex);
    idle.wait(lock, [this]()
    {
        return isStopping || (!hasRequest && !hasWholeRequest && !isBuilding);
    });
}

void AtmosphereBuilder::Discard()
{
    std::unique_lock<std::mutex> lock(mutex);
    hasRequest = false;
    hasWholeRequest = false;
    idle.wait(lock, [this]()
    {
        return isStopping || !isBuilding;
    });
    hasFinished = false;
    wholeFinished.reset();
}

void AtmosphereBuilder::Run()
{
    std::unique_lock<std::mutex> lock(mutex);
    while (true)
    {
        wake.wait(lock, [this]()
        {
            return isStopping || hasRequest || hasWholeRequest;
        });
        if (isStopping)
        {
            break;
        }

        // A whole atmosphere first: nothing else can be drawn until it is in.
        // The thread keeps it as the air its sun builds start from.
        if (hasWholeRequest)
        {
            AtmosphereParameters parameters = wholeParameters;
            glm::vec3 sunDirection = wholeSun;
            hasWholeRequest = false;
            isBuilding = true;
            lock.unlock();

            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            std::unique_ptr<Atmosphere> made = std::make_unique<Atmosphere>();
            made->Compute(parameters, sunDirection);
            float milliseconds =
                std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();
            Atmosphere kept = *made;

            lock.lock();
            if (!holdsAir || !Atmosphere::IsSameAir(heldParameters, parameters))
            {
                working = std::move(kept);
                heldParameters = parameters;
                holdsAir = true;
            }
            wholeFinished = std::move(made);
            wholeFinishedParameters = parameters;
            wholeMilliseconds = milliseconds;
            isBuilding = false;
            idle.notify_all();
            // An editor asleep between frames draws the world now
            // (editor-performance.md M4 (2)).
            WindowService::WakeMainLoop();
            continue;
        }
        if (requestedAir)
        {
            working = std::move(*requestedAir);
            requestedAir.reset();
        }
        glm::vec3 sunDirection = requestedSun;
        hasRequest = false;
        isBuilding = true;
        lock.unlock();

        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        working.ComputeSun(sunDirection);
        float milliseconds =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();

        lock.lock();
        // A build not yet taken is replaced: the newest is the one wanted.
        working.SwapSunTables(finished);
        finishedParameters = working.Parameters();
        finishedMilliseconds = milliseconds;
        hasFinished = true;
        isBuilding = false;
        idle.notify_all();
        WindowService::WakeMainLoop();
    }
    idle.notify_all();
}
