#pragma once
// Imports glTF / GLB (and anything else Assimp reads) into a SceneNode subtree.
// Node hierarchy and local transforms are preserved; each Assimp mesh becomes a
// GPU Mesh and each glTF metallic-roughness material becomes a Material.
#include "render/Texture.h"
#include "scene/SceneNode.h"

#include <functional>
#include <memory>
#include <string>

namespace sv {

struct ModelStats {
    size_t meshes = 0, triangles = 0, materials = 0, sourceTriangles = 0;
    double seconds = 0.0;
};

struct ModelLoadOptions {
    // Called for each material after import - lets the scene override colours/roughness
    // (e.g. picking the sofa's fabric colour) without editing the asset file.
    std::function<void(Material&)> materialOverride;
    // Phase 5 (meshoptimizer): > 0 builds a far-distance LOD with about this fraction of
    // the triangles - solid parts by edge-collapse simplification (meshopt_simplify),
    // foliage by thinning whole leaf cards and enlarging the survivors (keeps the canopy
    // silhouette and coverage; collapsing alpha cards would leave holes).
    float farLod = 0.0f;
};

std::unique_ptr<SceneNode> loadModel(const std::string& path, TextureCache& textures,
                                     const ModelLoadOptions& options = {}, ModelStats* stats = nullptr);

} // namespace sv
