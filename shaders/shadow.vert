// Shadow-map pass (sun cascades and spot-light atlas tiles): depth as seen from the light.
#include "common/instance.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec2 aUV;

uniform mat4 uLightViewProj;

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} vs;
flat out float vLodFade;

void main() {
    InstanceData inst = uInstances[uInstanceBase + gl_InstanceID];
    vLodFade = inst.normalMat[3][3];
    vec4 world = inst.model * vec4(aPosition, 1.0);
    vs.uv = aUV;
    vs.worldPos = world.xyz;
    vs.normal = vec3(0.0, 1.0, 0.0);
    vs.tangent = vec4(1.0, 0.0, 0.0, 1.0);
    gl_Position = uLightViewProj * world;
}
