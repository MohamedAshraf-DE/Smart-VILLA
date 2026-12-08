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

// Distance fade of small instanced plants (lawn grass): x start, y end (m); 0 = off.
// z: bend the normal towards +Y (0..1) so grass is shaded like the ground it grows from.
uniform vec4 uFade;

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
    if (uFade.z > 0.0) n = normalize(mix(n, vec3(0.0, 1.0, 0.0), uFade.z));
    world.xyz = applyWind(world.xyz, inst.model[3].xyz, n, uCamPos.w);
    if (uFade.y > 0.0) {   // shrink towards a point just below the ground: thins out smoothly
        vec3 o = inst.model[3].xyz;
        float f = 1.0 - smoothstep(uFade.x, uFade.y, distance(uCamPos.xyz, o));
        world.xyz = mix(o - vec3(0.0, 0.04, 0.0), world.xyz, f);
    }
    vs.worldPos = world.xyz;
    vs.normal   = n;
    vs.tangent  = vec4(normalize(mat3(inst.model) * aTangent.xyz), aTangent.w);
    vs.uv       = aUV;
    gl_Position = uViewProj * world;   // world -> view -> clip (perspective projection)
}
