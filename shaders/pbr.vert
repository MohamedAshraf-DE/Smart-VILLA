// Scene vertex shader (main pass, probe capture and the depth/normal prepass).
#include "common/frame.glsl"
#include "common/instance.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent;

// invariant: the depth-only pre-pass and the shading pass are different programs built
// from this same source; they must produce bit-identical depth for the LEQUAL test.
invariant gl_Position;

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} vs;

void main() {
    InstanceData inst = uInstances[uInstanceBase + gl_InstanceID];
    vec4 world = inst.model * vec4(aPosition, 1.0);
    vec3 n = normalize(mat3(inst.normalMat) * aNormal);
    world.xyz = applyWind(world.xyz, inst.model[3].xyz, n, uCamPos.w);
    vs.worldPos = world.xyz;
    vs.normal   = n;
    vs.tangent  = vec4(normalize(mat3(inst.model) * aTangent.xyz), aTangent.w);
    vs.uv       = aUV;
    gl_Position = uViewProj * world;   // world -> view -> clip (perspective projection)
}
