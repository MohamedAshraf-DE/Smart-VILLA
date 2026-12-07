// Background: samples the full-resolution equirectangular HDRI directly (sharper than
// the cube map used for lighting). The yaw rotation matches the one baked into the
// lighting cube maps, so the visible sun and the shadow-casting sun agree.
#include "common/frame.glsl"
#include "common/sampling.glsl"

layout(binding = 0) uniform sampler2D uEquirect;
in vec3 vDir;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 d = normalize(vDir);
    vec3 hdriDir = rotateY(d, uSkyRot.x, -uSkyRot.y);   // world -> HDRI space (inverse yaw)
    vec3 c = textureLod(uEquirect, directionToEquirect(hdriDir), 0.0).rgb * uSkyRot.z * uSkyTint.rgb;
    if (uFeatures2.z > 0.0 && d.y < 0.05)               // blend the HDRI ground into the fog colour
        c = mix(c, uFogColor.rgb, smoothstep(0.05, -0.15, d.y) * 0.85);
    outColor = vec4(c, 1.0);
}
