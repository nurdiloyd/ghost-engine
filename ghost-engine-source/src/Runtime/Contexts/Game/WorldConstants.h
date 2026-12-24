#pragma once

// Shared world/simulation/camera tunables for the game runtime. Kept in one
// place so the physics step (SceneService, Stage 4) and the renderer
// (SceneRenderer, Stages 3b/6) agree on the same values.
namespace World
{
    // Physics (jolt-physics.md). Units are metres and seconds. The solver's
    // own numbers (its iterations, its slop, when a body sleeps) are Jolt's,
    // in PhysicsWorld.cpp.
    // The lightest a body that moves can be, so a mass of zero is not an
    // infinite inverse.
    constexpr float MinimumMass = 0.001f;

    // What a Collider, a Rigidbody and a scene's "physics" take when they
    // name none of their own (jolt-physics.md D9): the values every physics
    // engine's users expect. A surface gives nothing back unless it says so;
    // a body keeps its speed through the air and loses a little of its turn.
    constexpr float DefaultRestitution = 0.0f;
    constexpr float DefaultFriction = 0.5f;
    constexpr float DefaultLinearDamping = 0.0f;
    constexpr float DefaultAngularDamping = 0.05f;
    constexpr float StandardGravity = 9.81f;
    // What a scene written before version 3 meant where it said nothing: its
    // Colliders bounced by 0.6 and its bodies fell at 9.8 (SceneParser's
    // migration writes them out, so an old scene plays as it was authored).
    constexpr float LegacyRestitution = 0.6f;
    constexpr float LegacyGravity = 9.8f;

    constexpr float FixedTimestep = 1.0f / 60.0f;
    constexpr int MaxSubstepsPerFrame = 5;      // spiral-of-death guard

    // Camera. A scene's Game view is drawn through its own Camera object
    // (camera-object.md); these are that camera's default lens, and the stage
    // a new scene's Main Camera frames (DefaultCamera.h), which is what the
    // Scene view opens on.
    constexpr float CameraFovDegrees = 50.0f;
    constexpr float CameraNear = 0.1f;
    constexpr float CameraFar = 1000.0f; // large so a big floor entity is not clipped
    // The most pixels a side a camera's feed is drawn at (CameraSpec::feedWidth).
    constexpr int MaximumCameraFeedSide = 2048;
    constexpr float CameraFrameCenterY = 1.5f; // stage center height above y = 0
    constexpr float CameraFrameRadius = 4.0f;  // bounding-sphere radius the view must contain

    // The sun's shadow in the Game view covers this radius around the point
    // ahead of its camera that a new scene's camera looks at: for that camera,
    // the stage. Three stage radii reach everything the view shows near
    // it and keep a texel of the shadow map about a centimetre across.
    constexpr float ShadowFrameRadius = 12.0f;

    // Nearer than that region's texels serve, a region of its own round what
    // the camera sees to this far ahead (graphics-quality.md M3): a pixel of
    // what stands two metres off is a quarter of a centimetre, and the first
    // region's texel, 0.6 cm, was two and more of them, a shadow's edge in
    // teeth on what is held and what is stood beside. Its texels are 0.23 cm
    // for a 50-degree lens.
    constexpr float ShadowNearDistance = 5.0f;

    // Past that region, in either view, two more carry the shadow out to
    // ShadowFarDistance ahead of the camera (sands-engine.md E5b): one round
    // what it sees to ShadowSplitDistance, the other round the rest, each in
    // coarser texels than the last (about 3 and 11 cm for a 60-degree lens).
    constexpr float ShadowSplitDistance = 30.0f;
    constexpr float ShadowFarDistance = 100.0f;
}
