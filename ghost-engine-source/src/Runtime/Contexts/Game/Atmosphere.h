#pragma once
#include <glm/glm.hpp>

#include <vector>

// A clear sky over a spherical planet, as Hillaire computes one ("A Scalable
// and Production Ready Sky and Atmosphere Rendering Technique", 2020;
// photoreal.md D4): Rayleigh and Mie scattering, ozone absorption, a
// Lambertian ground, every order of scattering by his isotropic multiple-
// scattering term. In physical units: the sun is an illuminance in lux at the
// top of the atmosphere, and what comes back is radiance in candela per square
// metre, per channel of the picture's linear RGB (photoreal.md D3).
//
// Its lookups are built on the CPU: a transmittance table, the multiple-
// scattering one, and the sky as the observer sees it in every direction (the
// sky-view table) — small enough (192 by 108) that one copy serves the raster
// background, the raster fill and the tracer's escaped rays alike, which
// therefore agree. The first two are the air's: they depend on the parameters
// alone, and are built (Compute) only when those change. The rest follow the
// sun, and are built again on their own when it moves (ComputeSun, about
// 35 ms), which a renderer does on a thread of its own (AtmosphereBuilder,
// sands-engine.md E6). They are kept in the sun's own frame, so only its
// elevation changes them.
// photoreal-sky.py is a brute-force path tracer of the same model, which the
// sky-view table is held to.
//
// The aerial perspective (photoreal.md M6a) is a fourth table, built with
// them: what the air between the observer and a point does to the point's
// light — the share of it that arrives (transmittance) and the light the air
// scatters in on the way (in-scattering) — by direction, as the sky-view
// table maps it, and by distance, out to AerialFarthest. Hillaire keeps it in
// the camera's frustum and makes it each frame; it is kept by direction here,
// as the sky-view is, so it is made only when the sky is, and one copy serves
// raster and the tracer's composite.
//
// Directions are the world's: y up, unit length. The observer stands
// `observerHeight` above the ground, wherever the camera is: a scene is a few
// hundred metres across, far less than the sky changes over.
struct AtmosphereParameters
{
    float planetRadius = 6360e3f;
    float atmosphereTop = 6460e3f;
    glm::vec3 rayleighScattering = glm::vec3(5.802e-6f, 13.558e-6f, 33.1e-6f);
    float rayleighHeight = 8e3f;
    float mieScattering = 3.996e-6f;
    float mieAbsorption = 4.40e-6f;
    float mieHeight = 1.2e3f;
    float mieAnisotropy = 0.8f;
    glm::vec3 ozoneAbsorption = glm::vec3(0.650e-6f, 1.881e-6f, 0.085e-6f);
    float ozoneCentre = 25e3f;
    float ozoneHalfWidth = 15e3f;
    glm::vec3 groundAlbedo = glm::vec3(0.3f);
    // The sun's illuminance at the top of the atmosphere, in lux.
    float sunIlluminance = 128000.0f;
    // The sun's angular diameter, in degrees: what its disk is drawn as.
    float sunAngularDiameter = 0.53f;
    float observerHeight = 200.0f;

    bool operator==(const AtmosphereParameters& other) const;
    bool operator!=(const AtmosphereParameters& other) const { return !(*this == other); }
};

class Atmosphere
{
public:
    static constexpr int TransmittanceWidth = 256;
    static constexpr int TransmittanceHeight = 64;
    static constexpr int MultipleScatteringSize = 32;
    static constexpr int SkyViewWidth = 192;
    static constexpr int SkyViewHeight = 108;
    // The aerial perspective's table: azimuth and elevation as the sky-view's
    // (SkyViewCoordinates), and distance slices at AerialFarthest times the
    // square of their index over the last's, so the first is the observer
    // (nothing between) and they crowd near it.
    static constexpr int AerialAzimuthSize = 32;
    static constexpr int AerialElevationSize = 32;
    static constexpr int AerialDistanceSize = 48;
    static constexpr float AerialFarthest = 64000.0f;

    // Builds every table for these parameters and a sun toward
    // `sunDirection`. Tens of milliseconds; nothing is kept from before.
    void Compute(const AtmosphereParameters& parameters, const glm::vec3& sunDirection);
    // Builds the tables that follow the sun again for a sun toward
    // `sunDirection`, keeping the air's: the sky-view and aerial tables and
    // what is read off them. Nothing before Compute has made the air's.
    void ComputeSun(const glm::vec3& sunDirection);
    // A sun direction as Compute and ComputeSun keep it: unit length, or
    // straight up for none.
    static glm::vec3 NormalizedSun(const glm::vec3& direction);
    bool IsComputed() const { return isComputed; }
    const AtmosphereParameters& Parameters() const { return parameters; }
    const glm::vec3& SunDirection() const { return sunDirection; }

    // The sky's radiance arriving at the observer from `direction`, the sun's
    // disk not counted (it is light from one direction, SunIlluminanceAtObserver),
    // read from the sky-view table as a shader reads it.
    glm::vec3 SkyRadiance(const glm::vec3& direction) const;
    // The sun's illuminance on a surface facing it at the observer, per
    // channel: the top's, through the atmosphere.
    glm::vec3 SunIlluminanceAtObserver() const { return sunAtObserver; }
    // The sun disk's radiance, uniform over its disk: what it adds where a
    // camera ray meets it.
    glm::vec3 SunDiskRadiance() const;
    // The same two for a sun toward `sunDirection` rather than the tables'
    // own: read off the transmittance table, which does not follow the sun,
    // so they are right for a sun the other tables have not caught up with.
    glm::vec3 SunIlluminanceAtObserver(const glm::vec3& sunDirection) const;
    glm::vec3 SunDiskRadiance(const glm::vec3& sunDirection) const;
    // The sky's illuminance on an upward-facing surface at the observer, sun
    // not counted: a raster scene's fill.
    glm::vec3 SkyIrradiance() const { return skyIrradiance; }

    // The sky-view table, row by row from the lowest elevation, as RGBA
    // radiance (A unused), for a texture; and how a direction maps into it.
    const std::vector<glm::vec4>& SkyViewTexels() const { return skyView; }
    static glm::vec2 SkyViewCoordinates(const glm::vec3& direction, const glm::vec3& sunDirection);

    // The aerial perspective's two tables, slice after slice from the nearest,
    // each row by row from the lowest elevation as the sky-view's, both per
    // metre of the slice's distance, which a filter between slices reads
    // right where the values themselves grow with it: the in-scattering
    // over the distance (RGB radiance a metre; A unused), and the optical
    // depth over it (RGB; A unused), so the transmittance is exp(-d * it).
    // And the texture coordinate a direction and a distance (in metres,
    // already times any distance scale) have in them.
    const std::vector<glm::vec4>& AerialScatteringTexels() const { return aerialScattering; }
    const std::vector<glm::vec4>& AerialExtinctionTexels() const { return aerialExtinction; }
    static glm::vec3 AerialCoordinates(const glm::vec3& direction, float distance, const glm::vec3& sunDirection);
    // The tables read as a shader reads them (trilinear, clamped).
    void AerialPerspective(const glm::vec3& direction, float distance, glm::vec3& outScattering,
                           glm::vec3& outTransmittance) const;
    // The same, integrated for that direction and distance alone in `steps`
    // steps rather than read from the tables: what the tables are held to.
    void IntegrateAerial(const glm::vec3& direction, float distance, int steps, glm::vec3& outScattering,
                         glm::vec3& outTransmittance) const;

    // The transmittance from a point `height` above the ground toward a
    // direction whose cosine with the up direction is `cosine`, 0 where the
    // ground is in the way. For tests and for the sun at the observer.
    glm::vec3 Transmittance(float height, float cosine) const;

    // The tables that follow the sun and what is read off them, apart from
    // the air's: what a build on another thread hands back.
    struct SunTables
    {
        glm::vec3 direction = glm::vec3(0.0f, 1.0f, 0.0f);
        std::vector<glm::vec4> skyView;
        std::vector<glm::vec4> aerialScattering;
        std::vector<glm::vec4> aerialExtinction;
        glm::vec3 atObserver = glm::vec3(0.0f);
        glm::vec3 skyIrradiance = glm::vec3(0.0f);
    };
    // Trades this atmosphere's sun tables for `other`'s, made over the same
    // parameters: no table is copied.
    void SwapSunTables(SunTables& other);

    // The sun's light is no table's (sands-engine.md E42): every radiance the
    // tables hold is the sun's illuminance times what the air makes of one
    // lux, and its disk is read off that light by its size. So two sets of
    // parameters that differ only in the sun's illuminance and angular
    // diameter make the same air, and the same tables but for that factor.
    static bool IsSameAir(const AtmosphereParameters& first, const AtmosphereParameters& second);
    // Takes these as the sun's light, its tables scaled to it rather than
    // built again: well under a millisecond where a build is tens of them.
    // False, with nothing changed, when the light it has is none, which no
    // factor makes another from.
    bool SetSunLight(float sunIlluminance, float sunAngularDiameter);
    // Multiplies the radiances of tables made at one illuminance by
    // `factor`, so they are another's; what light passes through is kept.
    static void ScaleSunTables(SunTables& tables, float factor);

private:
    struct Medium
    {
        glm::vec3 scatteringRayleigh;
        float scatteringMie;
        glm::vec3 extinction;
    };
    Medium MediumAt(float height) const;
    glm::vec3 IntegrateTransmittance(float radius, float cosine) const;
    // The transmittance and multiple-scattering tables.
    void ComputeAir();
    glm::vec3 MultipleScattering(float height, float sunCosine) const;
    glm::vec3 IntegrateView(const glm::vec3& direction) const;
    // A march from the observer along `direction`, one step after another of
    // `stepLengths`, handing `onStep` each step's index, the light scattered
    // in so far and the transmittance so far.
    template <typename OnStep>
    void MarchAerial(const glm::vec3& direction, const std::vector<float>& stepLengths, OnStep&& onStep) const;

    AtmosphereParameters parameters;
    glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
    std::vector<glm::vec3> transmittance;
    std::vector<glm::vec3> multipleScattering;
    std::vector<glm::vec4> skyView;
    std::vector<glm::vec4> aerialScattering;
    std::vector<glm::vec4> aerialExtinction;
    glm::vec3 sunAtObserver = glm::vec3(0.0f);
    glm::vec3 skyIrradiance = glm::vec3(0.0f);
    bool isComputed = false;
};
