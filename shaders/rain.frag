// Phase 7: one rain streak. A drop is a tiny lens: it shows a squeezed image of the sky
// around it, so it is lit like a bright, slightly blue grey of the sky radiance (the fog
// colour is the average sky), plus a glint of the sun; thin and mostly transparent.
#include "common/frame.glsl"
in vec2 vQuad;
in float vAlpha;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outOpacity;

void main() {
    float across = 1.0 - abs(vQuad.x * 2.0 - 1.0);
    float along = smoothstep(0.0, 0.35, vQuad.y) * smoothstep(1.0, 0.65, vQuad.y);
    float a = vAlpha * across * along * 0.7 * uWeather.x;
    if (a < 0.002) discard;
    vec3 col = uFogColor.rgb * vec3(0.95, 0.98, 1.05) * 1.7 + uSunColor.rgb * 0.02;
    // Mark transient pixels even with partial MSAA coverage. Negative alpha
    // distinguishes drops from leaves, glass and sky after resolve.
    outColor = vec4(col, -256.0 * a);
    outOpacity = vec4(a);
}
