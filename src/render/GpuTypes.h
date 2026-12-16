#pragma once
// C++ mirrors of the GPU buffers declared in shaders/common/frame.glsl and instance.glsl.
// std140 (uniform blocks) and std430 (storage buffers) layouts: every member here is a
// vec4 / mat4 / ivec4 so the C++ and GLSL memory layouts are identical without padding.
#include <glm/glm.hpp>

namespace sv::gpu {

constexpr int kMaxProbes = 16;
constexpr int kMaxLights = 256;
constexpr int kMaxSpotShadows = 16;
constexpr int kClusterMaxLights = 64;      // must match CLUSTER_MAX_LIGHTS
constexpr int kClusterSlices = 24;
constexpr int kClusterTilePx = 64;

struct FrameData {                         // uniform block, binding 0
    glm::mat4 view, proj, viewProj, invView, invProj, prevViewProj;
    glm::vec4 camPos, screen, features, features2, features3;
    glm::vec4 skyA, skyB, skyMix, skyTint, fogColor, cluster, cluster2;
    glm::mat4 rainViewProj;                // Phase 7: rain cover map
    glm::vec4 weather, weather2;
    glm::mat4 carFrame;
    glm::vec4 carInfo;
    glm::vec4 fog2;   // Phase 8.1: x mountain factor, y height-fog base height (m), z falloff (m), w density
    glm::vec4 fog3;   // Phase 10: mist over the bay: x density at the water, y water level (m), z falloff (m)
};

struct LightData {                         // uniform block, binding 1
    glm::vec4 sunDir, sunColor;
    glm::mat4 sunViewProj[3];
    glm::vec4 sunShadow[3];
    glm::ivec4 lightCount;
    glm::vec4 atlas;
};

struct ProbeData {                         // uniform block, binding 2
    glm::vec4 probeMin[kMaxProbes], probeMax[kMaxProbes], probeCenter[kMaxProbes];
    glm::vec4 unionMin, unionMax;          // box around every probe's influence (+ its fade margin)
};

struct Light {                             // storage buffer, binding 3
    glm::vec4 posRange, color, dirCosOuter, params;
};

struct Instance {                          // storage buffer, binding 0
    glm::mat4 model, normalMat;
};

struct Exposure {                          // storage buffer, binding 8 (written by exposure.comp)
    float adaptedLog2, targetLog2, exposure, measuredLog2;
};

static_assert(sizeof(FrameData) == 8 * 64 + 17 * 16, "FrameData layout");
static_assert(sizeof(LightData) == 2 * 16 + 3 * 64 + 3 * 16 + 16 + 16, "LightData layout");
static_assert(sizeof(Light) == 64, "Light layout");

} // namespace sv::gpu
