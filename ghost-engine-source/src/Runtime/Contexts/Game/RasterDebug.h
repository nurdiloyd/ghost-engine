#pragma once

// What a raster frame may leave out, to measure what each part costs
// (sands-engine.md E18): set by set_raster_debug, which only a build with the
// agent server registers (a Debug editor, a development export), and read by
// every SceneRenderer each frame. Everything on is the picture a game ships;
// nothing here is saved, and a restart puts it all back. MAIN THREAD ONLY.
struct RasterDebugSettings
{
    // The sun's shadow looked up by what it falls on. Off, everything is
    // lit as if nothing stood in the sun's way; the cascades are still drawn
    // (the *Cast switches leave those out).
    bool sunShadows = true;
    // A physical sky's sun as a disk (photoreal.md M2c): percentage-closer
    // soft shadows. Off, the point sun's nine-tap filter.
    bool softShadows = true;
    // The texels across each of the sun's shadow maps, 1024 to 8192; 0, the
    // engine's own (SunShadowMap::DefaultMapSize).
    int shadowMapSize = 0;
    // A heightfield's far shadow, past the cascades (TerrainShadow,
    // graphics-quality.md M3).
    bool terrainShadows = true;
    // The shade dust casts (DustShadow, sands-engine.md E121).
    bool dustShadows = true;
    // The shadow of what stands on a surface, read off the frame's depth
    // (graphics-quality.md M3).
    bool contactShadows = true;
    bool floorMirror = true;
    // The weather on the screen itself (ScreenWeather).
    bool screenWeather = true;
    // The sky all round as what is reflected (graphics-quality.md M3); off,
    // the fill's one colour, as before.
    bool skyCube = true;
    // The world drawn into that cube round the camera, a face a frame: the
    // ground, the objects and the sea a metal and a sky reflection show, under
    // the horizon too (graphics-quality.md M3); off, the sky alone.
    bool worldCube = true;
    // The fill taken from that cube: the light from every way a face looks
    // (graphics-quality.md M5's list); off, the scene's one fill or its
    // sky-and-ground two, as with the world not in the cube.
    bool cubeFill = true;
    // The shine painted on glass (MeshMaterial::shine), times this: 0 none.
    float glassShine = 1.0f;
    // The light of the haze (graphics-quality.md M4): the lamps' glow along
    // the view, and the sun's shafts, its light scattered forward where the
    // cascades say it reaches.
    bool lampGlow = true;
    bool sunShafts = true;
    // A closed mesh's back faces left out (graphics-quality.md M2); off, every
    // face drawn, as it was.
    bool cullBackFaces = true;
    // What is opaque and drawn alone drawn nearest first, so what stands in
    // front hides the rest before it is lit; off, in the scene's own order, as
    // it was.
    bool nearestFirst = true;
    // How many of those, the nearest, have their depth laid down before any
    // is lit, so a mesh's own hidden parts are not lit either: in a room or a
    // vehicle that is one mesh, most of what is hidden is its own. 0, none, as
    // it was. Not all of them, since each is drawn twice for it: a city's
    // thousands would cost the CPU more than their far ones hide.
    int depthFirst = 256;
    // The picture's depth reversed, near at 1 and far at 0 (DepthRange.h,
    // graphics-quality.md M2); off, the GL's own, as it was.
    bool reversedDepth = true;
    // A game's UI layer drawn at the window's own pixels when the picture is
    // shown larger than it is drawn (graphics-quality.md M2); off, in the
    // picture and made larger with it, as it was.
    bool uiAtWindowPixels = true;
    // The share of the sun's light the occlusion takes, 0 to 1
    // (graphics-quality.md M3); 0, none, the fill's alone, as E32 had it.
    float ambientOcclusionSun = 1.0f;
    // The occlusion's slices through a texel, 1 to 8, and its steps along
    // each side of one, 2 to 12 (graphics-quality.md M3).
    int ambientOcclusionSlices = 6;
    int ambientOcclusionSteps = 8;
    // The occlusion worked out at half the target's size, as it was, to
    // price the whole size (graphics-quality.md M3).
    bool ambientOcclusionHalfSize = false;
    // What the occlusion raises a point's open share to, 1 to 4.
    float ambientOcclusionPower = 3.0f;
    // The least a point is crowded and the occlusion darkens it at all, 0
    // to 0.45: more, and a band is thinner.
    float ambientOcclusionCut = 0.3f;
    // The occlusion's steps read at texels' middles, as they were, and not
    // between texels; and what its bias is times, 0 to 2.
    bool ambientOcclusionAtTexels = false;
    // The occlusion's blur; off, each texel's own estimate, pattern and all.
    bool ambientOcclusionBlur = true;
    // The texels the occlusion's pattern repeats over each way, 2 or 4.
    int ambientOcclusionPattern = 2;
    // The fewest texels of the screen an occlusion band is drawn across, 0
    // to 8; 0, any, as it was.
    float ambientOcclusionLeastPixels = 2.4f;
    // The occlusion laid on a sample at a time; off, a pixel's one value on
    // all its samples, as it was.
    bool ambientOcclusionPerSample = true;
    float ambientOcclusionBias = 1.0f;
    // The points the occlusion weighs between each step and the one before,
    // 0 to 4; 0, the steps alone.
    int ambientOcclusionBetween = 3;
    // The occlusion worked out in full only where a first, rough look found
    // something; off, everywhere.
    bool ambientOcclusionFirstLook = true;
    // The widest the occlusion's radius is drawn, a share of the picture's
    // height, 0.01 to 0.1.
    float ambientOcclusionReach = 0.05f;
    // The air between the camera and what it sees (photoreal.md M6a).
    bool aerialPerspective = true;
    // A scene's haze over distance and its clouds, in the sky and their
    // shadows (Sands E35). Off, none, whatever the scene asks.
    bool haze = true;
    bool clouds = true;
    // The pictures painted on surfaces (SceneDecals.h). Off, none.
    bool decals = true;
    // A scene's painted sky and its tint over distance (Sands E44). Off,
    // neither, whatever the scene asks: the atmosphere's sky, the far world
    // in its own colours.
    bool skyPaint = true;
    bool distanceTint = true;
    // A scene's one air (Sands E89). Off, the haze and the tint over distance
    // the scene names in its place, as before it.
    bool air = true;
    // A scene's low mist (Sands, 2027-01-02). Off, none, whatever the scene asks.
    bool mist = true;
    // A sky's stars (Sands E46). Off, none, whatever the scene asks.
    bool stars = true;
    // A sky's Milky Way and its moon. Off, neither, whatever the scene asks:
    // the sun's own disk again where it is the moon.
    bool nightSky = true;
    // The camera's bloom in a raster frame and the heat's shimmer (Sands
    // E38). Off, neither, whatever the scene asks.
    bool bloom = true;
    bool heatShimmer = true;
    // The camera's grain over the picture (Sands E66a). Off, none, whatever
    // the scene asks.
    bool grain = true;
    // The camera's ink line round what stands (Sands E66c). Off, none,
    // whatever the scene asks.
    bool ink = true;
    // The grain in a light ramp's shade (Sands E66d). Off, none, whatever
    // the scene asks.
    bool shadeGrain = true;
    // The grain in the sky (Sands E66e). Off, none, whatever the scene asks.
    bool skyGrain = true;
    // The heat's mirage (Sands E43). Off, none, whatever the scene asks.
    bool mirage = true;
    // The ground a scene's mirage reads, drawn as its parts alone: red the
    // share mirrored, green how flat the ground reads for it, blue how much
    // of what is mirrored there is farther than the ground. Off by default.
    bool mirageAlone = false;
    // A material's images: its texture, normal map and metal-roughness map.
    // Off, each draw is its colours alone.
    bool meshImages = true;
    // What is drawn into the sun's cascades, each kind on its own: the
    // scene's objects drawn alone, the copies drawn instanced (groups of
    // objects, mesh particles), the heightfields.
    bool objectsCast = true;
    bool instancesCast = true;
    bool heightfieldsCast = true;
    // An object that names a shadow mesh casts it, in the sun's cascades
    // and the lamps' maps (sands-engine.md E82). Off, every object casts
    // the mesh it is drawn with, as before: what a shadow mesh saves, and
    // what it changes of a shadow, told at one held frame.
    bool shadowMeshes = true;
    // Each cascade draws a heightfield from the level the picture draws the
    // nearest ground it shadows at (E19c). Off, every cascade draws it no
    // finer than half its samples, as E19a did.
    bool heightfieldsCastAsDrawn = true;
    // A heightfield's detail and the levels finer than its samples that draw
    // it (sands-engine.md E19a). Off, it is drawn from its samples alone.
    bool heightfieldDetail = true;
    // A heightfield's heights between its detail's samples by Catmull-Rom
    // (E22). Off, by the sampler's bilinear filter, as E19a read them.
    bool heightfieldCubic = true;
    // A heightfield's levels coarser than its detail read the detail's
    // heights spread over their quads (E49), so a wall that crosses the grid
    // at a slant is a slope a quad wide and its rim a line. Off, each point
    // reads the detail at its own place alone, a zigzag, as before E49.
    bool heightfieldSpread = true;
    // A heightfield's fine window (E58): the nodes that draw it, and the
    // pixels that read how much of it stands, which a ground layer on it is
    // cut by, and near the camera read its own height and slope a pixel at
    // a time, banked, the bank lit and held as the layer's lip is and the
    // ground in the shadow of its own banks. Off, it is drawn from its
    // detail, as before E58; the window is still kept and sent.
    bool heightfieldFine = true;
    // A pixel near the camera follows its view ray to the banked fine
    // ground where a bank is near (E58). Off, it reads the ground two steps
    // of Newton from where the mesh is, as if the ground were a plane:
    // what the march costs, and the mesh's own outline, to be seen.
    bool heightfieldFineMarch = true;
    // How many times its fine nodes are drawn, to price them: the depth test
    // passes none of the repeats' pixels, so what they cost is the vertex
    // stage's. Once at the least and no more often than the most below,
    // which set_raster_debug holds what it is given to and the renderer
    // what it draws.
    int heightfieldFineRepeats = 1;
    static constexpr int MostHeightfieldFineRepeats = 64;
    // A heightfield lit per pixel from the rises baked beside its detail
    // (E22). Off, from the detail's normal at the vertices, as E19a lit it.
    bool heightfieldPixelNormals = true;
    // A heightfield lit, where it has no detail, from a smooth surface
    // through its samples (E80): a cubic spline whose knots are the samples'
    // means in twos, its slope worked out exactly. The ground between the
    // samples is bilinear, so its slope jumps at every line of their
    // lattice, and a brink that lies across the lattice stands on one row of
    // samples and then the next: read half a sample either way (E40, for a
    // brink lit as a line) the light went down a ridge in steps, which a
    // ground layer's shade, ending in an edge since E70, drew as a stair;
    // a whole sample either way (E79) the steps were a third smaller. The
    // spline's slope has no step in it, and the shade's edge draws the
    // brink's line itself. Off, half a sample, as E40 lit it.
    bool heightfieldSmoothNormals = true;
    // A ground layer's floor's relief and polish held to what a pixel can
    // draw of a joint: past a few metres the joint's depth is its mean over
    // the pixel and not where one ray stops, and the polish leaves it by its
    // share. Off, each cut at a pixel's one reading, which flickers as the
    // view moves.
    bool floorHeldToPixel = true;
    // Every opaque mesh drawn as its triangles' edges (E79), to see what a
    // surface is drawn in. Off, the picture a game ships.
    bool wireframe = false;
    // A ground layer's marks (E19b). Off, it is drawn unmarked.
    bool groundMarks = true;
    // A ground layer's lines (E55) and its outline (E114). Off, none,
    // whatever the game wrote.
    bool groundLines = true;
    // A ground layer's contour lines (E66b). Off, none, whatever the game
    // wrote.
    bool groundContours = true;
    // A heightfield drawn by a program of its own, with what its scene leaves
    // out compiled out (GroundProgram.h), once it is in. Off, by the object
    // program, as everything else is: the same picture, to price the two
    // against each other and to hold one beside the other.
    bool groundProgram = true;
    // A scene's ambient occlusion (E29). Off, none, whatever the scene asks.
    bool ambientOcclusion = true;
    // The picture as that occlusion alone, white where nothing crowds a
    // point (and where nothing is drawn): what it does, to be seen. Off by
    // default, as nothing else here is.
    bool ambientOcclusionOnly = false;
    // An Animator's pose skinned and drawn (skeletal-animation.md D5). Off,
    // every rigged mesh is drawn in its rest pose, as a mesh of no rig is.
    bool skinning = true;
    // Once: the next pose skinned is read back from the GPU and set against
    // the CPU's skin of it (SkinningPass::CompareWithCpu), the largest
    // differences logged, and this off again. Off by default.
    bool checkSkinning = false;
    // A mesh's own maps block compressed as they load (sands-engine.md E65):
    // a colour map BC1 or BC3, a metal-roughness map and a normal map BC5. Off, every texture loaded from then on is
    // RGBA8 as before; one already in keeps its format until it is loaded
    // again (the project opened again).
    bool textureCompression = true;
    // The light grey, as a screen's colour, that plainParts and untextured
    // draw in.
    static constexpr float PlainGrey = 0.72f;
    // A mesh file's parts all in one plain grey, with none of their images,
    // metal or glow: a model's shape alone, as the model stage shows it with
    // its textures off. What is in no file's material is left as it is.
    bool plainParts = false;
    // A mesh file's triangles' edges drawn over its surface, the nearest
    // ones only, as the model stage shows its wire. Unlike `wireframe`, the
    // surface stays and hides what is behind it.
    bool partEdges = false;
    // Each surface drawn as one of its material's numbers (materials.md M0,
    // sands-engine.md E124), in the screen's own colours past the tone
    // curve, unlit but for a little shade by how it faces the camera: off;
    // its metallic, roughness, transmission or coat, each in eleven steps,
    // a step a tenth, black at 0 through purple, blue, sky, teal, green,
    // lime, yellow, orange and red to white at 1; or the three together,
    // red the metallic, green the roughness and blue the coat. What it
    // shows is what the light reads: a part's numbers times its maps, and
    // the scene's coat where it falls (none on the ground or a road). While
    // it is on, the frame's ambient occlusion, contact shadows, bloom,
    // shimmer, mirage, grain and ink are left out, so a colour on the
    // screen is the number's. Off by default.
    static constexpr int MaterialViewOff = 0;
    static constexpr int MaterialViewMetallic = 1;
    static constexpr int MaterialViewRoughness = 2;
    static constexpr int MaterialViewTransmission = 3;
    static constexpr int MaterialViewCoat = 4;
    static constexpr int MaterialViewChannels = 5;
    int materialView = MaterialViewOff;
    // The world with no paint on it: every mesh, the ground and the dust in
    // one matte light grey, lit, shaded, occluded and tone mapped as the
    // picture is, to see shapes and light apart from colours
    // (GameHost::SetUntextured). What an image cuts away stays cut away;
    // glass is solid and a glow is none, as the model stage's plain parts
    // are; the sky, the air, the sea, the lamps' light, a material's soft
    // light, signs' letters and the UI are as they were, and so is the light
    // off the painted world (the world cube is drawn in its own colours).
    // The ground's shade and its night keep how dark they are, in their
    // light's hue. A material view is drawn in its place, and the model
    // stage never is. Off by default.
    bool untextured = false;
    // With it, what stands in for triangles: normal maps, the shade a file
    // baked into its creases (the frame's own occlusion is always drawn),
    // micro detail, and the ground's ripples and grains. Off, shapes alone,
    // so a weak one has nothing to hide behind. Off by default.
    bool untexturedRelief = false;
    bool IsUntextured() const { return untextured && materialView == MaterialViewOff; }
};

RasterDebugSettings& RasterDebug();

// How the last raster frame drew its objects (scene-objects.md M3), which
// every SceneRenderer writes as it places them and get_state's game.render
// reads: drawn alone, drawn instanced with a group, or not drawn (past their
// draw distance, or with nothing to draw); the groups drawn instanced; and
// how many of those drawn are at each level of their lods, the nearest
// first. And its ParticleSystems (scene-objects.md M4): how many there are,
// the mesh particles placed (within their draw distance) and the puffs drawn,
// a batch's puffs among them, and the streaks among those (sands-engine.md
// E45). And the UI layer's parts that blurred what was
// behind them (game-ui.md M8). And its posed objects (skeletal-animation.md
// M4): those drawn in their Animator's pose, the joints they are skinned by,
// those skinned again this frame (a pose that changed) and their vertices,
// and the CPU milliseconds the poses and the skinning took. And the cells of
// the ground layers' lines that were outlined in the windows drawn
// (sands-engine.md E55), a window for each draw of a layer that has lines.
// MAIN THREAD ONLY.
struct RasterObjectCounts
{
    int alone = 0;
    int instanced = 0;
    int hidden = 0;
    int instancedGroups = 0;
    // Those whose depth was laid down before they were lit (depthFirst).
    int depthFirst = 0;
    int atLevel[5] = {};
    int particleSystems = 0;
    int meshParticles = 0;
    int puffs = 0;
    int streaks = 0;
    int backdropBlurs = 0;
    // The frame's lamps (graphics-quality.md M4), and whether they were
    // sorted into the view's clusters.
    int lamps = 0;
    bool areLampsClustered = false;
    // The lamps that cast this frame, and the atlas tiles drawn again.
    int lampShadowLamps = 0;
    int lampShadowTilesDrawn = 0;
    int posed = 0;
    int posedJoints = 0;
    // The joints those objects hold on points and write over their clips
    // (inverse-kinematics.md M3).
    int reaches = 0;
    int writes = 0;
    int skinned = 0;
    int skinnedVertices = 0;
    float poseMilliseconds = 0.0f;
    float skinMilliseconds = 0.0f;
    int groundLineCells = 0;
    // A heightfield's ground (sands-engine.md E58): the nodes the picture
    // drew of it after its cull, a part of a node drawn alone counted as
    // one, and their triangles; and each of the sun's cascades'. Of those,
    // the fine nodes, each counted once however often it is repeated
    // (RasterDebugSettings::heightfieldFineRepeats); the fine window's
    // texels of its first level baked and sent this frame and the
    // rectangles they lay in, each inside one square; the microseconds the
    // bake and the sending took; the detail samples that have a share,
    // counted while the window is read and 0 while nothing reads it (the
    // switch off, a texture refused), whatever it holds; and how far the
    // fine nodes reach.
    int heightfieldNodes = 0;
    int heightfieldTriangles = 0;
    int heightfieldCastNodes[4] = {};
    int heightfieldCastTriangles[4] = {};
    int heightfieldFineNodes = 0;
    int heightfieldFineCastNodes[4] = {};
    int heightfieldFineTexels = 0;
    int heightfieldFineSquares = 0;
    int heightfieldFineBakeMicroseconds = 0;
    int heightfieldFineSendMicroseconds = 0;
    int heightfieldFinePresent = 0;
    float heightfieldFineReachMetres = 0.0f;
    // The heightfields drawn, those of them drawn by a program of their own
    // (GroundProgram.h), and how many of those programs are linked.
    int groundDraws = 0;
    int groundDrawsByOwnProgram = 0;
    int groundPrograms = 0;
    // The pictures painted on surfaces that were in reach of the camera, and
    // how many images they are of (SceneDecals.h).
    int decals = 0;
    int decalImages = 0;
};

RasterObjectCounts& LastRasterObjects();

// What a raster frame's setting up costs the CPU, summed over every frame
// since the process began (sands-engine.md E82): two reads of get_state's
// game.render.work, a stretch of frames apart, price each step over that
// stretch, where a last frame's number would be one frame's chance. The
// microseconds the placing of the objects, the particles and the
// heightfields took before the sun's cascades are drawn, and the culling
// and the drawing of the cascades' casters after; of the heightfields',
// what its changed samples, its changed detail (baked, sent, and its
// heights and its nodes' measured again) and its fine window took, and
// the choosing of its nodes, with the chunks, the rectangles and the
// texels of the detail; what the ground layers' changes took in all, and
// of that their texels' (a chunk's coverage sent, the texels read,
// straightened and sent, with how many were straightened) and their
// marks', with their chunks and texels; what a layer's coverage took to
// measure as a game wrote its texels (outside the frame's drawing); and
// what the lamps' shadows took. A sum's timer reads the clock twice, so
// none stands round a texel. MAIN THREAD ONLY.
struct RasterWorkTotals
{
    long long frames = 0;
    long long placeObjectsMicroseconds = 0;
    long long placeParticlesMicroseconds = 0;
    long long placeHeightfieldsMicroseconds = 0;
    long long castersMicroseconds = 0;
    long long heightfieldSamplesMicroseconds = 0;
    long long heightfieldDetailBakeMicroseconds = 0;
    long long heightfieldDetailSendMicroseconds = 0;
    long long heightfieldDetailMeasureMicroseconds = 0;
    long long heightfieldFineMicroseconds = 0;
    long long heightfieldChooseMicroseconds = 0;
    long long heightfieldDetailChunks = 0;
    long long heightfieldDetailRectangles = 0;
    long long heightfieldDetailTexels = 0;
    long long groundLayerMicroseconds = 0;
    long long groundLayerTexelMicroseconds = 0;
    long long groundLayerMarkMicroseconds = 0;
    long long groundLayerCoverageMicroseconds = 0;
    long long groundLayerCoverageMeasureMicroseconds = 0;
    long long groundLayerReadMicroseconds = 0;
    long long groundLayerStraightenMicroseconds = 0;
    long long groundLayerSendMicroseconds = 0;
    long long groundLayerStraightTexels = 0;
    long long groundLayerChunks = 0;
    long long groundLayerTexels = 0;
    long long groundLayerMarkChunks = 0;
    long long groundLayerMarkTexels = 0;
    long long lampShadowMicroseconds = 0;
};

RasterWorkTotals& RasterWork();

// Adds the microseconds it stood for to one of RasterWork's sums.
class RasterWorkTimer
{
public:
    explicit RasterWorkTimer(long long& sum);
    ~RasterWorkTimer();

    RasterWorkTimer(const RasterWorkTimer&) = delete;
    RasterWorkTimer& operator=(const RasterWorkTimer&) = delete;

private:
    long long& sum;
    long long startMicroseconds = 0;
};
