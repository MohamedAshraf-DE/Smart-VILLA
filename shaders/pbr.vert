// Scene vertex shader (main pass, probe capture and the SSAO normal prepass).
#include "common/frame.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent;

uniform mat4 uModel;         // object -> world (hierarchical, see SceneNode)
uniform mat3 uNormalMatrix;  // inverse-transpose of uModel's 3x3: keeps normals perpendicular under non-uniform scale

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} vs;

void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    vs.worldPos = world.xyz;
    vs.normal   = normalize(uNormalMatrix * aNormal);
    vs.tangent  = vec4(normalize(mat3(uModel) * aTangent.xyz), aTangent.w);
    vs.uv       = aUV;
    gl_Position = uViewProj * world;   // world -> view -> clip (perspective projection)
}
