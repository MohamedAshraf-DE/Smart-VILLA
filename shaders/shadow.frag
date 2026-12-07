// Depth is written automatically; only alpha-tested materials (leaves) need work here.
#include "common/material.glsl"

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} fs;

void main() {
    if (uModes.x == 1 && materialAlpha(fs.uv) < uAlphaCutoff) discard;
}
