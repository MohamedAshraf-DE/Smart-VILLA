// Screen-space ambient occlusion (Crytek 2007 / normal-oriented hemisphere variant).
// For each pixel: reconstruct its view-space position from depth, place 16 samples in
// the hemisphere around the normal, project them, and count how many lie behind the
// stored depth (= occluded). A range check stops distant geometry from darkening.
#include "common/frame.glsl"

layout(binding = 0) uniform sampler2D uDepth;
layout(binding = 1) uniform sampler2D uNormals;   // view-space
layout(binding = 2) uniform sampler2D uNoise;     // 4x4 random rotation vectors
uniform vec3  uKernel[16];
uniform float uRadius;
uniform float uIntensity;
in vec2 vUV;
layout(location = 0) out float outAO;

vec3 viewPosFromDepth(vec2 uv) {
    float z = texture(uDepth, uv).r * 2.0 - 1.0;
    vec4 p = uInvProj * vec4(uv * 2.0 - 1.0, z, 1.0);
    return p.xyz / p.w;
}

void main() {
    float depth = texture(uDepth, vUV).r;
    if (depth >= 1.0) { outAO = 1.0; return; }
    vec3 P = viewPosFromDepth(vUV);
    vec3 N = normalize(texture(uNormals, vUV).xyz);
    vec2 noiseScale = uScreen.xy / 4.0;
    vec3 rnd = vec3(texture(uNoise, vUV * noiseScale).xy * 2.0 - 1.0, 0.0);
    vec3 T = normalize(rnd - N * dot(rnd, N));
    vec3 B = cross(N, T);
    mat3 TBN = mat3(T, B, N);
    float occlusion = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec3 s = P + TBN * uKernel[i] * uRadius;
        vec4 clip = uProj * vec4(s, 1.0);
        vec2 suv = clip.xy / clip.w * 0.5 + 0.5;
        if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
        float sceneZ = viewPosFromDepth(suv).z;
        float rangeCheck = smoothstep(0.0, 1.0, uRadius / max(abs(P.z - sceneZ), 1e-4));
        occlusion += (sceneZ >= s.z + 0.02 ? 1.0 : 0.0) * rangeCheck;
    }
    outAO = pow(clamp(1.0 - occlusion / 16.0, 0.0, 1.0), uIntensity);
}
