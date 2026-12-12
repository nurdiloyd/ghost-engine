# Ghost Engine Source Architecture

> Status: STUB. The previous version of this file (April 2026) described
> `Update(float dt)`, `RenderingSystem` and `RenderFrame(float)`, none of which
> exist, and predated the whole scene pipeline. It was reduced to this pointer
> rather than left wrong. A current-state rewrite is sketched in
> `.claude/plans/dev-process-2026-09.md` (Phase 2) but not scheduled.

Until then the accurate sources are:

- [CLAUDE.md](../CLAUDE.md) — repo map, frame order, data flow, threading contract.
- Header comments, which are the long-form truth for each subsystem:
  `src/Runtime/Contexts/Contexts.h` (facade, `Contexts::Get<T>` non-null contract),
  `src/Infrastructure/ServiceLocator.h` and `IContextUnit.h` (services),
  `src/Runtime/Contexts/Game/SceneSpec.h`, `SceneParser.h`, `SceneService.h`,
  `SceneRenderer.h`, `PhysicsWorld.h`, `SceneBodies.h`, `ScenePicking.h`,
  `WorldConstants.h` (scene pipeline, the rigid bodies Jolt Physics steps and how the
  registry is kept in step with them, the editor's pick, cameras), `GameRenderTarget.h` (the multisampled target every game draws into),
  `SunShadowMap.h` (the sun's shadow map, which any renderer can own),
  `PathTracer.h` and `RayTracingService.h` (a Metal picture composited into
  the GL frame over raster's own depth, for a scene that asks to be path
  traced: a still one sample by sample, a moving one denoised and upscaled at
  the quality a controller keeps inside the frame's budget;
  `RayTracingServiceMetal.h` is the Metal half the two `.mm` files share),
  `LightingConstants.h` and `ToneCurveGlsl.h` (the light and the tone curve
  raster, the tracer's MSL and its composite all read, so the two pictures
  agree), `Atmosphere.h` (the physical sky's tables, the aerial
  perspective's among them) and `AtmosphereBuilder.h` (the thread a moving
  sun's tables are built on), `AerialPerspectiveGlsl.h` (the air laid over a
  surface, raster's and the traced picture's alike), `SunPosition.h` (the sun
  by the hour), `SpecularAlbedo.h` (the table that gives a rough metal back
  the light its lobe loses), `MeshImport.h` and `GltfLoader.h` (a glTF file's
  parts and materials, and a rigged one's nodes, skin and clips, `MeshRig.h`),
  `Animation.h` (a rig posed on the CPU: a clip sampled, two crossfaded, the
  palette and the pose's box, and an object's `AnimatorState`),
  `SkinningPass.h` (a pose skinned on the GPU by transform feedback into an
  object's own mesh, skeletal-animation.md D5), `GeneratedMesh.h` (a mesh a game makes, its sections
  in colours or materials, for one object or shared by many as
  `"generated:<name>"`), `MeshLod.h` (an object's coarser meshes from a
  distance on), `GroundLayer.h` (a layer a game takes away from
  an object's ground, chunk by chunk, which the object program draws, the
  nearest chunks' texels kept and every other one's coverage),
  `GroundLayerGlsl.h` (its grid read in GLSL, and its edge read round off
  it, by the object program and the sun's depth program alike) and
  `GroundLayerStraight.h` (its texels' stairs made slanted lines for that
  edge),
  `Heightfield.h` and `HeightfieldGlsl.h` (ground a game makes, drawn in
  levels of detail in place of an object's mesh; its fine window, a torus of
  samples a quarter of a detail sample across kept round the camera, is
  `HeightfieldFine.cpp`'s, which also bakes them into a texture's texels and
  is optimised in every build; `SceneRenderer` keeps that texture, draws the
  window's tiles near the camera as nodes of their own and has every
  heightfield pixel read it, sands-engine.md E58),
  objects alike but for their colour drawn together by instancing, a
  coarser mesh for the far ones (`SceneRenderer::PlaceObjects`,
  scene-objects.md M3), `src/Runtime/Infrastructure/Particles.h` (the
  particles a game writes into an object's ParticleSystem, drawn as
  instanced copies or puffs, `PlaceParticleSystems` and `DrawPuffs`,
  scene-objects.md M4; the instance and puff batches they replace went
  in M5),
  `FrameInterpolation.h` (a player's frames made
  between the game's), `RenderTiming.h` (what a game's picture costs, `measure_render`),
  `src/Runtime/Contexts/Services/TimeService.h` (the clock, the fixed step a
  capture holds, and each frame's work as the swap measures it, which the
  tracer's budget reads), `FrameCapture.h` (consecutive frames to PNGs at a
  fixed step),
  `src/Runtime/Text/Font.h`, `GlyphAtlas.h`, `TextLayout.h` (the world's text:
  a TTF, its glyphs baked on demand as distance fields, one line laid out),
  `src/Editor/Contexts/Editor/AI/AIService.h` (reply worker, agent server),
  `src/Runtime/Behaviour/GhostBehaviour.h` (all a behaviour sees of the engine),
  `src/Runtime/Contexts/Game/SceneGame.h` (the world a project's game can be),
  `src/Editor/Contexts/Editor/Builder/ProjectBuilder.h`, `ProjectFiles.h` (how a
  project becomes its module), `src/Editor/Contexts/Editor/AI/ProjectTools.h`
  (the Architect's tools), `src/Runtime/Infrastructure/Process.h`
  (every program the editor starts),
  `src/Infrastructure/Input.h`, `Constants.h` (input latching, data paths),
  `src/Runtime/Contexts/Services/CommandRegistry.h` and `AgentServer.h` (every
  action as a named command, and the routes that reach them).
- **Adding an editor action.** Register it as a command first
  (`EditorUIProjectScene::RegisterCommands` in `EditorUIProjectSceneCommands.cpp`, or
  `RegisterGameHostCommands` for what any game host answers, or a runtime
  service's own, as `RayTracingService::RegisterCommands` and
  `CommandRegistry::Bind` register theirs, which a player has too): a snake_case name,
  a sentence of description, its arguments as a JSON Schema, and an
  availability that says why it cannot run now. Its button calls the method the
  command calls; its key, if it has one, is a line in
  `EditorUIProjectScene::BindKeys`. Then the keyboard, the agent server and every
  later front end reach it with no code of their own
  (`.claude/plans/editor-commands.md`).
- [SCENES.md](SCENES.md) — the four editor scenes, their transitions, per-frame order.
- [BUILD.md](BUILD.md) — build, export, runtime data directories, agent server.

Vendored, pure-source dependencies (glad, cpp-httplib, stb_image_write, cgltf)
live in `src/Plugins/`, `src/Runtime/Plugins/` and `src/Editor/Plugins/`, and are
never edited in place.
