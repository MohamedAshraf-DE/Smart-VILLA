// Depth + view-space normal prepass, input of the SSAO pass.
#include "common/frame.glsl"
#include "common/material.glsl"

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} fs;

layout(location = 0) out vec4 outNormal;

void main() {
    if (uModes.x == 1 && materialAlpha(fs.uv) < uAlphaCutoff) discard;
    vec3 N = normalize(fs.normal);
    if (uModes.y == 1 && !gl_FrontFacing) N = -N;
    outNormal = vec4(normalize(mat3(uView) * N), 1.0);
}
