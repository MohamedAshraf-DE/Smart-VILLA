// Per-frame and lighting data shared by all scene shaders.
// Must match the C++ structures in src/render/GpuTypes.h exactly (std140 / std430).

#define MAX_PROBES 16
#define MAX_SPOT_SHADOWS 16
#define CLUSTER_MAX_LIGHTS 64
#define PI 3.14159265359

layout(std140, binding = 0) uniform FrameData {
    mat4 uView;
    mat4 uProj;
    mat4 uViewProj;
    mat4 uInvView;
    mat4 uInvProj;
    mat4 uPrevViewProj;    // previous frame (screen-space reflections reuse last frame's image)
    vec4 uCamPos;          // xyz camera position (world), w = time in seconds
    vec4 uScreen;          // xy framebuffer size, zw = 1/size
    vec4 uFeatures;        // x sun shadows, y SSAO, z normal maps, w image-based lighting
    vec4 uFeatures2;       // x debug view, y specular on, z fog density, w capture pass (1 = probe capture)
    vec4 uFeatures3;       // x SSR, y contact shadows, z spot shadows, w number of probes
    vec4 uSkyA;            // x cos(yaw), y sin(yaw), z max prefilter mip, w ambient intensity
    vec4 uSkyB;            // second environment (time-of-day cross-fade), same layout
    vec4 uSkyMix;          // x blend A->B, y background intensity, z flat ambient (IBL off), w emissive multiplier
    vec4 uSkyTint;         // rgb tint of the sky light, w unused
    vec4 uFogColor;        // rgb fog colour, w fog start distance (m)
    vec4 uCluster;         // xy tiles, z slices, w log-depth scale
    vec4 uCluster2;        // x log-depth bias, y near, z far, w tile size (px)
    // Phase 7: rain
    mat4 uRainViewProj;    // top-down orthographic view of the static scene (rain cover map)
    vec4 uWeather;         // x rain 0..1, y surface wetness 0..1, z cover map valid, w time (s)
    vec4 uWeather2;        // xyz camera velocity (m/s), w cover map depth range (m)
    mat4 uCarFrame;        // world -> car body frame (x left, y up, z forward; origin at the road)
    vec4 uCarInfo;         // x 1 = the car is in the scene, y strength of the local mist at the camera (Phase 9), z the Silent Hill region 0..1, w headlights on (Phase 9.1)
    vec4 uFog2;            // Phase 8.1: x mountain factor (0 on the estate), y height-fog base (m), z falloff (m), w density
    vec4 uFog3;            // Phase 10: mist over the bay: x density at the water (0 away from it), y water level (m), z falloff (m), w step of the reflection dither (changes every frame under TAA)
};

// Interior light probes (one per room). Box-shaped influence volumes.
layout(std140, binding = 2) uniform ProbeData {
    vec4 uProbeMin[MAX_PROBES];      // xyz box min, w = 1 if valid
    vec4 uProbeMax[MAX_PROBES];      // xyz box max, w = intensity
    vec4 uProbeCenter[MAX_PROBES];   // xyz capture position, w = max prefilter mip
    vec4 uProbeUnionMin;             // box around all probes (+ fade margin): outside it only the sky
    vec4 uProbeUnionMax;
};

layout(std140, binding = 1) uniform LightData {
    vec4  uSunDir;         // xyz direction TOWARDS the sun, w enabled
    vec4  uSunColor;       // rgb irradiance, w = sun angular radius (tan)
    mat4  uSunViewProj[3]; // fine, coarse, north road overlap
    vec4  uSunShadow[3];   // texel size, depth range, overlap weight and north site edge (layer 2)
    ivec4 uLightCount;     // x number of local lights
    vec4  uAtlas;          // x tile scale in uv (1/tiles per row), y texel size uv, z tiles per row
};

// Local lights (std430 storage buffer, up to 256).
struct LocalLight {
    vec4 posRange;      // xyz position, w range (m)
    vec4 color;         // rgb radiant intensity, w = source radius (m) for softer highlights
    vec4 dirCosOuter;   // xyz spot axis, w cos(outer angle) (< -1.5 = point light)
    vec4 params;        // x cos(inner), y shadow tile (-1 = none), z/w unused
};
layout(std430, binding = 3) readonly buffer LightBuffer { LocalLight uLights[]; };
layout(std430, binding = 4) readonly buffer SpotShadowBuffer { mat4 uSpotShadowMatrix[]; };

// Clustered light lists (built by cluster_cull.comp for the current camera).
#ifdef CLUSTER_WRITE
layout(std430, binding = 5) writeonly buffer ClusterCounts { uint uClusterCount[]; };
layout(std430, binding = 6) writeonly buffer ClusterLights { uint uClusterLight[]; };
#else
layout(std430, binding = 5) readonly buffer ClusterCounts { uint uClusterCount[]; };
layout(std430, binding = 6) readonly buffer ClusterLights { uint uClusterLight[]; };
#endif

float linearizeDepth(float d) {   // depth-buffer value -> positive view-space distance
    float z = d * 2.0 - 1.0;
    return uProj[3][2] / (z + uProj[2][2]);
}
