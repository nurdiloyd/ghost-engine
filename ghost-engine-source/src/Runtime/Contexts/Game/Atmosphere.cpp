#include "Contexts/Game/Atmosphere.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    constexpr float kPi = 3.14159265358979f;
    constexpr int kTransmittanceSteps = 40;
    constexpr int kMultipleScatteringSteps = 20;
    // Directions the multiple-scattering term averages over, a square grid
    // of them over the sphere (Hillaire's 64).
    constexpr int kMultipleScatteringDirections = 8;
    constexpr int kViewSteps = 32;
    constexpr int kIrradianceRings = 16;
    constexpr int kIrradianceSegments = 32;
    // Steps between two of the aerial perspective's distance slices, and the
    // length of the one march that stands for the nearest slice, the observer.
    constexpr int kAerialStepsPerSlice = 4;
    constexpr float kAerialNearest = 1.0f;

    // What a slice holds for the light scattered in and the transmittance
    // over `distance`: both per metre — the first over the distance, the
    // second its optical depth over it — which change slowly with the
    // distance where the two themselves grow with it, so that a filter
    // between slices reads them right; the shader multiplies them back.
    void PerMetre(const glm::vec3& scattered, const glm::vec3& throughput, float distance, glm::vec4& outScattering,
                  glm::vec4& outExtinction)
    {
        outScattering = glm::vec4(scattered / distance, 1.0f);
        outExtinction = glm::vec4(-glm::log(glm::max(throughput, glm::vec3(1e-30f))) / distance, 1.0f);
    }

    // Where a ray from `origin` (relative to the planet's centre) along
    // `direction` leaves a sphere it starts inside, or first meets one it
    // starts outside of; negative for none ahead.
    float DistanceToSphere(const glm::vec3& origin, const glm::vec3& direction, float radius)
    {
        float halfB = glm::dot(origin, direction);
        float c = glm::dot(origin, origin) - radius * radius;
        float discriminant = halfB * halfB - c;
        if (discriminant < 0.0f)
        {
            return -1.0f;
        }
        float root = std::sqrt(discriminant);
        if (c > 0.0f)
        {
            float near = -halfB - root;
            return (near > 0.0f) ? near : -1.0f;
        }
        return -halfB + root;
    }

    float RayleighPhase(float cosine)
    {
        return 3.0f / (16.0f * kPi) * (1.0f + cosine * cosine);
    }

    // Cornette-Shanks, as Hillaire uses.
    float MiePhase(float cosine, float anisotropy)
    {
        float squared = anisotropy * anisotropy;
        float scale = 3.0f / (8.0f * kPi) * (1.0f - squared) / (2.0f + squared);
        return scale * (1.0f + cosine * cosine) /
               std::pow(std::max(1.0f + squared - 2.0f * anisotropy * cosine, 1e-6f), 1.5f);
    }

    // A table's value between its texels, as a GPU's linear filter with
    // clamping to the edge reads it.
    template <typename Value>
    Value Bilinear(const std::vector<Value>& table, int width, int height, float u, float v)
    {
        float x = std::clamp(u * width - 0.5f, 0.0f, static_cast<float>(width - 1));
        float y = std::clamp(v * height - 0.5f, 0.0f, static_cast<float>(height - 1));
        int left = static_cast<int>(x);
        int bottom = static_cast<int>(y);
        int right = std::min(left + 1, width - 1);
        int top = std::min(bottom + 1, height - 1);
        float across = x - left;
        float up = y - bottom;
        Value lower = table[bottom * width + left] * (1.0f - across) + table[bottom * width + right] * across;
        Value upper = table[top * width + left] * (1.0f - across) + table[top * width + right] * across;
        return lower * (1.0f - up) + upper * up;
    }

    // A 3D table's value between its texels, as a GPU's linear filter with
    // clamping to the edge reads it: layer after layer, each row by row.
    glm::vec3 Trilinear(const std::vector<glm::vec4>& table, int width, int height, int depth, const glm::vec3& at)
    {
        auto clampedTexel = [](float coordinate, int size)
        {
            return std::clamp(coordinate * size - 0.5f, 0.0f, static_cast<float>(size - 1));
        };
        float x = clampedTexel(at.x, width);
        float y = clampedTexel(at.y, height);
        float z = clampedTexel(at.z, depth);
        int corner[3] = {static_cast<int>(x), static_cast<int>(y), static_cast<int>(z)};
        float weight[3] = {x - corner[0], y - corner[1], z - corner[2]};
        int last[3] = {width - 1, height - 1, depth - 1};
        glm::vec4 value(0.0f);
        for (int index = 0; index < 8; ++index)
        {
            float share = 1.0f;
            int texel[3];
            for (int axis = 0; axis < 3; ++axis)
            {
                bool isFar = ((index >> axis) & 1) != 0;
                texel[axis] = isFar ? std::min(corner[axis] + 1, last[axis]) : corner[axis];
                share *= isFar ? weight[axis] : 1.0f - weight[axis];
            }
            value += table[(static_cast<size_t>(texel[2]) * height + texel[1]) * width + texel[0]] * share;
        }
        return glm::vec3(value);
    }

    // The sun's direction across the horizon, and the one square to it: the
    // frame the sky-view table's azimuth is measured in.
    void HorizontalFrame(const glm::vec3& sunDirection, glm::vec2& outSunward, glm::vec2& outAcross)
    {
        glm::vec2 horizontal(sunDirection.x, sunDirection.z);
        float length = glm::length(horizontal);
        outSunward = (length > 1e-6f) ? horizontal / length : glm::vec2(1.0f, 0.0f);
        outAcross = glm::vec2(-outSunward.y, outSunward.x);
    }
}

bool AtmosphereParameters::operator==(const AtmosphereParameters& other) const
{
    return planetRadius == other.planetRadius && atmosphereTop == other.atmosphereTop &&
           rayleighScattering == other.rayleighScattering && rayleighHeight == other.rayleighHeight &&
           mieScattering == other.mieScattering && mieAbsorption == other.mieAbsorption &&
           mieHeight == other.mieHeight && mieAnisotropy == other.mieAnisotropy &&
           ozoneAbsorption == other.ozoneAbsorption && ozoneCentre == other.ozoneCentre &&
           ozoneHalfWidth == other.ozoneHalfWidth && groundAlbedo == other.groundAlbedo &&
           sunIlluminance == other.sunIlluminance && sunAngularDiameter == other.sunAngularDiameter &&
           observerHeight == other.observerHeight;
}

Atmosphere::Medium Atmosphere::MediumAt(float height) const
{
    float rayleighDensity = std::exp(-height / parameters.rayleighHeight);
    float mieDensity = std::exp(-height / parameters.mieHeight);
    float ozoneDensity = std::max(0.0f, 1.0f - std::fabs(height - parameters.ozoneCentre) / parameters.ozoneHalfWidth);
    Medium medium;
    medium.scatteringRayleigh = parameters.rayleighScattering * rayleighDensity;
    medium.scatteringMie = parameters.mieScattering * mieDensity;
    medium.extinction = medium.scatteringRayleigh + glm::vec3((parameters.mieScattering + parameters.mieAbsorption) * mieDensity) +
                        parameters.ozoneAbsorption * ozoneDensity;
    return medium;
}

glm::vec3 Atmosphere::IntegrateTransmittance(float radius, float cosine) const
{
    glm::vec3 origin(0.0f, radius, 0.0f);
    glm::vec3 direction(std::sqrt(std::max(1.0f - cosine * cosine, 0.0f)), cosine, 0.0f);
    float length = DistanceToSphere(origin, direction, parameters.atmosphereTop);
    if (length <= 0.0f)
    {
        return glm::vec3(1.0f);
    }
    glm::vec3 optical(0.0f);
    float step = length / kTransmittanceSteps;
    for (int index = 0; index < kTransmittanceSteps; ++index)
    {
        glm::vec3 point = origin + direction * ((index + 0.5f) * step);
        optical += MediumAt(glm::length(point) - parameters.planetRadius).extinction * step;
    }
    return glm::exp(-optical);
}

glm::vec3 Atmosphere::Transmittance(float height, float cosine) const
{
    float radius = parameters.planetRadius + std::max(height, 0.0f);
    // Blocked where the ray meets the ground.
    float horizon = -std::sqrt(std::max(1.0f - (parameters.planetRadius * parameters.planetRadius) / (radius * radius), 0.0f));
    if (cosine < horizon)
    {
        return glm::vec3(0.0f);
    }
    // Bruneton's mapping (2017): the distance to the top between its least
    // and its most, and the height as the distance to the horizon.
    float topSquared = parameters.atmosphereTop * parameters.atmosphereTop;
    float horizonLength = std::sqrt(topSquared - parameters.planetRadius * parameters.planetRadius);
    float rho = std::sqrt(std::max(radius * radius - parameters.planetRadius * parameters.planetRadius, 0.0f));
    float distance = std::max(-radius * cosine + std::sqrt(std::max(radius * radius * (cosine * cosine - 1.0f) + topSquared, 0.0f)), 0.0f);
    float least = parameters.atmosphereTop - radius;
    float most = rho + horizonLength;
    float u = (most > least) ? (distance - least) / (most - least) : 0.0f;
    float v = rho / horizonLength;
    return Bilinear(transmittance, TransmittanceWidth, TransmittanceHeight, u, v);
}

glm::vec3 Atmosphere::MultipleScattering(float height, float sunCosine) const
{
    float u = 0.5f + 0.5f * std::clamp(sunCosine, -1.0f, 1.0f);
    float v = std::clamp(height / (parameters.atmosphereTop - parameters.planetRadius), 0.0f, 1.0f);
    return Bilinear(multipleScattering, MultipleScatteringSize, MultipleScatteringSize, u, v);
}

glm::vec2 Atmosphere::SkyViewCoordinates(const glm::vec3& direction, const glm::vec3& sunDirection)
{
    // Elevation over the horizon, spread so the texels crowd at the horizon,
    // where the sky changes fastest (Hillaire); azimuth from the sun's,
    // folded, since the sky is the same either side of the sun.
    float elevation = std::asin(std::clamp(direction.y, -1.0f, 1.0f));
    float v = 0.5f + 0.5f * ((elevation < 0.0f) ? -1.0f : 1.0f) * std::sqrt(std::fabs(elevation) / (0.5f * kPi));
    glm::vec2 sunward;
    glm::vec2 across;
    HorizontalFrame(sunDirection, sunward, across);
    glm::vec2 horizontal(direction.x, direction.z);
    float length = glm::length(horizontal);
    float azimuthCosine = (length > 1e-6f) ? std::clamp(glm::dot(horizontal / length, sunward), -1.0f, 1.0f) : 1.0f;
    float u = std::acos(azimuthCosine) / kPi;
    return glm::vec2(u, v);
}

glm::vec3 Atmosphere::IntegrateView(const glm::vec3& direction) const
{
    glm::vec3 origin(0.0f, parameters.planetRadius + parameters.observerHeight, 0.0f);
    float toGround = DistanceToSphere(origin, direction, parameters.planetRadius);
    bool meetsGround = toGround > 0.0f;
    float length = meetsGround ? toGround : DistanceToSphere(origin, direction, parameters.atmosphereTop);
    if (length <= 0.0f)
    {
        return glm::vec3(0.0f);
    }

    float viewSunCosine = glm::dot(direction, sunDirection);
    float rayleighPhase = RayleighPhase(viewSunCosine);
    float miePhase = MiePhase(viewSunCosine, parameters.mieAnisotropy);
    glm::vec3 radiance(0.0f);
    glm::vec3 throughput(1.0f);
    float previous = 0.0f;
    for (int index = 0; index < kViewSteps; ++index)
    {
        // Steps spread as the square of their index: short near the observer,
        // where the air is densest, long far out.
        float fraction = static_cast<float>(index + 1) / kViewSteps;
        float next = length * fraction * fraction;
        float step = next - previous;
        glm::vec3 point = origin + direction * (previous + 0.5f * step);
        previous = next;

        float radius = glm::length(point);
        float height = radius - parameters.planetRadius;
        glm::vec3 up = point / radius;
        float sunCosine = glm::dot(up, sunDirection);
        Medium medium = MediumAt(height);
        glm::vec3 sunThrough = Transmittance(height, sunCosine);
        glm::vec3 scattering = medium.scatteringRayleigh + glm::vec3(medium.scatteringMie);
        glm::vec3 source = (medium.scatteringRayleigh * rayleighPhase + glm::vec3(medium.scatteringMie * miePhase)) * sunThrough +
                           scattering * MultipleScattering(height, sunCosine);
        glm::vec3 stepThrough = glm::exp(-medium.extinction * step);
        // Hillaire's energy-conserving integral of the source over the step.
        glm::vec3 integrated = (source - source * stepThrough) / glm::max(medium.extinction, glm::vec3(1e-12f));
        radiance += throughput * integrated;
        throughput *= stepThrough;
    }
    if (meetsGround)
    {
        glm::vec3 point = origin + direction * length;
        glm::vec3 up = glm::normalize(point);
        float sunCosine = glm::dot(up, sunDirection);
        radiance += throughput * parameters.groundAlbedo / kPi * std::max(sunCosine, 0.0f) * Transmittance(0.0f, sunCosine);
    }
    return radiance * parameters.sunIlluminance;
}

template <typename OnStep>
void Atmosphere::MarchAerial(const glm::vec3& direction, const std::vector<float>& stepLengths, OnStep&& onStep) const
{
    glm::vec3 origin(0.0f, parameters.planetRadius + parameters.observerHeight, 0.0f);
    float viewSunCosine = glm::dot(direction, sunDirection);
    float rayleighPhase = RayleighPhase(viewSunCosine);
    float miePhase = MiePhase(viewSunCosine, parameters.mieAnisotropy);
    glm::vec3 scattered(0.0f);
    glm::vec3 throughput(1.0f);
    float travelled = 0.0f;
    for (size_t index = 0; index < stepLengths.size(); ++index)
    {
        float step = stepLengths[index];
        glm::vec3 point = origin + direction * (travelled + 0.5f * step);
        travelled += step;
        float radius = glm::length(point);
        // A point below the planet's surface is on the scene's own ground,
        // seen from an observer standing higher than the camera does: the air
        // there is the ground's.
        float height = std::max(radius - parameters.planetRadius, 0.0f);
        float sunCosine = glm::dot(point / radius, sunDirection);
        Medium medium = MediumAt(height);
        glm::vec3 sunThrough = Transmittance(height, sunCosine);
        glm::vec3 scattering = medium.scatteringRayleigh + glm::vec3(medium.scatteringMie);
        glm::vec3 source = (medium.scatteringRayleigh * rayleighPhase + glm::vec3(medium.scatteringMie * miePhase)) * sunThrough +
                           scattering * MultipleScattering(height, sunCosine);
        glm::vec3 stepThrough = glm::exp(-medium.extinction * step);
        scattered += throughput * (source - source * stepThrough) / glm::max(medium.extinction, glm::vec3(1e-12f));
        throughput *= stepThrough;
        onStep(index, scattered * parameters.sunIlluminance, throughput);
    }
}

glm::vec3 Atmosphere::AerialCoordinates(const glm::vec3& direction, float distance, const glm::vec3& sunDirection)
{
    glm::vec2 coordinates = SkyViewCoordinates(direction, sunDirection);
    float slice = std::sqrt(std::clamp(distance / AerialFarthest, 0.0f, 1.0f)) * (AerialDistanceSize - 1);
    return glm::vec3(coordinates, (slice + 0.5f) / AerialDistanceSize);
}

void Atmosphere::AerialPerspective(const glm::vec3& direction, float distance, glm::vec3& outScattering,
                                   glm::vec3& outTransmittance) const
{
    outScattering = glm::vec3(0.0f);
    outTransmittance = glm::vec3(1.0f);
    if (!isComputed)
    {
        return;
    }
    glm::vec3 at = AerialCoordinates(direction, distance, sunDirection);
    outScattering = distance * Trilinear(aerialScattering, AerialAzimuthSize, AerialElevationSize, AerialDistanceSize, at);
    outTransmittance = glm::exp(-distance * Trilinear(aerialExtinction, AerialAzimuthSize, AerialElevationSize,
                                                      AerialDistanceSize, at));
}

void Atmosphere::IntegrateAerial(const glm::vec3& direction, float distance, int steps, glm::vec3& outScattering,
                                 glm::vec3& outTransmittance) const
{
    outScattering = glm::vec3(0.0f);
    outTransmittance = glm::vec3(1.0f);
    if (distance <= 0.0f || steps <= 0)
    {
        return;
    }
    std::vector<float> stepLengths(static_cast<size_t>(steps), distance / static_cast<float>(steps));
    MarchAerial(direction, stepLengths, [&](size_t, const glm::vec3& scattered, const glm::vec3& throughput)
    {
        outScattering = scattered;
        outTransmittance = throughput;
    });
}

glm::vec3 Atmosphere::NormalizedSun(const glm::vec3& direction)
{
    float length = glm::length(direction);
    return (length > 1e-6f) ? direction / length : glm::vec3(0.0f, 1.0f, 0.0f);
}

void Atmosphere::Compute(const AtmosphereParameters& newParameters, const glm::vec3& newSunDirection)
{
    parameters = newParameters;
    isComputed = false;
    ComputeAir();
    isComputed = true;
    ComputeSun(newSunDirection);
}

void Atmosphere::ComputeAir()
{
    // Transmittance to the top, over Bruneton's mapping.
    transmittance.assign(TransmittanceWidth * TransmittanceHeight, glm::vec3(1.0f));
    float topSquared = parameters.atmosphereTop * parameters.atmosphereTop;
    float horizonLength = std::sqrt(topSquared - parameters.planetRadius * parameters.planetRadius);
    for (int row = 0; row < TransmittanceHeight; ++row)
    {
        float rho = horizonLength * (row + 0.5f) / TransmittanceHeight;
        float radius = std::sqrt(rho * rho + parameters.planetRadius * parameters.planetRadius);
        float least = parameters.atmosphereTop - radius;
        float most = rho + horizonLength;
        for (int column = 0; column < TransmittanceWidth; ++column)
        {
            float distance = least + (most - least) * (column + 0.5f) / TransmittanceWidth;
            float cosine = (distance <= 0.0f) ? 1.0f
                                              : (horizonLength * horizonLength - rho * rho - distance * distance) /
                                                    (2.0f * radius * distance);
            transmittance[row * TransmittanceWidth + column] = IntegrateTransmittance(radius, std::clamp(cosine, -1.0f, 1.0f));
        }
    }

    // The multiple-scattering term (Hillaire, section 5.5): at each height and
    // sun angle, the second order of scattering averaged over the sphere with
    // an isotropic phase, and the fraction f of light the medium sends on
    // again, summed as a geometric series: L2 / (1 - f). For a sun of 1 lux.
    multipleScattering.assign(MultipleScatteringSize * MultipleScatteringSize, glm::vec3(0.0f));
    const float isotropic = 1.0f / (4.0f * kPi);
    for (int row = 0; row < MultipleScatteringSize; ++row)
    {
        float height = (parameters.atmosphereTop - parameters.planetRadius) * (row + 0.5f) / MultipleScatteringSize;
        glm::vec3 origin(0.0f, parameters.planetRadius + height, 0.0f);
        for (int column = 0; column < MultipleScatteringSize; ++column)
        {
            float sunCosine = -1.0f + 2.0f * (column + 0.5f) / MultipleScatteringSize;
            glm::vec3 sun(std::sqrt(std::max(1.0f - sunCosine * sunCosine, 0.0f)), sunCosine, 0.0f);
            glm::vec3 secondOrder(0.0f);
            glm::vec3 transfer(0.0f);
            for (int ring = 0; ring < kMultipleScatteringDirections; ++ring)
            {
                for (int segment = 0; segment < kMultipleScatteringDirections; ++segment)
                {
                    // Equal-area cells of the sphere.
                    float z = -1.0f + 2.0f * (ring + 0.5f) / kMultipleScatteringDirections;
                    float angle = 2.0f * kPi * (segment + 0.5f) / kMultipleScatteringDirections;
                    float across = std::sqrt(std::max(1.0f - z * z, 0.0f));
                    glm::vec3 direction(across * std::cos(angle), z, across * std::sin(angle));
                    float toGround = DistanceToSphere(origin, direction, parameters.planetRadius);
                    bool meetsGround = toGround > 0.0f;
                    float length = meetsGround ? toGround : DistanceToSphere(origin, direction, parameters.atmosphereTop);
                    if (length <= 0.0f)
                    {
                        continue;
                    }
                    float step = length / kMultipleScatteringSteps;
                    glm::vec3 throughput(1.0f);
                    glm::vec3 luminance(0.0f);
                    glm::vec3 sent(0.0f);
                    for (int index = 0; index < kMultipleScatteringSteps; ++index)
                    {
                        glm::vec3 point = origin + direction * ((index + 0.5f) * step);
                        float radius = glm::length(point);
                        float pointHeight = radius - parameters.planetRadius;
                        Medium medium = MediumAt(pointHeight);
                        glm::vec3 scattering = medium.scatteringRayleigh + glm::vec3(medium.scatteringMie);
                        glm::vec3 stepThrough = glm::exp(-medium.extinction * step);
                        glm::vec3 safeExtinction = glm::max(medium.extinction, glm::vec3(1e-12f));
                        glm::vec3 sunThrough = Transmittance(pointHeight, glm::dot(point / radius, sun));
                        glm::vec3 source = scattering * isotropic * sunThrough;
                        luminance += throughput * (source - source * stepThrough) / safeExtinction;
                        sent += throughput * (scattering - scattering * stepThrough) / safeExtinction;
                        throughput *= stepThrough;
                    }
                    if (meetsGround)
                    {
                        glm::vec3 point = origin + direction * length;
                        float groundSunCosine = glm::dot(glm::normalize(point), sun);
                        luminance += throughput * parameters.groundAlbedo / kPi * std::max(groundSunCosine, 0.0f) *
                                     Transmittance(0.0f, groundSunCosine);
                    }
                    secondOrder += luminance;
                    transfer += sent;
                }
            }
            float directions = static_cast<float>(kMultipleScatteringDirections * kMultipleScatteringDirections);
            secondOrder /= directions;
            transfer /= directions;
            multipleScattering[row * MultipleScatteringSize + column] =
                secondOrder / glm::max(glm::vec3(1.0f) - transfer, glm::vec3(1e-4f));
        }
    }
}

void Atmosphere::ComputeSun(const glm::vec3& newSunDirection)
{
    if (!isComputed)
    {
        return;
    }
    sunDirection = NormalizedSun(newSunDirection);

    // The sky as the observer sees it, every texel's direction integrated.
    skyView.assign(SkyViewWidth * SkyViewHeight, glm::vec4(0.0f));
    glm::vec2 sunward;
    glm::vec2 across;
    HorizontalFrame(sunDirection, sunward, across);
    for (int row = 0; row < SkyViewHeight; ++row)
    {
        float v = (row + 0.5f) / SkyViewHeight;
        float spread = (v - 0.5f) * 2.0f;
        float elevation = ((spread < 0.0f) ? -1.0f : 1.0f) * spread * spread * 0.5f * kPi;
        for (int column = 0; column < SkyViewWidth; ++column)
        {
            float azimuth = kPi * (column + 0.5f) / SkyViewWidth;
            glm::vec2 horizontal = (sunward * std::cos(azimuth) + across * std::sin(azimuth)) * std::cos(elevation);
            glm::vec3 direction(horizontal.x, std::sin(elevation), horizontal.y);
            skyView[row * SkyViewWidth + column] = glm::vec4(IntegrateView(direction), 1.0f);
        }
    }

    // The aerial perspective: every texel's direction marched once, out to
    // the farthest slice, each slice's distance reached at the end of a step.
    size_t aerialLayer = static_cast<size_t>(AerialAzimuthSize) * AerialElevationSize;
    aerialScattering.assign(aerialLayer * AerialDistanceSize, glm::vec4(0.0f));
    aerialExtinction.assign(aerialLayer * AerialDistanceSize, glm::vec4(0.0f));
    std::vector<float> nearestStep(1, kAerialNearest);
    std::vector<float> aerialSteps;
    float sliceStart = 0.0f;
    for (int slice = 1; slice < AerialDistanceSize; ++slice)
    {
        float fraction = static_cast<float>(slice) / (AerialDistanceSize - 1);
        float sliceEnd = AerialFarthest * fraction * fraction;
        for (int step = 0; step < kAerialStepsPerSlice; ++step)
        {
            aerialSteps.push_back((sliceEnd - sliceStart) / kAerialStepsPerSlice);
        }
        sliceStart = sliceEnd;
    }
    for (int row = 0; row < AerialElevationSize; ++row)
    {
        float v = (row + 0.5f) / AerialElevationSize;
        float spread = (v - 0.5f) * 2.0f;
        float elevation = ((spread < 0.0f) ? -1.0f : 1.0f) * spread * spread * 0.5f * kPi;
        for (int column = 0; column < AerialAzimuthSize; ++column)
        {
            float azimuth = kPi * (column + 0.5f) / AerialAzimuthSize;
            glm::vec2 horizontal = (sunward * std::cos(azimuth) + across * std::sin(azimuth)) * std::cos(elevation);
            glm::vec3 direction(horizontal.x, std::sin(elevation), horizontal.y);
            size_t texel = static_cast<size_t>(row) * AerialAzimuthSize + column;
            MarchAerial(direction, nearestStep, [&](size_t, const glm::vec3& scattered, const glm::vec3& throughput)
            {
                PerMetre(scattered, throughput, kAerialNearest, aerialScattering[texel], aerialExtinction[texel]);
            });
            float reached = 0.0f;
            MarchAerial(direction, aerialSteps, [&](size_t index, const glm::vec3& scattered, const glm::vec3& throughput)
            {
                reached += aerialSteps[index];
                if ((index + 1) % kAerialStepsPerSlice == 0)
                {
                    size_t at = (index + 1) / kAerialStepsPerSlice * aerialLayer + texel;
                    PerMetre(scattered, throughput, reached, aerialScattering[at], aerialExtinction[at]);
                }
            });
        }
    }

    sunAtObserver = parameters.sunIlluminance * Transmittance(parameters.observerHeight, sunDirection.y);

    // The sky's illuminance on the ground facing up: its radiance over the
    // upper hemisphere, weighted by the cosine, in equal-angle cells.
    skyIrradiance = glm::vec3(0.0f);
    float ringAngle = 0.5f * kPi / kIrradianceRings;
    float segmentAngle = 2.0f * kPi / kIrradianceSegments;
    for (int ring = 0; ring < kIrradianceRings; ++ring)
    {
        float zenith = (ring + 0.5f) * ringAngle;
        for (int segment = 0; segment < kIrradianceSegments; ++segment)
        {
            float angle = (segment + 0.5f) * segmentAngle;
            glm::vec3 direction(std::sin(zenith) * std::cos(angle), std::cos(zenith), std::sin(zenith) * std::sin(angle));
            skyIrradiance += SkyRadiance(direction) * std::cos(zenith) * std::sin(zenith) * ringAngle * segmentAngle;
        }
    }
}

glm::vec3 Atmosphere::SkyRadiance(const glm::vec3& direction) const
{
    if (!isComputed)
    {
        return glm::vec3(0.0f);
    }
    glm::vec2 coordinates = SkyViewCoordinates(direction, sunDirection);
    return glm::vec3(Bilinear(skyView, SkyViewWidth, SkyViewHeight, coordinates.x, coordinates.y));
}

glm::vec3 Atmosphere::SunDiskRadiance() const
{
    // Uniform over its disk (no limb darkening), so the disk's radiance times
    // its solid angle is the illuminance it gives.
    float halfAngle = 0.5f * parameters.sunAngularDiameter * kPi / 180.0f;
    float solidAngle = 2.0f * kPi * (1.0f - std::cos(halfAngle));
    return sunAtObserver / solidAngle;
}

glm::vec3 Atmosphere::SunIlluminanceAtObserver(const glm::vec3& towardSun) const
{
    return parameters.sunIlluminance * Transmittance(parameters.observerHeight, NormalizedSun(towardSun).y);
}

glm::vec3 Atmosphere::SunDiskRadiance(const glm::vec3& towardSun) const
{
    float halfAngle = 0.5f * parameters.sunAngularDiameter * kPi / 180.0f;
    float solidAngle = 2.0f * kPi * (1.0f - std::cos(halfAngle));
    return SunIlluminanceAtObserver(towardSun) / solidAngle;
}

void Atmosphere::SwapSunTables(SunTables& other)
{
    std::swap(sunDirection, other.direction);
    skyView.swap(other.skyView);
    aerialScattering.swap(other.aerialScattering);
    aerialExtinction.swap(other.aerialExtinction);
    std::swap(sunAtObserver, other.atObserver);
    std::swap(skyIrradiance, other.skyIrradiance);
}

bool Atmosphere::IsSameAir(const AtmosphereParameters& first, const AtmosphereParameters& second)
{
    AtmosphereParameters lit = second;
    lit.sunIlluminance = first.sunIlluminance;
    lit.sunAngularDiameter = first.sunAngularDiameter;
    return first == lit;
}

bool Atmosphere::SetSunLight(float sunIlluminance, float sunAngularDiameter)
{
    if (sunIlluminance != parameters.sunIlluminance)
    {
        if (parameters.sunIlluminance <= 0.0f)
        {
            return false;
        }
        // Out and back: the tables are scaled where they lie, none copied.
        SunTables tables;
        SwapSunTables(tables);
        ScaleSunTables(tables, sunIlluminance / parameters.sunIlluminance);
        SwapSunTables(tables);
        parameters.sunIlluminance = sunIlluminance;
    }
    parameters.sunAngularDiameter = sunAngularDiameter;
    return true;
}

void Atmosphere::ScaleSunTables(SunTables& tables, float factor)
{
    // Either radiance table's alpha is unused, and the aerial extinction is
    // the air's alone.
    for (glm::vec4& texel : tables.skyView)
    {
        texel = glm::vec4(glm::vec3(texel) * factor, texel.a);
    }
    for (glm::vec4& texel : tables.aerialScattering)
    {
        texel = glm::vec4(glm::vec3(texel) * factor, texel.a);
    }
    tables.atObserver *= factor;
    tables.skyIrradiance *= factor;
}
