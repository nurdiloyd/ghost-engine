#pragma once
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/TextureLoader.h"

#include <string>
#include <unordered_set>

// What a mesh file's materials read of each image the file embeds, which is
// what says how the image is block compressed (sands-engine.md E65): a
// normal map BC5, its X and Y (E65c), since BC1 bends a normal map's light
// in blocks; a metal-roughness map BC5, roughness and metalness each a
// channel of its own, where BC1, its channels sharing their ends, left a few
// texels of Sands' maps 19 to 28 steps of 255 out; an occlusion map as
// numbers in every channel; anything else as colour. One reading of it for
// the game's loading (AssetService) and for an export that carries the
// images already encoded (E87), so the two never disagree on a key.
struct EmbeddedMapUses
{
    std::unordered_set<std::string> normalMaps;
    std::unordered_set<std::string> roughnessMetalMaps;
    // Images read as numbers in every channel: occlusion maps.
    std::unordered_set<std::string> dataMaps;

    void Add(const MeshImport& import)
    {
        for (const MeshMaterial& material : import.materials)
        {
            if (!material.normalTexture.empty())
            {
                normalMaps.insert(material.normalTexture);
            }
            if (!material.metallicRoughnessTexture.empty())
            {
                roughnessMetalMaps.insert(material.metallicRoughnessTexture);
            }
            // An occlusion map's red, which a metal-roughness map's
            // compression would leave out where the two are one image, as
            // glTF's often are.
            if (!material.occlusionTexture.empty())
            {
                dataMaps.insert(material.occlusionTexture);
            }
        }
    }

    void Clear()
    {
        normalMaps.clear();
        roughnessMetalMaps.clear();
        dataMaps.clear();
    }

    TextureLoader::CompressionKind KindOf(const std::string& image) const
    {
        if (dataMaps.count(image) != 0)
        {
            return TextureLoader::CompressionKind::Data;
        }
        if (normalMaps.count(image) != 0)
        {
            return TextureLoader::CompressionKind::Normal;
        }
        if (roughnessMetalMaps.count(image) != 0)
        {
            return TextureLoader::CompressionKind::RoughnessMetal;
        }
        return TextureLoader::CompressionKind::Colour;
    }
};
