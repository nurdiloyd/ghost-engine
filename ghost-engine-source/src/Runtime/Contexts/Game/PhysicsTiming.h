#pragma once

#include <nlohmann/json.hpp>

// What a physics substep costs and what it stepped: what a change to the
// solver is accepted on, rather than on a look (jolt-physics.md M0). get_state's
// `game.physics` gives the last substep's counts, the last second of substeps
// and the sums since the editor began, so two reads price the stretch between
// them; the `measure_physics` command measures a window of held steps of its
// own.
//
// SceneService::StepPhysics notes each substep and each frame. MAIN THREAD
// ONLY, like the world it times. Kept out of SceneService.h, which a game
// module includes, so a module sees nothing new.
namespace PhysicsTiming
{
    // One substep: the microseconds of each of its parts, and what it stepped.
    struct Substep
    {
        double behaviourMicroseconds = 0.0;
        // The solver alone, and the registry and its bodies made to agree
        // before it and after (SceneBodies).
        double stepMicroseconds = 0.0;
        double syncMicroseconds = 0.0;
        double followMicroseconds = 0.0;
        double dispatchMicroseconds = 0.0;
        // Entities with a Collider, entities with a Rigidbody, the Rigidbodies
        // the solver may move, how many of those are asleep, and the pairs
        // that overlapped.
        int colliders = 0;
        int rigidbodies = 0;
        int moving = 0;
        int asleep = 0;
        int touching = 0;
    };

    void NoteSubstep(const Substep& substep);

    // A frame of a run that is playing, and how many substeps it ran; whether
    // the game held its bodies in it (SceneService::HoldBodies), which is a
    // frame of no substeps, and how many ground tiles the game has handed
    // over (SceneService::AddGroundTile).
    void NoteFrame(int substeps, bool isHeld = false, int groundTiles = 0);

    // The solver's name, the last substep's counts, the last frame's substeps,
    // whether the bodies were held in it and the ground tiles standing, each
    // part's microseconds over the last second of substeps as median, p95,
    // max and mean, and the sums since the editor began.
    nlohmann::json Describe();

    // A window of its own, for measure_physics: every substep from Begin to
    // End, summed up as Describe sums the last second, with how many there
    // were. End without a Begin answers null.
    void BeginWindow();
    nlohmann::json EndWindow();
}
