// Specular pre-filtered environment (split-sum, Karis 2013): for each roughness level
// (one mip of the output) integrate the environment against the GGX lobe, assuming
// n = v = r. Rough mips are blurry; the shader picks a mip by roughness at runtime.
#define PI 3.14159265359
#include "common/sampling.glsl"

layout(binding = 0) uniform samplerCube uEnvironment;
uniform float uRoughness;
uniform float uSourceSize;
in vec3 vLocal;
layout(location = 0) out vec4 outColor;

float D_GGX(float NdotH, float a) {
    float a2 = a * a;
    float d = (NdotH * a2 - NdotH) * NdotH + 1.0;
    return a2 / (PI * d * d);
}

void main() {
    vec3 N = normalize(vLocal);
    vec3 V = N;
    if (uRoughness < 0.001) { outColor = vec4(textureLod(uEnvironment, N, 0.0).rgb, 1.0); return; }
    float a = uRoughness * uRoughness;
    const uint COUNT = 256u;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    float saTexel = 4.0 * PI / (6.0 * uSourceSize * uSourceSize);
    for (uint i = 0u; i < COUNT; ++i) {
        vec3 H = importanceSampleGGX(hammersley(i, COUNT), N, a);
        vec3 L = normalize(2.0 * dot(V, H) * H - V);
        float NdotL = dot(N, L);
        if (NdotL > 0.0) {
            float NdotH = max(dot(N, H), 0.0);
            float pdf = D_GGX(NdotH, a) * 0.25 + 1e-4;          // pdf of L (n = v)
            float saSample = 1.0 / (float(COUNT) * pdf);
            float mip = clamp(0.5 * log2(saSample / saTexel) + 1.0, 0.0, 10.0);
            sum += textureLod(uEnvironment, L, mip).rgb * NdotL;
            weight += NdotL;
        }
    }
    outColor = vec4(sum / max(weight, 1e-4), 1.0);
}
