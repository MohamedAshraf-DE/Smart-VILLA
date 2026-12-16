#pragma once
// Metallic-roughness PBR material (same model as glTF 2.0 / Unity HDRP Lit / Unreal).
//
//   baseColor  : albedo for dielectrics, specular colour (F0) for metals  (linear RGB)
//   metallic   : 0 = dielectric (F0 = 0.04), 1 = metal (F0 = baseColor, no diffuse)
//   roughness  : perceptual roughness; the BRDF uses alpha = roughness^2
//   normal map : tangent-space perturbation of the surface normal
//   occlusion  : baked small-scale ambient occlusion (affects indirect light only)
//   emissive   : light emitted by the surface (linear, HDR - may exceed 1)
//
// Each factor multiplies its texture. Roughness / metallic / AO textures may be one
// packed image (glTF "ARM": R = AO, G = roughness, B = metallic): the *Channel
// fields say which channel to read.
#include "render/Texture.h"

#include <glm/glm.hpp>
#include <string>

namespace sv {

enum class AlphaMode { Opaque = 0, Mask = 1, Glass = 2, Additive = 3 };
enum class ShadingModel { Standard = 0, Foliage = 1, Flame = 2, Screen = 3, Water = 4, Terrain = 5, Sea = 6, Road = 7 };

struct Material {
    std::string name;

    glm::vec4 baseColor{1.0f};
    float     metallic = 0.0f;
    float     roughness = 0.5f;
    float     normalScale = 1.0f;
    float     occlusionStrength = 1.0f;
    glm::vec3 emissive{0.0f};
    float     emissiveIntensity = 1.0f;
    int       lightGroup = -1;            // >=0: emissive follows that light group's on/off level

    TexturePtr albedoMap, normalMap, roughnessMap, metallicMap, occlusionMap, emissiveMap;
    int roughnessChannel = 0, metallicChannel = 0, occlusionChannel = 0;

    // UV transform: uv' = rotate(uv * uvScale, uvRotation) + uvOffset.
    // For procedural architecture uv is in metres, so uvScale = 1 / (metres per texture tile).
    glm::vec2 uvScale{1.0f};
    glm::vec2 uvOffset{0.0f};
    float     uvRotation = 0.0f;           // radians
    float     macroVariation = 0.0f;       // 0..1 low-frequency tint noise to hide texture tiling
    glm::vec2 normalUVScale{1.0f};         // extra tiling for the normal map only (glTF KHR_texture_transform)

    AlphaMode    alphaMode = AlphaMode::Opaque;
    float        alphaCutoff = 0.5f;
    bool         doubleSided = false;
    ShadingModel shading = ShadingModel::Standard;
    float        layer = 0.0f;   // shading-model sub-type (Road: 0 asphalt, 1 white paint, 2 yellow paint; 3 retaining wall, 4 guardrail)
    float        transmission = 0.0f;      // glass: fraction of light passing through
    bool         castShadow = true;
    bool         alphaToCoverage = true;   // Mask materials: MSAA coverage from alpha (smooth leaf edges)

    // Extra lobes (glTF KHR_materials_clearcoat / KHR_materials_sheen)
    float     clearcoat = 0.0f;            // clear lacquer layer strength (car paint, piano lacquer)
    float     clearcoatRoughness = 0.03f;
    glm::vec3 sheenColor{0.0f};            // velvet / fabric rim sheen
    float     sheenRoughness = 0.0f;       // 0 = no sheen

    // Vegetation wind (vertex animation): x sway at the top (m), y leaf flutter (m),
    // z plant height (m), w phase variation
    glm::vec4 wind{0.0f};
    // Phase 9 hierarchical wind: x branch swing (rad), y twig flutter (rad), z mode (0 = no branch data,
    // 1 = tree with branch pivots, 2 = ground cover clumps), w answer to passing vehicles / feet 0..1
    glm::vec4 wind2{0.0f};
    glm::vec2 forestTree{0.0f};   // nominal height, impostor flag (independent of wind toggle)
    // Distance fade (instanced lawn grass): between x and y metres from the camera each
    // instance shrinks into the ground in the vertex shader (no popping, no pre-pass
    // mismatch). 0 = off.
    glm::vec2 distanceFade{0.0f};
    // 0..1: bend the shading normal towards +Y (lawn grass is lit like the turf it stands
    // on, so the instanced blades and the ground texture read as one surface)
    float groundNormal = 0.0f;
    // Phase 6 lawn: procedural blades built in the vertex shader (see shaders/common/grass.glsl),
    // and the mowing-stripe shade on the lawn ground beneath them
    bool  grassBlades = false;
    bool  lawnStripes = false;
    // Pool: water surface height for underwater caustics on this material (y, m)
    float     waterLevel = -1e9f;
    float     caustics = 0.0f;
    // Water surface (ShadingModel::Water): absorption per metre and scattering colour
    glm::vec3 waterAbsorption{0.45f, 0.11f, 0.075f};
    glm::vec3 waterScatter{0.02f, 0.11f, 0.13f};
    // Underwater lights (night): radiance in-scattered by the water volume, scaled by the
    // on/off level of light group waterGlowGroup (the pool lights)
    glm::vec3 waterGlow{0.0f};
    int       waterGlowGroup = -1;
};

using MaterialPtr = std::shared_ptr<Material>;

} // namespace sv
