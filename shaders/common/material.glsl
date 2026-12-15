// Material uniforms + texture sampling, shared by the main, prepass and shadow shaders.
// See src/render/Material.h for the meaning of each parameter.

layout(binding = 0) uniform sampler2D uAlbedoMap;     // sRGB -> sampled as linear
layout(binding = 1) uniform sampler2D uNormalMap;     // RG = tangent-space XY
layout(binding = 2) uniform sampler2D uRoughnessMap;
layout(binding = 3) uniform sampler2D uMetallicMap;
layout(binding = 4) uniform sampler2D uOcclusionMap;
layout(binding = 5) uniform sampler2D uEmissiveMap;

uniform vec4  uBaseColor;
uniform vec3  uEmissive;      // colour * intensity * light-group level (linear HDR)
uniform vec4  uPBR;           // x metallic, y roughness, z normal scale, w occlusion strength
uniform vec4  uUV;            // xy scale, zw offset
uniform vec4  uUV2;           // x rotation (rad), y macro variation, zw normal-map extra scale
uniform ivec4 uChannels;      // x roughness channel, y metallic channel, z AO channel, w shading model
uniform ivec4 uModes;         // x alpha mode (0 opaque 1 mask 2 glass 3 additive), y double sided, z alpha-to-coverage
uniform float uAlphaCutoff;
uniform float uTransmission;
uniform vec4  uClearcoat;     // x strength, y roughness (car paint, lacquer)
uniform vec4  uWater;         // x water level (y, m), y caustics strength, z layer (Material::layer), w unused
uniform vec4  uSheen;         // rgb sheen colour (velvet, fabrics), w sheen roughness
uniform vec4  uWaterAbsorb;   // rgb absorption coefficient per metre (water)
uniform vec4  uWaterScatter;  // rgb in-scattering colour (water)
uniform vec4  uWaterGlow;     // rgb radiance in-scattered from the underwater lights (night)

#define SHADING_STANDARD 0
#define SHADING_FOLIAGE  1
#define SHADING_FLAME    2
#define SHADING_SCREEN   3
#define SHADING_WATER    4
#define SHADING_TERRAIN  5
#define SHADING_SEA      6
#define SHADING_ROAD     7

vec2 materialUV(vec2 uv) {
    vec2 s = uv * uUV.xy;
    float c = cos(uUV2.x), n = sin(uUV2.x);
    return vec2(c * s.x - n * s.y, n * s.x + c * s.y) + uUV.zw;
}

float pickChannel(vec4 v, int ch) { return ch == 0 ? v.r : ch == 1 ? v.g : ch == 2 ? v.b : v.a; }

// cheap value noise for macro variation (breaks up visible texture repetition)
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float valueNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
}

// Alpha used for the alpha test of cut-out materials (leaves).
float materialAlpha(vec2 uv) {
    return texture(uAlbedoMap, materialUV(uv)).a * uBaseColor.a;
}
