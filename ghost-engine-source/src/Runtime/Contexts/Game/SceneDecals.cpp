#include "Contexts/Game/SceneDecals.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Components.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/Rotation.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace
{
    // Past the units the object program's other pictures are on and the floor
    // mirror's (kFloorMirrorUnit and SceneRendererFloorMirror.cpp's, 25 on).
    constexpr int kMapUnit = 30;
    constexpr int kImagesUnit = 31;

    // The map: a texture so many texels wide, its first rows the decals, six
    // texels each, and under them the cells, a texel each of sixteen numbers
    // of eight bits, 0 for none and a decal's place plus 1. The shader below
    // says the same numbers.
    constexpr int kCellsPerSide = 256;
    constexpr int kDecalRows = 6;
    constexpr int kTexelsPerDecal = 6;
    constexpr int kMostDecals = 255;
    constexpr int kMostPerCell = 16;
    constexpr float kCellMetres = 2.0f;
    // The map moves with the camera by so much at a time, so it is not sent
    // again at every step.
    constexpr float kMapStepMetres = 32.0f;
    constexpr float kMapReachMetres = 0.5f * kCellsPerSide * kCellMetres;
    static_assert(kMostDecals * kTexelsPerDecal <= kDecalRows * kCellsPerSide, "The decals fit their rows.");

    // The side a picture is kept at where they are not all of one size.
    constexpr int kLargestDrawnSide = 1024;
    constexpr float kAnisotropy = 8.0f;

    const char* kDecalSource = R"GLSL(
// The decals (SceneDecals.h): whether the scene has any, which surface is
// being drawn (-1 none of theirs, 0 the ground, else an object's number), the
// map, their pictures a layer each, and the map's corner (x, z) and a cell's
// metres.
uniform int u_decals;
uniform int u_decalSurface;
uniform usampler2D u_decalMap;
uniform sampler2DArray u_decalImages;
uniform vec3 u_decalCells;
const int kDecalCells = 256;
const int kDecalRows = 6;

vec4 DecalTexel(int decal, int part)
{
    int place = decal * 6 + part;
    return uintBitsToFloat(texelFetch(u_decalMap, ivec2(place % kDecalCells, place / kDecalCells), 0));
}

// How much of its paint is left at a point of a decal, in metres from its
// middle: scuffed in specks a finger, a fingernail and a grain wide, soft
// ones, so a letter keeps its shape; each size gone into the mean before it is
// as small as a pixel, so nothing glitters far off.
float DecalPaintLeft(vec2 place, float wear, float pixelMetres)
{
    vec3 seen = 1.0 - smoothstep(vec3(0.2), vec3(0.7), vec3(pixelMetres) / vec3(0.09, 0.03, 0.009));
    float spots = 0.5 + 0.3 * seen.x * (GroundLayerNoise(place / 0.09) - 0.5) +
                  0.38 * seen.y * (GroundLayerNoise(place / 0.03 + vec2(31.0, 7.0)) - 0.5) +
                  0.42 * seen.z * (GroundLayerNoise(place / 0.009 + vec2(5.0, 83.0)) - 0.5);
    float worn = 0.24 + 0.24 * wear;
    float left = smoothstep(worn - 0.1, worn + 0.1, spots);
    float thin = 1.0 - 0.3 * wear * GroundLayerNoise(place / 0.6 + vec2(13.0, 47.0));
    return mix(1.0, left * thin, min(4.0 * wear, 1.0));
}

// Lays the decals of the surface being drawn on a point of it: their paint
// into its colour and its roughness, as much as `taken` says the surface takes
// there. What a pixel covers is given, not worked out here, since a pixel may
// skip this.
void LayDecals(vec3 point, vec3 perPixelX, vec3 perPixelY, vec3 faceNormal, float taken, inout vec3 surface,
               inout float roughness)
{
    ivec2 cell = ivec2(floor((point.xz - u_decalCells.xy) / u_decalCells.z));
    if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, ivec2(kDecalCells))))
    {
        return;
    }
    uvec4 held = texelFetch(u_decalMap, ivec2(cell.x, cell.y + kDecalRows), 0);
    for (int place = 0; place < 16; place++)
    {
        uint number = (held[place >> 2] >> uint(8 * (place & 3))) & 255u;
        if (number == 0u)
        {
            return;
        }
        int decal = int(number) - 1;
        vec4 middle = DecalTexel(decal, 0);
        if (int(middle.w) != u_decalSurface)
        {
            continue;
        }
        vec3 from = point - middle.xyz;
        // Its two axes, each over its half size, and the way it faces with
        // how far before and behind itself it is laid on.
        vec4 across = DecalTexel(decal, 1);
        vec4 up = DecalTexel(decal, 2);
        vec2 within = vec2(dot(from, across.xyz), dot(from, up.xyz));
        vec4 facing = DecalTexel(decal, 3);
        float away = abs(dot(from, facing.xyz)) / facing.w;
        if (max(abs(within.x), abs(within.y)) >= 1.0 || away >= 1.0)
        {
            continue;
        }
        // None on a face turned from it, where it would be drawn out long.
        float share = smoothstep(0.35, 0.6, dot(faceNormal, facing.xyz)) * (1.0 - smoothstep(0.8, 1.0, away));
        vec2 pixelX = vec2(dot(perPixelX, across.xyz), dot(perPixelX, up.xyz));
        vec2 pixelY = vec2(dot(perPixelY, across.xyz), dot(perPixelY, up.xyz));
        vec2 edge = clamp((1.0 - abs(within)) / max(abs(pixelX) + abs(pixelY), vec2(0.00001)), 0.0, 1.0);
        share = share * edge.x * edge.y;
        vec4 paint = DecalTexel(decal, 4);
        vec4 look = DecalTexel(decal, 5);
        if (look.x >= 0.0)
        {
            vec4 image = textureGrad(u_decalImages, vec3(0.5 + 0.5 * within, look.x), 0.5 * pixelX, 0.5 * pixelY);
            paint = vec4(paint.rgb * DecodeSrgb(image.rgb), paint.a * image.a);
        }
        if (look.z > 0.0)
        {
            vec2 metres = within * vec2(across.w, up.w);
            float pixelMetres = max(length(pixelX * vec2(across.w, up.w)), length(pixelY * vec2(across.w, up.w)));
            share = share * DecalPaintLeft(metres + vec2(look.w), look.z, pixelMetres);
        }
        share = clamp(share * taken * paint.a, 0.0, 1.0);
        surface = mix(surface, paint.rgb, share);
        roughness = mix(roughness, look.y, share);
    }
}
)GLSL";

    const char* kCopyVertexShader = R"GLSL(#version 330 core
out vec2 vPlace;
void main()
{
    vec2 corner = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vPlace = 0.5 + 0.5 * corner;
    gl_Position = vec4(corner, 0.0, 1.0);
}
)GLSL";

    const char* kCopyFragmentShader = R"GLSL(#version 330 core
in vec2 vPlace;
out vec4 outColor;
uniform sampler2D u_picture;
void main()
{
    outColor = texture(u_picture, vPlace);
}
)GLSL";

    float DecodeChannel(int encoded)
    {
        const float share = static_cast<float>(encoded) / 255.0f;
        return (share <= 0.04045f) ? share / 12.92f : std::pow((share + 0.055f) / 1.055f, 2.4f);
    }

    int HexDigit(char digit)
    {
        if (digit >= '0' && digit <= '9')
        {
            return digit - '0';
        }
        if (digit >= 'a' && digit <= 'f')
        {
            return digit - 'a' + 10;
        }
        if (digit >= 'A' && digit <= 'F')
        {
            return digit - 'A' + 10;
        }
        return -1;
    }

    // "#RRGGBB" in linear light; white for anything else.
    glm::vec3 LinearColor(const std::string& hex)
    {
        glm::vec3 color(1.0f);
        if (hex.size() != 7 || hex[0] != '#')
        {
            return color;
        }
        for (int channel = 0; channel < 3; ++channel)
        {
            const int high = HexDigit(hex[static_cast<size_t>(1 + 2 * channel)]);
            const int low = HexDigit(hex[static_cast<size_t>(2 + 2 * channel)]);
            if (high < 0 || low < 0)
            {
                return glm::vec3(1.0f);
            }
            color[channel] = DecodeChannel(high * 16 + low);
        }
        return color;
    }

    // A texture's levels: how many it has of a whole chain, 0 where it has
    // not the whole of it.
    int WholeLevels(int side, GLuint texture)
    {
        int levels = 1;
        for (int width = side; width > 1; width /= 2)
        {
            levels++;
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        GLint last = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, levels - 1, GL_TEXTURE_WIDTH, &last);
        return (last == 1) ? levels : 0;
    }

    bool IsCompressedFormat(GLint format)
    {
        return format == GL_COMPRESSED_RGBA_BPTC_UNORM_ARB || format == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT ||
               format == GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
    }
}

const char* SceneDecals::Source()
{
    return kDecalSource;
}

void SceneDecals::Update(SceneService& scene, const glm::vec3& cameraEye, bool isShown)
{
    records.clear();
    objectSurfaces.clear();
    entt::registry& registry = scene.GetRegistry();
    auto decals = registry.view<TransformComponent, DecalComponent>();
    hasAny = isShown && decals.begin() != decals.end();
    if (!hasAny)
    {
        return;
    }

    corner = (glm::floor(glm::vec2(cameraEye.x, cameraEye.z) / kMapStepMetres + 0.5f)) * kMapStepMetres -
             glm::vec2(kMapReachMetres);

    // A surface's number by its name, looked up once a frame.
    std::unordered_map<std::string, int> surfaceByName;
    auto surfaceOf = [&](const std::string& name)
    {
        if (name.empty())
        {
            return GroundSurface;
        }
        std::unordered_map<std::string, int>::const_iterator known = surfaceByName.find(name);
        if (known != surfaceByName.end())
        {
            return known->second;
        }
        int surface = NoSurface;
        const entt::entity entity = scene.FindEntity(name);
        if (entity != entt::null && registry.all_of<HeightfieldComponent>(entity))
        {
            surface = GroundSurface;
        }
        else if (entity != entt::null && registry.all_of<MeshRendererComponent>(entity))
        {
            surface = static_cast<int>(objectSurfaces.size()) + 1;
            objectSurfaces[static_cast<std::uint32_t>(entt::to_integral(entity))] = surface;
        }
        surfaceByName[name] = surface;
        return surface;
    };

    std::vector<Found> found;
    for (entt::entity entity : decals)
    {
        const TransformComponent& transform = decals.get<TransformComponent>(entity);
        const DecalComponent& decal = decals.get<DecalComponent>(entity);
        const float halfWidth = std::abs(transform.scaleX);
        const float halfHeight = std::abs(transform.scaleY);
        if (!(decal.opacity > 0.0f) || !(decal.reach > 0.0f) || !(halfWidth > 0.0f) || !(halfHeight > 0.0f) ||
            !std::isfinite(halfWidth + halfHeight + decal.reach + transform.x + transform.y + transform.z))
        {
            continue;
        }
        const glm::vec3 middle(transform.x, transform.y, transform.z);
        const glm::vec2 fromCamera = glm::vec2(middle.x - cameraEye.x, middle.z - cameraEye.z);
        const float distance = std::max(glm::length(fromCamera) - halfWidth - halfHeight, 0.0f);
        if (distance > kMapReachMetres)
        {
            continue;
        }
        const int surface = surfaceOf(decal.surfaceName);
        if (surface == NoSurface)
        {
            continue;
        }
        const glm::mat3 turned = glm::mat3_cast(RotationMath::ToQuat(transform.rotation));
        const glm::vec3 across = turned[0] * ((transform.scaleX < 0.0f) ? -1.0f : 1.0f);
        const glm::vec3 up = turned[1] * ((transform.scaleY < 0.0f) ? -1.0f : 1.0f);
        const glm::vec3 color = LinearColor(decal.colorHex);
        // Where its bare spots fall: its own place's, so no two are alike.
        const float seed = std::fmod(std::abs(middle.x * 7.31f + middle.z * 3.17f), 97.0f);
        const float values[24] = {middle.x,
                                  middle.y,
                                  middle.z,
                                  static_cast<float>(surface),
                                  across.x / halfWidth,
                                  across.y / halfWidth,
                                  across.z / halfWidth,
                                  halfWidth,
                                  up.x / halfHeight,
                                  up.y / halfHeight,
                                  up.z / halfHeight,
                                  halfHeight,
                                  turned[2].x,
                                  turned[2].y,
                                  turned[2].z,
                                  decal.reach,
                                  color.r,
                                  color.g,
                                  color.b,
                                  std::min(decal.opacity, 1.0f),
                                  -1.0f,
                                  std::clamp(decal.roughness, 0.02f, 1.0f),
                                  std::clamp(decal.wear, 0.0f, 1.0f),
                                  seed};
        Found one;
        std::memcpy(one.record.values, values, sizeof(values));
        one.imageName = decal.imageName;
        one.order = decal.order;
        one.distance = distance;
        found.push_back(std::move(one));
    }

    // The nearest, where there are more than the map can name.
    if (found.size() > static_cast<size_t>(kMostDecals))
    {
        std::nth_element(found.begin(), found.begin() + kMostDecals, found.end(),
                         [](const Found& first, const Found& second) { return first.distance < second.distance; });
        found.resize(static_cast<size_t>(kMostDecals));
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const Found& first, const Found& second) { return first.order < second.order; });

    std::set<std::string> names;
    for (const Found& one : found)
    {
        if (!one.imageName.empty())
        {
            names.insert(one.imageName);
        }
    }
    UpdateImages(std::vector<std::string>(names.begin(), names.end()));

    for (Found& one : found)
    {
        if (!one.imageName.empty())
        {
            // One whose picture is not in yet is left out until it is.
            std::vector<Layer>::const_iterator layer = std::find_if(
                layers.begin(), layers.end(), [&](const Layer& kept) { return kept.name == one.imageName; });
            if (layer == layers.end())
            {
                continue;
            }
            one.record.values[20] = static_cast<float>(layer - layers.begin());
        }
        records.push_back(one.record);
    }

    const bool isSame = mapTexture != 0 && corner == sentCorner && records.size() == sentRecords.size() &&
                        (records.empty() ||
                         std::memcmp(records.data(), sentRecords.data(), records.size() * sizeof(Record)) == 0);
    if (!isSame)
    {
        SendMap();
    }
}

void SceneDecals::SendMap()
{
    const int rows = kDecalRows + kCellsPerSide;
    mapTexels.assign(static_cast<size_t>(kCellsPerSide) * rows * 4, 0u);
    std::vector<std::uint8_t> counts(static_cast<size_t>(kCellsPerSide) * kCellsPerSide, 0);
    for (size_t index = 0; index < records.size(); ++index)
    {
        const float* values = records[index].values;
        std::memcpy(&mapTexels[index * kTexelsPerDecal * 4], values, sizeof(records[index].values));

        // What its box covers of the ground, seen from above: a point and the
        // three sides of the box laid flat. A cell is over it unless one of
        // the directions square to a side, or to the grid, parts the two.
        const glm::vec2 middle(values[0], values[2]);
        const float halfWidth = values[7];
        const float halfHeight = values[11];
        const glm::vec2 sides[3] = {glm::vec2(values[4], values[6]) * halfWidth * halfWidth,
                                    glm::vec2(values[8], values[10]) * halfHeight * halfHeight,
                                    glm::vec2(values[12], values[14]) * values[15]};
        const glm::vec2 directions[5] = {glm::vec2(1.0f, 0.0f), glm::vec2(0.0f, 1.0f),
                                         glm::vec2(-sides[0].y, sides[0].x), glm::vec2(-sides[1].y, sides[1].x),
                                         glm::vec2(-sides[2].y, sides[2].x)};
        float reaches[5] = {};
        for (int direction = 0; direction < 5; ++direction)
        {
            for (const glm::vec2& side : sides)
            {
                reaches[direction] += std::abs(glm::dot(side, directions[direction]));
            }
            reaches[direction] +=
                0.5f * kCellMetres * (std::abs(directions[direction].x) + std::abs(directions[direction].y));
        }
        const glm::vec2 spread(reaches[0], reaches[1]);
        const glm::ivec2 first =
            glm::clamp(glm::ivec2(glm::floor((middle - spread - corner) / kCellMetres)), 0, kCellsPerSide - 1);
        const glm::ivec2 last =
            glm::clamp(glm::ivec2(glm::floor((middle + spread - corner) / kCellMetres)), 0, kCellsPerSide - 1);
        for (int row = first.y; row <= last.y; ++row)
        {
            for (int column = first.x; column <= last.x; ++column)
            {
                const glm::vec2 cell(static_cast<float>(column), static_cast<float>(row));
                const glm::vec2 from = corner + (cell + 0.5f) * kCellMetres - middle;
                bool isOver = true;
                for (int direction = 0; direction < 5 && isOver; ++direction)
                {
                    isOver = std::abs(glm::dot(from, directions[direction])) <= reaches[direction];
                }
                std::uint8_t& count = counts[static_cast<size_t>(row) * kCellsPerSide + column];
                if (!isOver || count >= kMostPerCell)
                {
                    continue;
                }
                const size_t texel = (static_cast<size_t>(row + kDecalRows) * kCellsPerSide + column) * 4;
                mapTexels[texel + count / 4] |= static_cast<std::uint32_t>(index + 1) << (8 * (count % 4));
                count++;
            }
        }
    }

    GLint bound = 0;
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    if (mapTexture == 0)
    {
        glGenTextures(1, &mapTexture);
        glBindTexture(GL_TEXTURE_2D, mapTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32UI, kCellsPerSide, rows, 0, GL_RGBA_INTEGER, GL_UNSIGNED_INT,
                     mapTexels.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, mapTexture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kCellsPerSide, rows, GL_RGBA_INTEGER, GL_UNSIGNED_INT,
                        mapTexels.data());
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(bound));
    sentRecords = records;
    sentCorner = corner;
}

// The array made again where a picture was asked for first, came in, or was
// read again from its file. One no longer used stays until then.
void SceneDecals::UpdateImages(const std::vector<std::string>& names)
{
    AssetService* assets = Contexts::Get<AssetService>();
    bool isChanged = false;
    std::vector<Layer> wanted;
    for (const std::string& name : names)
    {
        const GLuint texture = assets->TextureForName(name);
        if (texture == 0)
        {
            continue;
        }
        const Layer picture{name, texture, assets->TextureGeneration(name)};
        wanted.push_back(picture);
        isChanged = isChanged || std::none_of(layers.begin(), layers.end(),
                                              [&](const Layer& kept)
                                              {
                                                  return kept.name == picture.name && kept.texture == picture.texture &&
                                                         kept.generation == picture.generation;
                                              });
    }
    if (!isChanged)
    {
        return;
    }
    std::vector<GLuint> textures;
    for (const Layer& picture : wanted)
    {
        textures.push_back(picture.texture);
    }

    GLint boundPicture = 0;
    GLint boundArray = 0;
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundPicture);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &boundArray);

    // All of one size and one compressed format, as a game's own stamps are
    // when they are drawn for it: copied as they are, a quarter of RGBA8's
    // bytes. Else each is drawn into a layer of one size.
    GLint commonFormat = 0;
    GLint commonSide = 0;
    int largestSide = 1;
    int levels = 0;
    bool isCommon = glCopyImageSubData != nullptr && glTexStorage3D != nullptr;
    for (size_t index = 0; index < textures.size(); ++index)
    {
        GLint width = 0;
        GLint height = 0;
        GLint format = 0;
        glBindTexture(GL_TEXTURE_2D, textures[index]);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
        largestSide = std::max(largestSide, static_cast<int>(std::max(width, height)));
        if (index == 0)
        {
            commonFormat = format;
            commonSide = width;
            levels = WholeLevels(width, textures[index]);
        }
        isCommon = isCommon && width == height && width == commonSide && format == commonFormat &&
                   IsCompressedFormat(format) && levels > 0 && WholeLevels(width, textures[index]) == levels;
    }

    if (imageArray != 0)
    {
        glDeleteTextures(1, &imageArray);
    }
    glGenTextures(1, &imageArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, imageArray);
    if (isCommon)
    {
        CopyImages(textures, static_cast<GLenum>(commonFormat), commonSide, levels);
    }
    else
    {
        DrawImages(textures, std::min(largestSide, kLargestDrawnSide));
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, imageArray);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (GLAD_GL_EXT_texture_filter_anisotropic || GLAD_GL_ARB_texture_filter_anisotropic)
    {
        GLfloat largestAnisotropy = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &largestAnisotropy);
        glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY, std::min(largestAnisotropy, kAnisotropy));
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(boundArray));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundPicture));
    layers = std::move(wanted);
}

void SceneDecals::CopyImages(const std::vector<GLuint>& textures, GLenum format, int side, int levels)
{
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, levels, format, side, side, static_cast<GLsizei>(textures.size()));
    for (size_t layer = 0; layer < textures.size(); ++layer)
    {
        for (int level = 0; level < levels; ++level)
        {
            const GLsizei width = std::max(side >> level, 1);
            glCopyImageSubData(textures[layer], GL_TEXTURE_2D, level, 0, 0, 0, imageArray, GL_TEXTURE_2D_ARRAY, level,
                               0, 0, static_cast<GLint>(layer), width, width, 1);
        }
    }
}

void SceneDecals::DrawImages(const std::vector<GLuint>& textures, int side)
{
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, side, side, static_cast<GLsizei>(textures.size()), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    if (copyProgram == 0)
    {
        copyProgram = GLProgram::LinkProgram(kCopyVertexShader, kCopyFragmentShader, "SceneDecals/copy");
        glGenVertexArrays(1, &copyVertexArray);
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint program = 0;
    GLint vertexArray = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
    glGetIntegerv(GL_VIEWPORT, viewport);
    const GLenum switches[4] = {GL_BLEND, GL_DEPTH_TEST, GL_SCISSOR_TEST, GL_CULL_FACE};
    bool wasOn[4] = {};
    for (int index = 0; index < 4; ++index)
    {
        wasOn[index] = glIsEnabled(switches[index]) == GL_TRUE;
        glDisable(switches[index]);
    }

    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glViewport(0, 0, side, side);
    glUseProgram(copyProgram);
    glUniform1i(glGetUniformLocation(copyProgram, "u_picture"), 0);
    glBindVertexArray(copyVertexArray);
    for (size_t layer = 0; layer < textures.size(); ++layer)
    {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, imageArray, 0, static_cast<GLint>(layer));
        glBindTexture(GL_TEXTURE_2D, textures[layer]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glDeleteFramebuffers(1, &framebuffer);
    glBindTexture(GL_TEXTURE_2D_ARRAY, imageArray);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);

    glBindVertexArray(static_cast<GLuint>(vertexArray));
    glUseProgram(static_cast<GLuint>(program));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    for (int index = 0; index < 4; ++index)
    {
        if (wasOn[index])
        {
            glEnable(switches[index]);
        }
    }
}

void SceneDecals::Use(GLuint program)
{
    if (usedProgram != program)
    {
        usedProgram = program;
        locOn = glGetUniformLocation(program, "u_decals");
        locSurface = glGetUniformLocation(program, "u_decalSurface");
        locMap = glGetUniformLocation(program, "u_decalMap");
        locImages = glGetUniformLocation(program, "u_decalImages");
        locCells = glGetUniformLocation(program, "u_decalCells");
    }
    // Their samplers on units of their own whether or not there are any: two
    // of different kinds on one unit are an error to draw with.
    glUniform1i(locMap, kMapUnit);
    glUniform1i(locImages, kImagesUnit);
    glUniform1i(locSurface, NoSurface);
    const bool isDrawn = hasAny && mapTexture != 0;
    glUniform1i(locOn, isDrawn ? 1 : 0);
    if (!isDrawn)
    {
        return;
    }
    glUniform3f(locCells, corner.x, corner.y, kCellMetres);
    glActiveTexture(GL_TEXTURE0 + kMapUnit);
    glBindTexture(GL_TEXTURE_2D, mapTexture);
    glActiveTexture(GL_TEXTURE0 + kImagesUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, imageArray);
    glActiveTexture(GL_TEXTURE0);
}

void SceneDecals::UseSurface(int surface) const
{
    glUniform1i(locSurface, surface);
}

int SceneDecals::SurfaceOf(entt::entity entity) const
{
    std::unordered_map<std::uint32_t, int>::const_iterator found =
        objectSurfaces.find(static_cast<std::uint32_t>(entt::to_integral(entity)));
    return (found != objectSurfaces.end()) ? found->second : NoSurface;
}

void SceneDecals::Release()
{
    if (mapTexture != 0)
    {
        glDeleteTextures(1, &mapTexture);
        mapTexture = 0;
    }
    if (imageArray != 0)
    {
        glDeleteTextures(1, &imageArray);
        imageArray = 0;
    }
    if (copyProgram != 0)
    {
        GLProgram::ReleaseProgram(copyProgram);
        copyProgram = 0;
    }
    if (copyVertexArray != 0)
    {
        glDeleteVertexArrays(1, &copyVertexArray);
        copyVertexArray = 0;
    }
    records.clear();
    sentRecords.clear();
    objectSurfaces.clear();
    layers.clear();
    hasAny = false;
    usedProgram = 0;
}
