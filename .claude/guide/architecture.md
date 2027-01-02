# Ghost Engine — Architecture in ten lines

Part of the agent guide, moved out of [CLAUDE.md](../../CLAUDE.md) word for word
on 2026-11-29; CLAUDE.md's "Architecture in ten lines" points here. When the code changes
what this file says, change it here, in the same commit.

- `main.cpp` → `ApplicationContextController` (GLFW window, main loop).
- `Contexts` is a static facade over `AppContext` and `GameContext`; each owns a
  `ServiceLocator`. `Contexts::Get<T>()` never returns null (Contexts.h enforces it).
  `AppContext` registers the runtime's own services; whoever is running adds its
  own through `Contexts::AppServices()` between CreateContexts and
  ActivateContexts, which is how the editor keeps its services out of the runtime.
- Services inherit `IContextUnit` (`Bind/Update/Shutdown`). Runtime: Log, Window,
  Time, Platform, Audio, CommandRegistry, Voice, RayTracingService, AgentServer
  (AppContext.cpp); editor: UI, Project, AI,
  ProjectBuilder, ExportRunner (run_export), Update (Sparkle) (ApplicationContextController.cpp). Game: GameHost,
  AssetService (GameContext.cpp); a SceneGame owns its SceneService and SceneRenderer.
- The pace (`ApplicationContextController::SecondsToWait`): a frame comes at once while something works
  (`TabService::IsWorking`: a change of an agent's in the last 5 s or its
  lock, a read of its in the last tenth of one, a run that is stepped, a
  build, an export, a recording, an asset loading, a
  command waiting on a later frame), for a second after the user's touch
  (`WindowService::NoteUserInput`), while a button is held and when something
  drawn moves (`WindowService::KeepDrawing`); otherwise the loop waits for an
  event up to 2 s, or to the caret's half-second beat while a text field
  has it in a window with the keyboard. A run held by Pause stands still, so
  it is drawn as a stopped game is, and a frame no one can see (a tab behind,
  a window minimised) with nothing at work but a run leaves the game's
  picture out and steps the run (`TabService::IsUnseen`). A frame drawn for
  the interface alone (a pointer passing over a panel, a build's progress)
  shows the viewport's last picture again (`StillPicture`, one copy on the
  GPU) while nothing in it can have changed
  (`EditorUIProjectScene::IsGamePictureMoving`: a stepped run, a world still
  loading, a button held, any touch but a pointer's move or an agent's change
  in the last second, a picture asked for), for a quarter of a second at a
  time, so what that misses is on screen that much later at most (with an
  idle editor's next frame at the latest); something
  new that moves the picture with no touch asks for its frames with
  `KeepDrawing`. On Windows the
  thread that draws runs a step above the others
  (`DrawAheadOfOthers`), so a build's compilers do not hold its frame.
  The agent server, the
  tabs' channel and worker, and threads that finish work wake it
  (`WakeMainLoop`); the shell and a tab wake each other through `TabLink`.
- Frame order: `AgentServer::ProcessEvents` → `BendGUI::BeginFrame` → editor scenes
  (Home, Project, Export) → the 3D pass at the end of
  `EditorUIProjectScene::DrawGamePanel` (always `GameHost::RenderActiveGame`: the game
  and the editor overlay draw into GameHost's 4x multisampled `GameRenderTarget`
  (the samples `QualitySettings` asks for), its depth reversed, near at 1
  and far at 0, between its Begin and Present where the GL has clip control
  (`DepthRange`, every shader that reads the
  picture's depth reads it through `u_depthScale` and `u_depthEmpty`, and
  a pass with a projection of its own, the sun's cascades and the sky cube,
  draws with the GL's own), cleared to the scene background
  (`Theme::SceneBackground`), which is resolved and copied into the panel,
  made larger by an edge-keeping upscale where it is smaller, and GL
  state restored; a mesh is drawn by its shared vertices' indices
  (`MeshShare.h`), a closed one's back faces left out; what is opaque and
  drawn alone goes nearest first, the depth of the nearest laid down before
  any is lit (`set_raster_debug`'s `nearestFirst` and `depthFirst`); a
  `SceneRenderer` keeps the frame's LIGHT apart on the way
  (`LightTarget`): the sky, what is opaque, what is seen
  through and the puffs write linear, pre-exposed light into a multisampled
  half-float colour over that target's own depth, its alpha what covers a sample,
  a SpriteRenderer and a TextRenderer in the world are laid in their screen
  colours on the target's own colour as a layer that what is drawn over them
  takes its share off, and the last pass (`SceneRenderer::DrawPost`, in either
  view) takes each sample of the light through the tone curve, the look and
  the encoding with a step of dither, the host's background where nothing is
  drawn, under that layer, with the Game view's bloom taken from the light,
  its shimmer, ink and grain; the UI layer, the gizmos and the overlay are
  then drawn in screen colours as before — a path-traced frame draws only depth there, and
  `PathTracer::Render` composites the Metal picture over it, skipping the shadow
  and opaque passes; a game's screens are objects drawn in that pass, its
  UI layer last, or, where the picture is shown larger than it is drawn,
  after the upscale at the window's own pixels (`GameFrame::isUiLayerDeferred`,
  `IGame::RenderUiLayer`); then, over the panel mask in the Game view only, the
  editor's "No camera" where the game has no picture
  (`GameHost::ActiveGameViewNotice`, `IGame::GameViewNotice`) — nothing of
  a game's is drawn over its picture) →
  `BendGUI::EndFrame` → game phase `GameHost::Update` (`IGame::Update` +
  `LateUpdate`) → the swap, where `GLBridge::SwapBuffers` notes the frame's work
  for the tracer's budget (`TimeService::NoteSwap`). Nothing else steps: a
  SceneGame's own `SceneService` advances only when `SceneGame::Update` calls
  its `Step()`.
- Authoring: the editor selects, outlines, inspects and drags through virtuals on
  `IGame` (`Pick`/`ReadBounds`/`ReadColliderBounds`/`ReadCamera`/`ReadTransform`/`WriteTransform`/
  `ListObjects`, `CanRename`/`RenameObject` for the inspector's title, `CanDeleteObject`/`DeleteObject`/`RestoreObject` for the Delete key and its undo, `CreateObject`/`DuplicateObject` (an object in scene.json's shape; a copy put after its original) for create_object, duplicate_object, Cmd+D and the Hierarchy menu, and for its component sections `ReadComponents`/
  `AddableComponents`/`WriteComponent`/`AddComponent`/`RemoveComponent`, typed fields
  as `ComponentField`, and `ReadEnvironment`/`WriteEnvironment` for the Adjust
  popup's lighting and sky colour, and `ListCommands`/`RunCommand` for the game's
  own `game_<name>` commands, and `DrawGizmos` (with `ReadDrawnCamera`) for the
  game's gizmos, the lines over its world, each as wide as it asks in points (a `GameGizmos` list, header-only; E59)
  that `GameHost` draws after its pass while the top bar's Gizmos button says
  so for the view shown — on in the Scene view, off in the Game view until
  asked (`toggle_gizmos`, `set_gizmos`, `get_state`'s `game.gizmos`)), whose defaults answer "nothing here". The button left of it draws the
  world untextured (`set_untextured`, `RasterDebugSettings::untextured`, which says what it keeps) out of what each draw is given
  (`UntexturedMaterial`, `UntexturedLayer`, `useColor` in `SceneRenderer.cpp`), with nothing in any program: a branch in the object program
  cost every picture 4 % of its opaque pass with the view off. `GameHost` owns the selection,
  the picking ray, the gizmo, the selection's collider outline and the camera outlines
  (every object `ReadCamera` answers for, drawn in the Scene view); `EditorUIProjectScene` owns
  the side panel (Hierarchy above, Inspector below), the undo stacks and the saving.
  A game deriving from `SceneGame` answers all of it from its scene and adds what it
  builds itself through `SceneService` (`AddAuthoredEntity`/`ReplaceAuthoredEntity`/
  `RemoveAuthoredEntity`, saved like an editor edit and taken back by Stop;
  `SpawnEntity` for the run's world only; `WriteEntityTransform`; and by
  `SceneObjectHandle` for a game that writes many a frame, `SpawnObject`,
  `WriteTransform` and the rest, a handle dies with its
  object and with every ApplyScene, and a spawned object is listed dimmed
  as the run's, `IGame::IsRunObject`), rebuilding what it
  derives in `OnAuthoredSceneChanged`, which every editor edit, undo, load and Stop
  calls. `SceneGame::Framing` opens the Scene view on
  what the scene draws, or the default stage when it fits inside that.
- Data flow: an agent outside the editor (a Claude Code session through
  `ghost-mcp.py`) writes the project's files, `scene.json` and `src/`, and runs
  the `build` command over the agent server → `ProjectBuilder` → `GameHost::Reload` → the game's SceneService (EnTT registry;
  behaviours by name from the game's own module, `GHOST_BEHAVIOUR`, through
  `BehaviourModule`) → its SceneRenderer (MeshLibrary;
  the scene's first Camera object in the Game view, the editor's camera in the Scene view; one sun, lit
  in linear units, with a shadow map from it (`SunShadowMap`, a runtime class any
  game's renderer can own as it owns a `MeshLibrary`: four cascades, what the
  camera sees within 5 m first, then the old stage region, then two round slices of the view out to 100 m, each
  culled to what can cast onto its slice; a mesh outside
  a pass's view is left out of it, E5a; and past them a heightfield's own
  far shadow, a dune's on the next and a far ridge's on the ground near
  by, from a map of the height over each point of its ground above which
  the sun is seen, made again as the sun moves (`TerrainShadow`; `set_raster_debug`'s `terrainShadows`), and the shade dust casts (`DustShadow`; `dustShadows`) — the sun, the fill light and the Game
  view's sky are the scene's own `environment`, defaulting to the engine's, and
  its `lighting` (`"raster"`, or `"pathTraced"`: path traced wherever the Mac
  can, raster anywhere else — paths of up to 3 bounces lit
  by the sun, the sky's `ambient` and the glows; a still picture keeps adding
  samples, a moving one is traced at 1 sample a pixel at a fraction of the
  size, denoised and upscaled, at the resolution and bounces a controller
  picks to fit the whole frame in 85 % of the display's refresh period,
  never of less than 60 Hz's (M4, D7);
  `set_path_tracing_quality {"bounces", "resolutionScale", "budgetMs",
  "samplesWhenStill", "enabled"}` pins them, and `{"bounces": 0}` lights every
  hit exactly as raster does; the Scene view draws as the Game view does,
  as the scene's `lighting` says (D6); `"sky": {"model": "physical"}` (`set_sky`) is a
  Hillaire atmosphere over the sun (`Atmosphere`, its tables built on the
  CPU: the air's when the sky changes, the sun's when the sun rises or sets
  by 0.1° and once more where it stops, on `AtmosphereBuilder`'s thread while
  the frame draws the ones it has; `capture_frames`
  waits for them), drawn behind the Game view and read by escaped
  rays (its `"horizon": {"color", "amount", "degrees"}`, `set_sky`, E33,
  takes the raster sky toward a colour at its own luminance near the
  horizon, a rendered picture's pale band the clear air does not give;
  none unless named), and puts every light in physical units — the sun in lux, glows in
  cd/m², a camera at `"camera": {"ev100"}` (`set_exposure_value`; `"auto"`
  meters the sun and the sky) — handed to the tracer pre-exposed
  (`PathTracedFrame::radianceScale`) so it fits half floats; `"camera"`
  also takes `"toneMapping": "agx"`, `"keepColor"` (with AgX, raster,
  E31: that share of the light's own hue and saturation kept at AgX's
  brightness, toward grey only as far as the screen needs, where AgX
  alone pales a sunlit orange and yellows it), `"exposureCompensation"`,
  `"ev100Min"` (the least light `"auto"` opens up for) and, in a
  traced frame, `"bloom"` (`set_camera`), and
  `"look"`, a grade on the encoded picture after the curve (contrast,
  saturation, a tint of the shadows and of the highlights;
  `CameraLook.h`, `ToneCurveGlsl`'s `WithLook`); a
  scene's light takes colours of its own, drawn raster
  (`set_light_style`, E27): `"bounceColor"` (the ground's colour, lighting
  a face from below as it looks down), `"shadeColor"`/`"shadeAmount"`
  (the fill's share of a surface's light tinted, so shadows are cooled
  over the colour they fall on) and `"sunEdgeColor"`/`"sunEdgeWidth"`
  (the sun's light tinted where it ends), and a stylised light (E28):
  `"cel": {"edge", "width", "amount"}` (the sun's lit share through a soft
  step, a toon's bands, the lit band held at level ground's light; with
  E67's `"bands"`, 1 to 4, the face's own lit share in that many flat
  bands instead, and `"shine"`, the share of the highlight and the sky's
  reflection kept),
  `"fillStrength"` (the fill and its bounce times it: lighter, softer
  shadows), what stands' own light (E107: `"standingFill"`, its fill times
  it over the scene's, and `"standingShadeColor"`/`"standingShadeAmount"`,
  its shade's hue in place of the scene's, on every mesh but the ground, a
  ground layer's floor and the road, so a ground tuned to a picture keeps
  its light; and `"standingBounce"`, the sunlit ground's light on it, of
  `"standingBounceColor"`, by how far a face looks down, upright ones
  `"standingBounceSides"` of it and more within `"standingBounceRise"`
  metres of the ground, a fifth of it over ground its layer is off and under
  half over a shadow) and `"rim": {"color", "strength", "power"}` (a face's colour lit
  where it turns from the camera, by the light on the ground), and
  `"lightRamp": {"shade", "turn", "lit", "edge", "softness", "amount",
  "highlight", "grain", "grainPixels"}` (E61b: the light on a face tinted
  by where its sun's lit share falls, three designed hues at the light's
  own luminance, in place of the shade's tint, and the share of the sun's
  highlight kept; E66d: a grain fixed to the surface on the faces in its
  shade, a few pixels wide),
  and `"meshPaint": {"strokes", "strokeMetres", "edges", "flatten",
  "reach"}` (E61d: on a mesh, a brush's strokes laid on in the world,
  gone under a few pixels wide, a painted light along the edges that
  bulge, and its maps drawn toward their mean round the point),
  each none unless named, and a scene that names none draws to the bit
  as before;
  `"ambientOcclusion": {"radius", "strength", "distance"}`
  (`set_ambient_occlusion`, `AmbientOcclusion`, E29) darkens the opaque
  picture where things crowd each other, under and round what stands on
  the ground and in corners, read off the depth the picture was drawn
  with (by horizons, GTAO's, a texel a pixel, blurred within each
  surface and laid on a sample of the target at a time, each sample the
  occlusion of the surface it is on; a band narrower than some two and a half pixels of
  the screen, on a surface seen edge on or far away, fades), before what
  is seen through is drawn, a 16-pixel tile at a
  time and only where a tile has something to darken — the fill's share
  of each pixel's light, which the object program leaves in the target's
  alpha while it is on and the occlusion sets back to 1, and the sun's too
  (`set_raster_debug`'s `ambientOcclusionSun` at
  0 is the fill's alone, E32's) — raster only and none unless named;
  `"skyReflection"` (0 to 4, `set_light_style`, E30) has what is not a
  metal reflect the fill — the sky's light above, the bounce below, a
  horizon between as sharp as it is smooth — times its Fresnel share, held
  down as it roughens and none when matte (1 its own share, more a
  lacquer's), raster only and none unless named; `"haze": {"color",
  "amount", "start", "distance", "degrees"}` (`set_haze`, E35) takes
  what the Game view sees past its start toward the light a level
  surface of its colour gets, and a physical sky so near the horizon,
  and `"clouds": {"cover", "height", "size", "softness", "shadow",
  "offset"}` (`set_clouds`, E35) is a layer of them, drawn in a physical
  sky, whose shadows lie under them in either view, its pattern moved
  by `offset` (a game's wind) — drawn as a picture's with `"detail"`
  (the octaves it sums, fewer rounder), `"litColor"` and `"shadeColor"`
  (a band along each cloud's lowest edge, E44), drawn long by
  `"stretch"` (that many times as long as wide, along `"stretchAlong"`,
  an [x, z]) and `"bend"` (winding), and drawn as cloud is by
  `"thickness"` (seen through where thin and lit through its depth, its
  core the shade colour and no band) and `"wisps"` (frayed into fibres
  along its length, E50), or, with `"model": "volumetric"` (E51), a
  volume of them marched by rays (`CloudVolume`, Nubis's way): heaps,
  towers or streets in a shell from `height` to `"top"` metres over the
  planet's curve, where a weather says (`"contrast"`, `"weatherSize"`,
  drawn long by `stretch`), shaped by a noise every `size` and worn by a
  finer one (`"detailSize"`, `"erosion"`), `"kind"` flat to towers,
  `"density"`, `"cells"`, lit by the sun through the air at their height
  (red from below at sunset, `"forward"` its silver lining), the sky
  above and the ground below (`"ambient"`; `litColor` and `shadeColor`
  tint the two; `"paint"`, `"paintEdge"` and `"paintSoftness"`, E61c,
  step the sunlight that reaches a point into a lit and a shade side,
  and `"strokeStretch"` draws the erosion long along the clouds, as
  strokes), marched at half the Game view's size and laid into the
  frames before, the sun's disk seen only through what passes, and its
  shadows marched toward the sun into a map round the camera — and
  `"distanceTint":
  {"color", "amount", "start", "distance"}` (`set_distance_tint`, E44)
  multiplies the light of what is far by a colour, keeping its light and
  shade (the desert's far dunes turned red), before the air and the
  haze, its `"flatten"` (E61a) drawing that light and shade toward a
  level face's by the same curve, so far hills read as flat shapes, and
  `"air": {"density", "heightMetres", "start", "amount", "color",
  "sky"}` (`set_air`, E89) draws one air in their place, as games draw
  it: what a point sends is taken down by the air between it and the
  eye, thicker near y = 0 (an exponential falloff with height, its
  optical depth exact along the line), and the air's light added, the
  painted sky's own at the horizon in that direction with the sun's
  glow, eased in Oklab so a far orange pales by its own hue; all of it
  by the far plane, so the ground drawn to it meets the sky (`AirGlsl`,
  in the object and world-cube programs; `set_raster_debug`'s `air`
  off draws the haze and tint again), and `"mist": {"density",
  "heightMetres", "start", "end", "amount", "color", "wisps"}`
  (`set_mist`) lays a second, low layer under it, by the same sum: one flat
  colour that fills hollows and leaves crests clear, none at hand and none
  far off, in the object and sea programs (`set_raster_debug`'s `mist` off
  takes it away; no switch of `GroundProgram`'s, since a game turns it on
  and off by the hour), and a physical sky's `"paint": {"zenith", "middle",
  "middleDegrees", "horizon", "amount", "glow", "glowDegrees", "brightness"}`
  (`set_sky_paint`, E44) draws a painter's gradient in place of the
  atmosphere's sky, each colour lit as a level surface of it,
  `brightness` times over (E108), with the
  sun's own light round the sun, the atmosphere still lighting the
  scene, and its `"stars": {"amount", "density", "size"}` (`set_sky_stars`, E46)
  points of light fixed to the sky's directions, a pixel or two each, the
  brightest six times a white level surface's light, under the clouds,
  its `"milkyWay": {"amount", "color", "heart", "degrees", "height",
  "toward"}` (`set_sky_milky_way`) a soft band of light across the sky in
  the paint's own way, hidden by a bright sky as the stars are, and its
  `"moon": {"amount", "hour", "dayOfYear", "degrees", "color", "shade",
  "brightness", "glow", "glowDegrees"}` (`set_sky_moon`) a disk of its own
  that lights nothing, where the sun would stand at that hour, so it can
  rise behind the hills while the sun still lights the scene
  (`set_raster_debug`'s `nightSky` off draws neither),
  and its `"grain"` and `"grainPixels"` (`set_sky_paint`, E66e) a grain
  over the sky and its clouds, fixed to the sky's directions, least on
  white and none on a night's black,
  and `"heatShimmer": {"amount", "start",
  "degrees", "phase"}` (`set_heat_shimmer`, E38) draws far ground and
  the sky by the horizon a little off their place by a climbing wave,
  and `"mirage": {"amount", "degrees", "start", "patchMetres", "phase"}`
  (`set_mirage`, E43) has far ground below the view's level that the
  view meets at less than `degrees` show what stands over it mirrored,
  the sky and a far ridge upside down, as hot air over the ground turns
  those rays up (the graze read off the frame's depth two pixels up and
  down, the mirror the picture where the turned ray points, once what is
  opaque is drawn and before what is seen through), in patches,
  shimmering by its `phase`,
  and `"sunShafts": {"amount", "color", "start", "distance"}`
  (`set_sun_shafts`, `SceneRendererSunShafts.cpp`) warms the air on the
  sun's side, the shade of objects and dunes left in it, from `start`
  metres before the eye (walked at half the picture's size; off with the
  player's soft shadows), each raster and none unless named; the
  camera's `"bloom"` spreads a
  raster frame's brightest pixels too (E38, a pass over the finished
  Game view), and its `"grain"` and `"grainSize"` lay a fine grain of
  one tone over it in the same pass, new every frame (E66a), and its
  `"ink"`, `"inkPixels"`, `"inkReach"` and `"inkCrease"` an ink line
  round what stands, read off the frame's depth at silhouettes and
  creases (E66c); a
  physical sky's
  sun is a disk to its shadows (`sunAngularDiameter`: cone-sampled shadow
  rays, and in raster `SunShadowMap::SetSunCone`'s percentage-closer soft
  shadows, M2c), and `"shadowAngularDiameter"` (`set_light_style`, E30)
  gives the raster shadows a disk of their own under any sky, the sun
  drawn as it was; what is far is seen through its air (the aerial
  perspective: the atmosphere's per-metre tables by direction and distance,
  `AerialPerspectiveGlsl`, applied by the object shader and by the traced
  picture's composite at the depth raster drew, its distances times the
  sky's `"distanceScale"`), and `"sunTime": {"hour", "latitude",
  "dayOfYear", "north"}` (`set_sun_time`, `SunPosition`) puts the sun where
  it stands at that hour;
  `render_frames {"count", "seed"}` holds a still picture at exactly that many
  samples, and `capture_frames {"count", "directory"}` writes that many
  consecutive frames as PNGs while the game steps exactly 1/60 s a frame;
  `set_lighting`); an
  entity's `roughness`, `emissive` (times its `emissiveIntensity`) and `opacity`
  add a highlight, a glow and see-through, drawn in a second pass back to front;
  `metallic` makes it a metal (its colour is its reflection's; the tracer's lobe
  gets back its multiple scattering, `SpecularAlbedo.h`), `normalMap` and
  `metallicRoughnessMap` are glTF's maps, read as data, with no vertex tangents; a `.glb`/`.gltf` mesh (`GltfLoader`, on the vendored
  cgltf) is a `Mesh` of `MeshSection`s, each drawn and traced in its own
  `MeshMaterial`, which the MeshRenderer tints, dims and adds its glow to, its
  embedded images served by `AssetService` as `<mesh>#image<n>` (M3b); one
  with a skin or a clip is rigged (`MeshRig.h`, 
  its nodes, one palette of its skins' joints, four joints and weights a
  vertex, every clip's translation, rotation and scale channels), its own
  vertices its rest pose, and an object with an Animator plays its clips
  (`AnimatorState`, `Animation.h`: posed on the CPU, crossfaded, advanced
  by `SceneService::Step` before the behaviours run, so a stopped world
  shows the clip's first frame), skinned on the GPU once a frame its pose
  changed into a mesh of its own by transform feedback (`SkinningPass`,
  D5), which every raster pass then draws as any mesh, alone, culled,
  picked and outlined by the box its pose fills; a traced frame traces
  its rest pose (D3);
  What a material is made of: a coat of its own
  (`coat`, `coatRoughness`, -1 the scene's; a glTF part's
  KHR_materials_clearcoat, or a library's name in its extras, makes its coat
  its own), the scene's coat held off what is rough itself, every coat's and
  metal's Fresnel held to its roughness; a sheen (`sheen`, a glTF part's
  KHR_materials_sheen), a soft light at the edge in the face's light; a
  metal's reflection blurred by its perceptual roughness; glass that
  reflects two and a half times its Fresnel share over what it lets
  through, its highlight whole, and with a coat of its own reflects by the
  coat's roughness; glass 0.3 rough or more is frosted, in raster: what is
  behind it is read from `BehindGlass` (the light so far where it stands, at
  half the size, its mips the blur), spread by its roughness squared, it
  writes its depth, with no face left out as other glass's far sides are, and it
  mirrors its Fresnel share once, or as much of it as
  its coat weighs, the sun on that coat a patch of one brightness with a sharp
  edge, thirty degrees times its roughness either way (`CoatSunPatch`), over
  none of its normal map's relief, and what it lets through and what its joints
  tint are lost toward its edge, which is its own colour (`SeenInFrost`);
  a shine painted on glass (a glTF part's extras' "shine"), two soft bands
  aslant it on its own UVs, which slide as the eye goes round it, fade in the
  shade, by night and far off, and are not seen from behind (`GlassShine`);
  and a micro detail (`detail`, a glTF
  part's extras' "detail"), a grain or a brushed relief in the object's
  frame laid on by the screen's derivatives where it spans a few pixels;
  `transmission` and `ior` make glass, which the tracer refracts through (a
  crossing is not a bounce) and shadows dimmed by, and raster and a
  0-bounce trace draw see-through by Fresnel (M3c); a real-time traced
  picture gets the screen's texture back from an albedo GL draws at the
  target's size (M4a; by a program of its own, nearest first, a game-made
  mesh whose sections differ in colour alone drawn whole with its colours a
  vertex, M6c), and its denoiser is guided through smooth glass and
  mirrors by what is seen in them, sharp reflections kept from it (M4b), and
  its paths end in a world-space radiance cache they fill (M5a), and its
  first points take the glows' diffuse light from ReSTIR reservoirs (M5b);
  its texture repeats
  `tilingX` by `tilingY` times across the mesh, and `stochastic` hides the
  repeats (hex-tiling in the object shader); `sunIntensity` and `exposure`
  can light past white, and a tone curve rolls that off instead of clipping). `GameHost`
  owns which of the two views is live, the `EditorCamera` the Scene view is looked
  through and the pointer navigation that drives it, and hands all of it to the
  running game as a `GameFrame` — for its step as well as its draw.
- Saves: what a player does is never the project. GameHost hands a game a folder
  for its saves just before Load (`IGame::UseSaveDirectory`). A player's is
  `saves/` in its own data folder, and of a game that names a Steam app one
  further in, `saves/<AccountID>`, so two people of one computer keep their own
  and neither's Steam Cloud takes the other's (`src/Player/AccountSaves.h`; the
  first account takes what lay in `saves/`), a dev export's in `<title>-dev` as
  a prod one's in `<title>`. The editor's Play keeps a project's in the editor's
  own data, `work/game-saves/<project id>/` (`Constants::GameSavesDir`), from
  Play to Play until `clear_game_saves`; no export and no other session's editor
  shares it. `Infrastructure/SaveFiles.h` writes there atomically, read
  back, with rolling backups, and reads back the newest whole copy.
- Persistence: a project is a DIRECTORY holding `project.json` (the manifest: id,
  title, the `module` that runs it, as a stem (`game`; `.dylib` or `.dll` is the
  platform's) — a manifest naming none is no project's — and optionally a `build`
  argv plus the `product` it leaves — the paths relative to the directory — and
  a `"version"`, a whole number from 1 the project raises itself, which names
  its export), plus whatever its game keeps beside that and reads and
  writes itself (`IGame::Load`/`Save`; the editor never does) — `src/` and
  `scene.json` for a SceneGame, Cities included, written whole or not at all
  (`SaveFiles::WriteAtomically`, as the manifest is), since every edit of the
  editor's writes it. The manifest is what makes the
  directory a project: without a readable one it is not listed and does not open,
  and there is no older format to fall back to. Every project is named by its
  path in ONE list, `Constants::KnownProjectsFile()` (`{"version": 2, "projects":
  [{path, trustedCode}]}`), beside the code trusted to run in it
  (`ProjectService::IsActiveCodeTrusted`); nothing scans a folder for projects.
  New Project makes a directory in `Constants::ProjectsDir()`, writes its manifest
  and lists it at once; any other directory is listed when it is opened by path.
  Home's delete moves the directory to the system's trash (the Trash, the Recycle
  Bin) and drops it from the list. LocalDataService and
  ProjectService own the manifest; a game writes its own files through
  `IGame::Save`, which `GameHost::Clear` calls on the way out. The Home list
  only says which directory: `ProjectService::OpenProject` reads the project
  again when it opens, so the scene the AI is shown and the one written back
  on the way Home are the file the game loaded.
