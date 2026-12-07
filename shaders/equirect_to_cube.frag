// Converts the equirectangular HDRI into an environment cube map used for lighting.
// The sun is removed here (pixels above uClampLuminance are scaled down to it)
// because the sun is rendered separately as a shadow-casting directional light;
// leaving it in the HDRI would light everything twice and ignore shadows.
#define PI 3.14159265359
#include "common/sampling.glsl"

layout(binding = 0) uniform sampler2D uEquirect;
uniform vec2  uYaw;              // cos, sin
uniform float uClampLuminance;
in vec3 vLocal;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 d = rotateY(normalize(vLocal), uYaw.x, -uYaw.y);
    vec3 c = texture(uEquirect, directionToEquirect(d)).rgb;
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    if (lum > uClampLuminance) c *= uClampLuminance / lum;
    outColor = vec4(c, 1.0);
}
