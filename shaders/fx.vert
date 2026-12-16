// Phase 8.4: effect sprites (src/render/Effects.h). One instanced quad each, no vertex data.
#include "common/frame.glsl"

struct FxSprite { vec4 posSize; vec4 color; vec4 axisU; vec4 axisV; };
layout(std430, binding = 10) readonly buffer FxBuffer { FxSprite uFx[]; };

out vec2 vQuad;
out vec4 vColor;
flat out int vKind;
flat out float vSeed;
flat out vec3 vFace;
out float vAbove;   // a fog glow's height above the road (axisV.xyz: road normal x height of its centre)

void main() {
    FxSprite s = uFx[gl_InstanceID];
    vec2 q = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    vQuad = q;
    vColor = s.color;
    vKind = int(s.axisU.w + 0.5);
    vSeed = s.axisV.w;
    vFace = vKind == 3 ? normalize(cross(s.axisU.xyz, s.axisV.xyz)) : vec3(0.0);
    vec3 p = s.posSize.xyz;
    vec3 wp;
    if (vKind >= 2) {
        wp = p + s.axisU.xyz * q.x + s.axisV.xyz * q.y;
    } else if (vKind == 1 && dot(s.axisU.xyz, s.axisU.xyz) > 1e-8) {
        // streak: long axis along the motion, its width facing the camera
        vec3 toCam = normalize(uCamPos.xyz - p);
        vec3 side = cross(s.axisU.xyz, toCam);
        float sl = length(side);
        side = sl > 1e-6 ? side / sl : uInvView[1].xyz;
        wp = p + s.axisU.xyz * q.x + side * (q.y * s.posSize.w);
    } else {
        float c = cos(s.axisV.w), sn = sin(s.axisV.w);
        vec2 r = vec2(c * q.x - sn * q.y, sn * q.x + c * q.y) * s.posSize.w;
        wp = p + uInvView[0].xyz * r.x + uInvView[1].xyz * r.y;
    }
    float above = length(s.axisV.xyz);
    vAbove = vKind == 1 && above > 1e-4 ? above + dot(wp - p, s.axisV.xyz / above) : 1e3;
    gl_Position = uViewProj * vec4(wp, 1.0);
}
