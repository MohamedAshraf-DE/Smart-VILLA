// Diffuse irradiance convolution:  E(n) = integral over hemisphere of L(w) (n.w) dw
// estimated with cosine-weighted importance sampling (pdf = cos/PI, so each sample
// contributes PI * L / N ... divided by PI for Lambert -> plain average of L).
// Sampling a blurrier mip level per sample (filtered importance sampling, Krivanek 2008)
// removes noise with few samples.
#define PI 3.14159265359
#include "common/sampling.glsl"

layout(binding = 0) uniform samplerCube uEnvironment;
uniform float uSourceSize;   // face resolution of the source cube map
in vec3 vLocal;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = normalize(vLocal);
    const uint COUNT = 512u;
    vec3 sum = vec3(0.0);
    float saSample, saTexel = 4.0 * PI / (6.0 * uSourceSize * uSourceSize);
    for (uint i = 0u; i < COUNT; ++i) {
        vec2 xi = hammersley(i, COUNT);
        float phi = 2.0 * PI * xi.x;
        float cosT = sqrt(1.0 - xi.y), sinT = sqrt(xi.y);
        vec3 L = tangentToWorld(vec3(cos(phi) * sinT, sin(phi) * sinT, cosT), N);
        float pdf = cosT / PI;
        saSample = 1.0 / (float(COUNT) * pdf + 1e-4);
        float mip = clamp(0.5 * log2(saSample / saTexel) + 1.0, 0.0, 10.0);
        sum += textureLod(uEnvironment, L, mip).rgb;
    }
    outColor = vec4(sum / float(COUNT), 1.0);
}
