// Background: samples the full-resolution equirectangular HDRIs directly (sharper than
// the cube maps used for lighting), cross-fading the two skies of the current
// time-of-day transition. The yaw of each sky matches the one baked into its lighting
// cube maps, so the visible sun and the shadow-casting sun agree.
#include "common/frame.glsl"
#include "common/sampling.glsl"

layout(binding = 20) uniform sampler2D uEquirectA;
layout(binding = 21) uniform sampler2D uEquirectB;
in vec3 vDir;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTransmit;

void main() {
    vec3 d = normalize(vDir);
    vec3 c = textureLod(uEquirectA, directionToEquirect(rotateY(d, uSkyA.x, -uSkyA.y)), 0.0).rgb * uSkyA.w;
    if (uSkyMix.x > 0.001) {
        vec3 b = textureLod(uEquirectB, directionToEquirect(rotateY(d, uSkyB.x, -uSkyB.y)), 0.0).rgb * uSkyB.w;
        c = mix(c, b, uSkyMix.x);
    }
    c *= uSkyTint.rgb * uSkyMix.y;
    if (uFeatures2.z > 0.0 && d.y < 0.08)   // haze towards the horizon
        c = mix(c, uFogColor.rgb, smoothstep(0.08, -0.1, d.y) * 0.8);
    outColor = vec4(c, 1.0);
    outTransmit = vec4(0.0);
}
