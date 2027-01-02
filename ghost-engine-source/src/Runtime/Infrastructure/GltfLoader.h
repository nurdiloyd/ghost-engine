#pragma once
#include "Infrastructure/MeshImport.h"

#include <string>

// Reads a glTF 2.0 file — `.gltf` with its buffers and images beside it or
// inlined as data URIs, and `.glb` with them in its binary chunk — into the
// engine's one vertex format, a part a primitive with the material it names
// (photoreal.md M3b).
//
// The parsing is cgltf's (v1.15, MIT, vendored in Plugins/cgltf, never
// edited): the file format, accessors of every component type, sparse ones
// and data URIs are its, and what is left here is what a part of a mesh means
// to this engine (photoreal.md D5).
//
// What it reads: the default scene's nodes (every root node if it names
// none), their transforms baked into the vertices, and every triangle
// primitive's POSITION, NORMAL and TEXCOORD_0, three vertices a triangle; and
// each primitive's metallic-roughness material — the base colour, metallic
// and roughness, each times its texture; the normal map and its scale; the
// emissive colour times KHR_materials_emissive_strength; and transmission and
// its index of refraction (KHR_materials_transmission, KHR_materials_ior;
// photoreal.md M3c). Images embedded in the file are handed back by name,
// "<assetName>#image<n>"; one beside it is named by its path from the assets
// folder, which `assetName` (the mesh's own path from there) says where it is.
//
// A file with a skin or an animation is rigged (skeletal-animation.md M1):
// every node, parents first, with its rest transform; each skin's joints and
// inverse bind matrices, one palette, a mesh of no skin riding its own node;
// JOINTS_0 and WEIGHTS_0, four a vertex, the weights made to add up to 1;
// and every animation's translation, rotation and scale channels, step,
// linear or cubic spline, as clips by their names (`clip<n>` for none). Its
// vertices are drawn at the rest pose, its nodes at their own transforms,
// and the rig is handed back beside them (MeshImport::rig) for a pose to
// move.
//
// Its materials' emissive and occlusion maps, alpha mode (a cutout at its
// cutoff, or blended with what is seen through, by its base colour's alpha
// and its image's), doubleSided and the base colour's KHR_texture_transform,
// which every image of the part is laid on by (graphics-quality.md M5).
//
// What a material is made of (materials.md M2): KHR_materials_clearcoat's
// factors, the part's own coat in place of the scene's; KHR_materials_sheen's
// colour and roughness; and its extras' "material" (a name of a project's
// library, which makes its coat its own, none unless it has a clearcoat) and
// "detail" (its micro relief: kind, millimetres, strength) and "shine" (the
// bands painted on its glass: strength, and its repeats across and up the UVs).
//
// What it does not: transmission, clearcoat and sheen maps, a texture on a second UV set or a
// transform of its own on an image other than the base colour's, a volume
// and the other material extensions,
// Draco or meshopt compression, morph targets and the clips that weigh them,
// joints past four a vertex, cameras and lights. What it skips it says once
// per file in the log. A file it cannot read at all is refused, which draws
// the fallback cube — never a half-built mesh.
namespace GltfLoader
{
    bool Load(const std::string& filePath, const std::string& assetName, MeshImport& outImport);
}
