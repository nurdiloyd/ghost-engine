#pragma once
#include "Contexts/Game/GroundLayerGlsl.h"
#include "Contexts/Game/HeightfieldGlsl.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <string>

// The sun's shadow, for whichever renderer wants one: the AI scene's
// SceneRenderer, and a game's own renderer beside it. It lives here, with
// MeshLibrary and DynamicMesh, because nothing in it knows what is being drawn:
// the depth pass draws any vertex array whose position is attribute 0 (the
// MeshAttribute layout both of those share), and the receiving end is one GLSL
// function over a sampler and a matrix.
//
// A renderer owns one, as it owns its MeshLibrary: builds it in its own
// Load/EnsureResources and releases it in its own Unload/Shutdown. One game runs
// at a time, so one map each costs nothing and needs no service.
//
// The shadow is up to MaximumCascades maps of regions of the world, nearest
// first (sands-engine.md E5b): a small one in fine texels where the camera
// looks closely, and wider ones in coarser texels further out, so a shadow
// reaches far without the near ones going soft. A receiver takes the first
// region that holds it. Each map is a layer of one array texture.
//
// A frame, in this order:
//
//     shadowMap.PlaceCascades(sunDirection, regions, count);
//     for each cascade
//         shadowMap.BeginCasters(cascade);              // binds its map
//         for each caster (LightViewProjection(cascade) culls them)
//             shadowMap.SetCasterModel(model);
//             ...bind its vertex array and draw it, as the renderer always does
//         shadowMap.EndCasters();                       // the target is back
//
//     glUseProgram(litProgram);
//     shadowMap.BindReceiver(litProgram, unit);         // then the lit pass
//     ...
//     shadowMap.ReleaseReceiver(unit);
//
// and the lit program's fragment shader has ReceiverGlsl() spliced in after its
// #version line, which gives it SunVisibility(worldPosition, worldNormal): how
// much of the sun reaches a point, from 0 to 1.
//
// MAIN THREAD ONLY, like every other GL object here.
class SunShadowMap
{
public:
    // 4096 texels across the Game view's first region of 24 m is 0.6 cm
    // each (graphics-quality.md M3). At 2048 a texel was two pixels of a
    // picture taken from 7 m and four from 2.5 m, and the edge of a shadow
    // stood in teeth that wide, which no filter a few texels across takes
    // out: only texels do.
    static constexpr int DefaultMapSize = 4096;

    // The most regions a frame's shadow has, each a map of its own.
    static constexpr int MaximumCascades = 4;

    // The part of the world the map covers: a sphere, seen by the sun as the
    // square around it.
    struct Region
    {
        glm::vec3 center = glm::vec3(0.0f);
        float radius = 1.0f;
        // The slice of a camera's view the sphere is round (AroundViewSlice),
        // if it is one: then only what that slice sees takes its shadow from
        // this region, and only what can cast onto that is drawn into it,
        // which is far less than the sphere holds. sliceFar is 0 for a region
        // that is no slice, which shadows everything it holds.
        glm::vec3 sliceEye = glm::vec3(0.0f);
        glm::vec3 sliceForward = glm::vec3(0.0f, 0.0f, -1.0f);
        glm::vec3 sliceUp = glm::vec3(0.0f, 1.0f, 0.0f);
        float sliceTangentHalfVertical = 0.0f;
        float sliceAspect = 1.0f;
        float sliceNear = 0.0f;
        float sliceFar = 0.0f;
        // The heights between which everything that can take a shadow lies:
        // the slice is cut to them first, so its view below the ground and
        // into the sky casts nothing into it.
        float sliceBottom = -1e30f;
        float sliceTop = 1e30f;
    };

    // A region that follows a camera: centred on the point it looks at, a
    // multiple of its distance from that point in radius, and never smaller
    // than the minimum, so zooming out keeps showing shadows rather than the
    // edge of the map, and zooming in keeps them sharp.
    static Region AroundCamera(const glm::vec3& focusPoint, const glm::vec3& eyePosition, float radiusPerDistance,
                               float minimumRadius);

    // The smallest sphere round a slice of a camera's view: what it sees from
    // `nearDistance` to `farDistance` ahead, through a lens of that vertical
    // half-angle's tangent and aspect. Its radius does not change as the
    // camera turns, so a shadow drawn from it does not shimmer when it does.
    static Region AroundViewSlice(const glm::vec3& eyePosition, const glm::vec3& forward, const glm::vec3& up,
                                  float tangentHalfVertical, float aspect, float nearDistance, float farDistance);

    // The map is square; its side in texels is fixed for the life of the
    // object. A small world wants no more than the default; a large one seen
    // at a small scale asks for more.
    explicit SunShadowMap(int mapSize = DefaultMapSize);

    // Builds the depth texture, its framebuffer and the depth program. The GL
    // context must be current. May be called inside a bound target: the draw
    // framebuffer it found is bound again before it returns.
    void Initialize();
    void Shutdown();

    bool IsReady() const { return ready; }
    int MapSize() const { return mapSize; }
    // The maps made again at another size, 256 to 8192 texels across, when it
    // is not the size they have. Called while the context is current and no
    // caster pass is open.
    void SetMapSize(int requestedMapSize);

    // This frame's regions, nearest first (at most MaximumCascades): works out
    // the sun's view of each, which LightViewProjection answers and every
    // later call reads until the next. `sunDirection` is a unit vector
    // pointing AT the sun.
    void PlaceCascades(const glm::vec3& sunDirection, const Region* regions, int count);
    int CascadeCount() const { return cascadeCount; }

    // Starts one cascade's depth pass: binds its map with its own viewport and
    // no scissor (a target's scissor is its own size, and would clip the map
    // to it), clears it, and makes the depth program current with the bias
    // on. Notes the framebuffer, viewport and scissor it found, for
    // EndCasters.
    void BeginCasters(int cascade);

    // Before each caster's draw call: the caster's model matrix. The draw is the
    // renderer's own — glDrawArrays, glDrawElements or DynamicMesh::Draw —
    // since only the position attribute is read.
    void SetCasterModel(const glm::mat4& model);

    // Between the two, whether the draws that follow are of copies drawn
    // instanced (objects of a group, mesh particles), each bringing its
    // model matrix as MeshAttribute::InstanceModel's attributes, instead of
    // SetCasterModel's.
    // EndCasters turns it off.
    void SetCastersInstanced(bool isInstanced);

    // Between the two, that the draws that follow are of a heightfield's
    // nodes (HeightfieldGlsl), its levels chosen from `eye` and its samples
    // bound on HeightfieldGlsl::SamplesUnit, with `isDetailOn` its detail on
    // its two units too (E19a), and its fine window as `fine` says, its
    // texture on HeightfieldGlsl::FineSamplesUnit (E58), so it casts the
    // ground that is drawn; null draws meshes again. EndCasters turns it off.
    void SetCastersHeightfield(const HeightfieldSpec* spec, const glm::vec3& eye, bool isDetailOn, bool isCubic,
                               const HeightfieldGlsl::FineUse& fine);
    // The depth program's heightfield uniforms, for whoever draws the nodes:
    // a pass says which of its draws bring fine nodes (UseFineNodes).
    const HeightfieldGlsl::Locations& CastersHeightfieldLocations() const { return heightfieldLocations; }

    // With it, that a ground layer with a round edge lies on the heightfield
    // (GroundLayerGlsl, sands-engine.md E57), its chunks, its texels and its
    // coverage bound on GroundLayerGlsl's three units, so the ground under
    // that edge is cast as it is drawn; null, that none does. EndCasters
    // turns it off.
    void SetCastersGroundLayer(const GroundLayerSpec* spec);

    // Ends the depth pass: the bias off, and the framebuffer, viewport and
    // scissor BeginCasters found put back. The depth program stays current;
    // the lit pass chooses its own.
    void EndCasters();
    // A part cut out by its image's alpha (graphics-quality.md M5), drawn
    // between these by a program of its own at `model` (or its copies',
    // instanced), its UVs laid on by `uvTransform`; EndCutout puts the depth
    // program back.
    void BeginCutout(GLuint image, float cutoff, const glm::mat3& uvTransform, const glm::mat4& model,
                     bool isInstanced);
    void EndCutout();

    // The sun's view-projection of a cascade's region, as PlaceCascades worked
    // it out.
    const glm::mat4& LightViewProjection(int cascade) const;
    // What a caster is culled against before its draw into a cascade: the
    // sun's view of its region, or for a slice only the part of it that can
    // cast onto what the slice sees, widened by the filter's reach.
    const glm::mat4& CullViewProjection(int cascade) const;
    // Whether a caster, a sphere in the world (centre, radius), can cast
    // nothing onto what a cascade's slice sees: wholly behind one of the
    // slice's planes (its view, cut to the heights) that the sun's light does
    // not cross inwards, so that its shadow, which runs away from the sun,
    // never comes back in. Tighter than CullViewProjection's box where the
    // sun crosses the slice at a slant. False for a cascade that is no slice.
    bool IsCasterOutside(int cascade, const glm::vec4& sphere) const;

    // The receiving end, without a #version line: splice it into a fragment
    // shader after its own. Declares u_shadowMap, u_shadowCascadeCount, and
    // for each cascade u_lightViewProjection, u_shadowNormalOffset and
    // u_lightNormalMatrix, and defines
    //     float SunVisibility(vec3 worldPosition, vec3 worldNormal)
    // and, for a fragment stage under a sun with a disk to set before it asks,
    //     g_shadowTurn = ShadowTurnAt(gl_FragCoord.xy);
    // without which every pixel takes the same taps and a penumbra is copies
    // of an edge and not a ramp. The normal must be the surface's own: each
    // tap follows the plane it describes, towards the sun, so a surface the
    // sun grazes does not shadow itself.
    static const char* ReceiverGlsl();

    // Hands a receiving program this frame's shadow: the sampler's texture
    // unit, each cascade's view-projection (and the normal matrix taken from
    // it) and normal offset as uniforms, and the maps bound on that unit.
    // The program must be the one in use. The unit is the caller's to choose,
    // and must not also carry another sampler type: two sampler types on one
    // unit are an error at every draw. So must the unit kRawDepthUnitOffset
    // past it, which the soft shadow's raw depth is read from. Leaves texture
    // unit 0 active, as a renderer drawing its own textures expects.
    void BindReceiver(GLuint program, int textureUnit) const;

    // Unbinds the map from the unit BindReceiver used. A 2D pass over the
    // window draws with unit 0 active and binds its own texture there, so this
    // only tidies; a renderer calls it when its passes are done.
    void ReleaseReceiver(int textureUnit) const;

    // A sun with a disk (photoreal.md M2c): the tangent of its angular radius,
    // with which every receiver's shadow is softened as the disk softens it
    // (percentage-closer soft shadows); 0, the default, keeps the point sun's.
    // When it is not 0, BindReceiver also binds the map, through a sampler
    // that compares nothing, kRawDepthUnitOffset units past its own.
    void SetSunCone(float coneTangent) { sunConeTangent = (coneTangent > 0.0f) ? coneTangent : 0.0f; }
    static constexpr int kRawDepthUnitOffset = 6;

private:
    // The most texels of a cascade's map a soft shadow's lookup reaches.
    float SoftReachTexels(int cascade) const;
    void PlaceCasterPlanes(int cascade, const Region& region, const glm::vec3& sunDirection);
    // What its texture and framebuffer are kept under for the window's next
    // shadow map of this size (GLKeep).
    std::string KeptKey() const { return "SunShadowMap/" + std::to_string(mapSize); }

    int mapSize = DefaultMapSize;
    bool ready = false;

    GLuint depthProgram = 0;
    GLuint cutoutProgram = 0;
    GLint locationLightModelViewProjection = -1;
    GLint locationLightViewProjection = -1;
    GLint locationInstanced = -1;
    HeightfieldGlsl::Locations heightfieldLocations;
    GroundLayerGlsl::GridLocations groundLayerLocations;
    // A layer a cascade.
    GLuint depthTexture = 0;
    GLuint depthFramebuffer = 0;

    // Each cascade's, as PlaceCascades worked them out: the sun's
    // view-projection, how far a receiver is pushed out along its normal (a
    // texel and a half), and the metres a texel and the depth range span.
    int cascadeCount = 0;
    int activeCascade = 0;
    glm::mat4 lightViewProjections[MaximumCascades];
    glm::mat4 cullViewProjections[MaximumCascades];
    float normalOffsets[MaximumCascades] = {};
    float texelMetres[MaximumCascades] = {};
    float depthRangeMetres[MaximumCascades] = {};
    // How far aside of a point its lookup reaches, in metres: a caster that
    // far outside a slice still takes some of the sun from what is in it.
    float reachMetres[MaximumCascades] = {};
    // The view depths a slice's cascade shadows, and the camera they are
    // measured from; a cascade that is no slice shadows every depth.
    glm::vec2 sliceDepths[MaximumCascades];
    // IsCasterOutside's planes, inward, a slice's at most six and two.
    static constexpr int MaximumCasterPlanes = 8;
    glm::vec4 casterPlanes[MaximumCascades][MaximumCasterPlanes];
    int casterPlaneCounts[MaximumCascades] = {};
    glm::vec3 viewEye = glm::vec3(0.0f);
    glm::vec3 viewForward = glm::vec3(0.0f, 0.0f, -1.0f);

    // What BeginCasters found bound, for EndCasters to give back.
    GLint targetFramebuffer = 0;
    GLint targetViewport[4] = {0, 0, 0, 0};
    GLboolean targetScissorEnabled = GL_FALSE;

    // The disk's (SetSunCone).
    float sunConeTangent = 0.0f;
    mutable GLuint rawSampler = 0;
};
