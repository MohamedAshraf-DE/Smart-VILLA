// Sky: full-screen triangle placed on the far plane (depth = 1); drawn after opaque
// geometry with depth test LEQUAL so it only fills pixels nothing else covered.
#include "common/frame.glsl"
out vec3 vDir;

void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    vec4 viewPos = uInvProj * vec4(p, 1.0, 1.0);
    vDir = mat3(uInvView) * (viewPos.xyz / viewPos.w);
    gl_Position = vec4(p, 1.0, 1.0);
}
