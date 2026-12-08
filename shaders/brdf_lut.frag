// 2D lookup table of the split-sum BRDF integral: for (n.v, roughness) stores the scale
// (R) and bias (G) applied to F0:  integral of BRDF * cos = F0 * A + B.
#define PI 3.14159265359
#include "common/sampling.glsl"

in vec2 vUV;
layout(location = 0) out vec2 outValue;

float V_SmithGGXCorrelated(float NdotV, float NdotL, float a) {
    float a2 = a * a;
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / (gv + gl);
}

void main() {
    float NdotV = max(vUV.x, 1e-3), roughness = vUV.y;
    float a = roughness * roughness;
    vec3 V = vec3(sqrt(1.0 - NdotV * NdotV), 0.0, NdotV);
    vec3 N = vec3(0.0, 0.0, 1.0);
    float A = 0.0, B = 0.0;
    const uint COUNT = 1024u;
    for (uint i = 0u; i < COUNT; ++i) {
        vec3 H = importanceSampleGGX(hammersley(i, COUNT), N, a);
        vec3 L = normalize(2.0 * dot(V, H) * H - V);
        float NdotL = max(L.z, 0.0), NdotH = max(H.z, 0.0), VdotH = max(dot(V, H), 0.0);
        if (NdotL > 0.0) {
            // pdf = D * NdotH / (4 VdotH)  ->  weight = V * 4 * NdotL * VdotH / NdotH
            float Gv = V_SmithGGXCorrelated(NdotV, NdotL, a) * 4.0 * NdotL * VdotH / max(NdotH, 1e-4);
            float Fc = pow(max(1.0 - VdotH, 0.0), 5.0);
            A += (1.0 - Fc) * Gv;
            B += Fc * Gv;
        }
    }
    outValue = vec2(A, B) / float(COUNT);
}
