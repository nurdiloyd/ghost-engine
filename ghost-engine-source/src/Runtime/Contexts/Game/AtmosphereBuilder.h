#pragma once
#include "Contexts/Game/Atmosphere.h"

#include <glm/glm.hpp>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

// Builds an atmosphere's sun tables (Atmosphere::ComputeSun) on a thread of
// its own (sands-engine.md E6), so a sun that moves costs the frame nothing:
// a build takes about 35 ms, two frames dropped each time the sun moved when
// the main thread made it. The renderer asks for a sun and goes on drawing
// the tables it has; at the first frame after the build is over it takes the
// new ones in.
//
// It builds a whole atmosphere too, the first a scene asks for (about 550 ms
// in a Debug build, which held a project's first frame for that long): the
// renderer draws nothing of the world until it is in (SceneRenderer::
// UpdateSky), and a capture builds it at once instead.
//
// The thread is started by the first request and joined when the builder
// goes, after the build it is in: never detached. It touches only its own
// copy of the atmosphere, and the tables it hands back cross under the mutex,
// swapped rather than copied. MAIN THREAD ONLY, but for that thread.
class AtmosphereBuilder
{
public:
    AtmosphereBuilder() = default;
    AtmosphereBuilder(const AtmosphereBuilder&) = delete;
    AtmosphereBuilder& operator=(const AtmosphereBuilder&) = delete;
    ~AtmosphereBuilder();

    // Asks for `atmosphere`'s sun tables made for a sun toward
    // `sunDirection`, in place of any request not yet begun. Its air's tables
    // are copied over when the thread does not hold them already. Nothing for
    // an atmosphere not yet computed.
    void Request(const Atmosphere& atmosphere, const glm::vec3& sunDirection);

    // Asks for every table of an atmosphere over `parameters` with a sun
    // toward `sunDirection`, in place of any whole request not yet begun.
    void RequestWhole(const AtmosphereParameters& parameters, const glm::vec3& sunDirection);

    // Hands over the whole atmosphere last asked for, once it is built and
    // was asked for over these `parameters`: true when it did, with how long
    // the build took. One over other parameters is dropped.
    bool TakeWhole(Atmosphere& atmosphere, const AtmosphereParameters& parameters, float& outMilliseconds);

    // Hands `atmosphere` the newest finished build's tables, when one is over
    // and was made over its parameters: true when it did, with how long the
    // build took. One made over parameters it no longer has is dropped.
    bool TakeFinished(Atmosphere& atmosphere, float& outMilliseconds);

    // Waits until no request is waiting or being built: what keeps a
    // capture's frames the same every time.
    void Wait();

    // Drops every request and finished build, a whole one's too, after
    // waiting for the one under way: what new parameters, built at once, leave stale. A build
    // over parameters the sky has since gone back to would otherwise be
    // taken for the sun it was asked for long ago.
    void Discard();

private:
    void Run();

    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;

    // Under the mutex.
    bool isStopping = false;
    bool hasRequest = false;
    bool isBuilding = false;
    bool hasFinished = false;
    glm::vec3 requestedSun = glm::vec3(0.0f, 1.0f, 0.0f);
    // The atmosphere whose air the next build starts from, when the thread
    // does not hold it yet; and the parameters of the air it holds or is
    // handed.
    std::unique_ptr<Atmosphere> requestedAir;
    AtmosphereParameters heldParameters;
    bool holdsAir = false;
    Atmosphere::SunTables finished;
    AtmosphereParameters finishedParameters;
    float finishedMilliseconds = 0.0f;

    // The thread's own.
    Atmosphere working;

    // A whole atmosphere asked for and made (RequestWhole), under the mutex.
    // Last, so nothing above moves.
    bool hasWholeRequest = false;
    AtmosphereParameters wholeParameters;
    glm::vec3 wholeSun = glm::vec3(0.0f, 1.0f, 0.0f);
    std::unique_ptr<Atmosphere> wholeFinished;
    AtmosphereParameters wholeFinishedParameters;
    float wholeMilliseconds = 0.0f;
};
