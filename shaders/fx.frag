// Phase 8.4: effect sprites. Dual-source blending (as the transparent pass): output 0 is the
// light added, output 1 the fraction of the background kept. Moving sprites (smoke, sparks,
// flames) mark their pixels transient (negative alpha) so the TAA does not smear them;
// skid marks lie still on the road and keep the history.
#include "common/frame.glsl"

in vec2 vQuad;
in vec4 vColor;
flat in int vKind;
flat in float vSeed;
flat in vec3 vFace;
in float vAbove;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outOpacity;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}

void main() {
    float r2 = dot(vQuad, vQuad);
    if (vKind == 0) {
        // smoke puff: a soft disc with a billowing edge, lit by the sky (fog colour = the
        // average sky radiance) and a little sun, a touch darker on the side away from it
        float n = noise(vQuad * 2.3 + vSeed * 13.0) * 0.6 + noise(vQuad * 5.1 - vSeed * 7.0) * 0.4;
        float a = smoothstep(1.0, 0.1, r2 + (n - 0.5) * 0.7) * vColor.a;
        if (a < 0.003) discard;
        float shade = 0.82 + 0.18 * (0.5 - 0.5 * vQuad.y);
        vec3 col = vColor.rgb * (uFogColor.rgb * 1.55 + uSunColor.rgb * 0.022 * max(uSunDir.y, 0.15)) * shade;
        outColor = vec4(col * a, -256.0 * a);
        outOpacity = vec4(vec3(1.0 - a), 0.0);
    } else if (vKind == 1 && vSeed >= 20.0) {
        // Phase 9.1: lamp light scattered by the fog, relative to the fog's own brightness so it
        // reads by day and by night. No transient mark: it moves with the car and may keep history.
        float lum = dot(uFogColor.rgb, vec3(0.2126, 0.7152, 0.0722)) + 0.012 * uSkyMix.w, a;
        if (vSeed >= 30.0) {          // a halo: a small core in a wide soft glow
            float r = sqrt(r2);
            a = r >= 1.0 ? 0.0 : ((vSeed < 30.5 ? 0.9 * exp(-r2 * 60.0) : 0.0) + 0.34 * exp(vSeed < 30.5 ? -r * 4.6 : -r2 * 4.0)) * (1.0 - r) * (1.0 - r);
        } else {                      // a beam: narrow at the lamp (-x), spreading and dying away
            float u = clamp(vQuad.x * 0.5 + 0.5, 0.0, 1.0), w = mix(0.11, 0.95, u);
            float y = vQuad.y / w;
            a = exp(-y * y * 2.2) * smoothstep(1.0, 0.9, abs(vQuad.y)) * smoothstep(0.0, 0.03, u) * smoothstep(0.0, 0.2, u) * pow(1.0 - u, 1.5) * 0.24 / (w + 0.30);
            a *= 0.8 + 0.4 * noise(vec2(u * 5.0 - uCamPos.w * 0.7, vQuad.y * 2.0 + uCamPos.w * 0.15));
        }
        a *= smoothstep(0.0, 2.2, vAbove);   // no edge where the glow meets the road
        if (a < 0.0015) discard;
        outColor = vec4(vColor.rgb * lum * a, 0.0);
        outOpacity = vec4(1.0);
    } else if (vKind == 1) {
        float shape;
        vec3 tint = vec3(1.0);
        if (vSeed >= 10.0) {
            // nitro cone: x = -1 at the pipe, +1 at the tip; wide and white-hot at the pipe,
            // narrowing to a blue, flickering tip with a couple of shock diamonds
            float u = clamp(vQuad.x * 0.5 + 0.5, 0.0, 1.0);   // (pow of a value just below 0 is NaN)
            float flick = noise(vec2(u * 6.0 - uCamPos.w * 40.0, vSeed * 31.0));
            float w = mix(0.95, 0.12, pow(u, 0.8)) * (0.85 + 0.3 * flick);
            float across = smoothstep(w, w * 0.25, abs(vQuad.y));
            float diamonds = 0.8 + 0.35 * pow(0.5 + 0.5 * cos(u * 18.0 - 1.0), 3.0);
            shape = across * pow(1.0 - u, 0.6) * smoothstep(0.0, 0.06, u + 0.02) * diamonds;
            tint = mix(vec3(1.6, 1.4, 1.2), vec3(0.6, 0.8, 1.2), smoothstep(0.0, 0.45, u));
        } else if (vSeed < 0.0) {
            // spark streak: bright core across, fading towards the tail (-x)
            shape = pow(clamp(1.0 - abs(vQuad.y), 0.0, 1.0), 2.0) * smoothstep(-1.0, 0.6, vQuad.x) * smoothstep(1.0, 0.8, vQuad.x);
        } else {
            // flame: a hot core with a flickering, licking edge
            float n = noise(vQuad * 3.0 + vec2(vSeed * 17.0, uCamPos.w * 9.0));
            shape = pow(clamp(1.0 - r2 - (n - 0.5) * 0.5, 0.0, 1.0), 1.6);
        }
        float a = shape * vColor.a;
        if (a < 0.002) discard;
        outColor = vec4(vColor.rgb * tint * uSkyMix.w * a, -256.0 * min(a, 1.0));
        outOpacity = vec4(1.0, 1.0, 1.0, 0.0);
    } else if (vKind == 3) {
        // a maple leaf seen from a few metres: five lobes around the stalk's end
        float an = atan(vQuad.y, vQuad.x + 0.25), r = length(vQuad + vec2(0.25, 0.0));
        float lobes = 0.42 + 0.48 * pow(abs(cos(an * 2.5)), 0.8) * (0.72 + 0.28 * cos(an));
        float a = smoothstep(lobes, lobes - 0.10, r) * vColor.a;
        a = max(a, vColor.a * step(abs(vQuad.y), 0.035) * step(vQuad.x, -0.2));
        if (a < 0.02) discard;
        float sun = dot(vFace, uSunDir.xyz), through = 0.45 * max(-sun * sign(dot(vFace, uCamPos.xyz)), 0.0);
        vec3 col = vColor.rgb * (uFogColor.rgb * 1.5 + uSunColor.rgb * 0.318 * (abs(sun) * 0.6 + through * 0.4) * uSunDir.w);
        outColor = vec4(col * a, -256.0 * a);
        outOpacity = vec4(vec3(1.0 - a), 0.0);
    } else {
        // skid mark: rubber laid on the road, soft at the edges, a faint tread pattern
        float across = smoothstep(1.0, 0.55, abs(vQuad.y));
        float tread = 0.75 + 0.25 * noise(vec2(vQuad.y * 6.0, vSeed * 40.0 + vQuad.x * 2.0));
        float a = vColor.a * across * tread;
        if (a < 0.003) discard;
        outColor = vec4(0.0);
        outOpacity = vec4(vec3(1.0 - a), 1.0);
    }
}
