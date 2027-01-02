#pragma once
#include "Infrastructure/MeshRig.h"
#include "Infrastructure/MeshVertex.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// A material a mesh file carries for one of its parts (photoreal.md M3b): a
// glTF primitive's, in glTF's metallic-roughness model and its units — the
// base colour linear, the factors as the file writes them. Its images are
// asset names: a file beside the mesh, by its path from the assets folder, or
// one the file embeds, named "<mesh>#image<n>" (AssetService serves both).
struct MeshMaterial
{
    glm::vec3 baseColor = glm::vec3(1.0f);
    float metallic = 1.0f;
    float roughness = 1.0f;
    float normalScale = 1.0f;
    glm::vec3 emissive = glm::vec3(0.0f);
    // KHR_materials_transmission and KHR_materials_ior (photoreal.md M3c).
    float transmission = 0.0f;
    float ior = 1.5f;
    std::string baseColorTexture;
    std::string metallicRoughnessTexture;
    std::string normalTexture;
    // glTF's emissive map (times `emissive`) and occlusion map (its red, by
    // `occlusionStrength`), graphics-quality.md M5.
    std::string emissiveTexture;
    std::string occlusionTexture;
    float occlusionStrength = 1.0f;
    // glTF's alphaMode: opaque, a cutout at `alphaCutoff` ("MASK"), or
    // blended ("BLEND", drawn with what is seen through); and doubleSided,
    // a back face lit as its own side.
    enum class AlphaMode
    {
        Opaque,
        Mask,
        Blend
    };
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    // A blended part's own alpha, its base colour's: how much of what is
    // behind it it covers. 1 for one whose image alone says it.
    float opacity = 1.0f;
    bool isDoubleSided = false;
    // A soft white light from above that the part is lit by in place of the
    // scene's own, the share x of it (sands-engine.md E113): how bright a face
    // turned down (y) and one turned up (z) is, against level ground's light.
    // The material's extras say it: "softLight", "softLightBelow" and
    // "softLightAbove".
    glm::vec3 softLight = glm::vec3(0.0f, 0.5f, 1.5f);
    // KHR_texture_transform of the base colour's image, which every image
    // of the part is laid on by: its UVs (as the file has them, V down)
    // scaled, turned counter-clockwise by radians and moved.
    glm::vec2 uvOffset = glm::vec2(0.0f);
    glm::vec2 uvScale = glm::vec2(1.0f);
    float uvRotation = 0.0f;
    // Of a material that says what it is made of (materials.md M2): a file's
    // KHR_materials_clearcoat, or a name of a project's library in its
    // extras ("material"), makes its coat its own, so the scene's coat is not
    // laid over it: the coat's weight (0 none) and roughness.
    bool hasOwnCoat = false;
    float coat = 0.0f;
    float coatRoughness = 0.03f;
    // KHR_materials_sheen: a soft light at the edge of cloth and rubber, its
    // colour (black none) and roughness.
    glm::vec3 sheenColor = glm::vec3(0.0f);
    float sheenRoughness = 0.5f;
    // Its micro detail, the extras' "detail" ({"kind", "millimetres",
    // "strength"}): a relief too fine for its maps, laid on near the camera.
    // Its kind: 0 none, 1 grain (any kind but "brushed"), 2 brushed.
    int detailKind = 0;
    float detailMillimetres = 1.0f;
    float detailStrength = 0.0f;
    // A shine painted on its glass, the extras' "shine" ({"strength",
    // "across", "up"}): two soft bands aslant it, a wide one and a thin, as
    // bright as x of the sun (0 none), a pair each y repeats of its U and z of
    // its V.
    glm::vec3 shine = glm::vec3(0.0f);

    bool operator==(const MeshMaterial& other) const
    {
        return baseColor == other.baseColor && metallic == other.metallic && roughness == other.roughness &&
               normalScale == other.normalScale && emissive == other.emissive && transmission == other.transmission &&
               ior == other.ior && baseColorTexture == other.baseColorTexture &&
               metallicRoughnessTexture == other.metallicRoughnessTexture && normalTexture == other.normalTexture &&
               emissiveTexture == other.emissiveTexture && occlusionTexture == other.occlusionTexture &&
               occlusionStrength == other.occlusionStrength && alphaMode == other.alphaMode &&
               alphaCutoff == other.alphaCutoff && opacity == other.opacity && isDoubleSided == other.isDoubleSided &&
               softLight == other.softLight && hasOwnCoat == other.hasOwnCoat && coat == other.coat &&
               coatRoughness == other.coatRoughness && sheenColor == other.sheenColor &&
               sheenRoughness == other.sheenRoughness && detailKind == other.detailKind &&
               detailMillimetres == other.detailMillimetres && detailStrength == other.detailStrength &&
               shine == other.shine &&
               uvOffset == other.uvOffset && uvScale == other.uvScale && uvRotation == other.uvRotation;
    }
    bool operator!=(const MeshMaterial& other) const { return !(*this == other); }
};

// A run of a mesh's vertices drawn in one material: three vertices a
// triangle, from firstVertex on, which is also the run of its indices once its
// vertices are shared (MeshShare.h). -1 is no material of the file's own,
// which is drawn in the MeshRenderer's.
struct MeshSection
{
    unsigned int firstVertex = 0;
    unsigned int vertexCount = 0;
    int materialIndex = -1;
};

// What a mesh file is read into. A file with no sections is one part, in the
// MeshRenderer's material, as every mesh was before files could say more.
struct MeshImport
{
    struct EmbeddedImage
    {
        std::string name;
        // The image file's own bytes (PNG, JPEG), decoded when it is drawn.
        std::vector<unsigned char> encoded;
    };

    std::vector<MeshVertex> vertices;
    // The vertices above shared (ShareVertices, graphics-quality.md M2), done
    // where the file is read, off the main thread: each place of `vertices`
    // as the shared vertex it is, and each shared vertex by the first place
    // it stands. Empty until shared.
    std::vector<unsigned int> sharedIndices;
    std::vector<unsigned int> sharedFrom;
    // Closed and wound outward (IsClosedOutward), found where it was read.
    bool isClosed = false;
    std::vector<MeshSection> sections;
    std::vector<MeshMaterial> materials;
    std::vector<EmbeddedImage> images;
    // A rigged file's nodes, skin and clips (MeshRig.h), the vertices above
    // its rest pose; null for any other mesh.
    std::shared_ptr<MeshRig> rig;
};
