// Per-frame and lighting data shared by all scene shaders (std140 uniform blocks).
// Must match FrameUBO / LightUBO in src/render/Renderer.h exactly.

#define MAX_LIGHTS 32
#define PI 3.14159265359

layout(std140, binding = 0) uniform FrameData {
    mat4 uView;
    mat4 uProj;
    mat4 uViewProj;
    mat4 uInvView;
    mat4 uInvProj;
    vec4 uCamPos;          // xyz camera position (world), w = time in seconds
    vec4 uScreen;          // xy framebuffer size, zw = 1/size
    vec4 uFeatures;        // x shadows, y SSAO, z normal maps, w image-based lighting
    vec4 uFeatures2;       // x debug view, y specular on, z fog density, w capture pass (1 = probe capture)
    vec4 uSkyRot;          // x cos(yaw), y sin(yaw), z sky background intensity, w sky prefilter max mip
    vec4 uSkyTint;         // rgb sky tint, w flat ambient used when IBL is disabled
    vec4 uProbeMin[2];     // xyz box min, w = weight multiplier (0 disables the probe)
    vec4 uProbeMax[2];     // xyz box max, w = probe intensity
    vec4 uProbeCenter[2];  // xyz capture position, w = probe prefilter max mip
    vec4 uFogColor;        // rgb fog colour, w = fog start distance (m)
    vec4 uExtra;           // x sky ambient intensity, y emissive multiplier, z/w unused
};

layout(std140, binding = 1) uniform LightData {
    vec4  uSunDir;         // xyz direction TOWARDS the sun, w enabled
    vec4  uSunColor;       // rgb irradiance
    mat4  uSunViewProj;
    vec4  uShadowParams;   // x texel size (m), y depth range (m), z tan(sun angular radius), w normal offset (texels)
    ivec4 uLightCount;     // x number of local lights
    vec4  uLightPos[MAX_LIGHTS];    // xyz position, w range
    vec4  uLightColor[MAX_LIGHTS];  // rgb colour * intensity
    vec4  uLightSpot[MAX_LIGHTS];   // xyz spot axis, w cos(outer angle) (< -1.5: point light)
    vec4  uLightSpot2[MAX_LIGHTS];  // x cos(inner angle)
};
