// Depth + view-space normal prepass: input of SSAO, contact shadows, screen-space
// reflections and the water refraction depth.
#include "common/frame.glsl"
#include "common/material.glsl"
#include "common/lodfade.glsl"

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} fs;
flat in float vLodFade;

layout(location = 0) out vec4 outNormal;

void main() {
    if (lodDiscard(vLodFade)) discard;
    float coverage = 1.0;
    if (uModes.x == 1) {
        float a = materialAlpha(fs.uv);
        if (uModes.z == 1) {
            // alpha-to-coverage, exactly as pbr.frag computes it: the depth pre-pass of the
            // MSAA main target must cover the same samples the shading pass will colour
            coverage = clamp((a - uAlphaCutoff) / max(fwidth(a), 1e-4) + 0.5, 0.0, 1.0);
            if (coverage <= 0.0) discard;
        } else if (a < uAlphaCutoff) discard;
    }
    vec3 N = normalize(fs.normal);
    if (uModes.y == 1 && !gl_FrontFacing) N = -N;
    outNormal = vec4(normalize(mat3(uView) * N), coverage);
}
