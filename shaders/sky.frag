// Background: samples the full-resolution equirectangular HDRIs directly (sharper than
// the cube maps used for lighting), cross-fading the two skies of the current
// time-of-day transition. The yaw of each sky matches the one baked into its lighting
// cube maps, so the visible sun and the shadow-casting sun agree.
//
// Refinement pass: a distant cloud deck over the (cloud-free) HDRI skies. One layer at
// 1.8 km, domain-warped FBM coverage, a two-tap march towards the sun for self-shadowing,
// lit by the HDRI itself (the sky ~12 deg from the sun for the sunlit side, the zenith for
// the shaded base), so its colour and brightness follow the time of day without new
// parameters. Background only: probe captures and the lighting cube maps stay cloud-free,
// so the approved lighting is unchanged. Cost: ~20 noise taps on sky pixels only.
#include "common/frame.glsl"
#include "common/sampling.glsl"

layout(binding = 20) uniform sampler2D uEquirectA;
layout(binding = 21) uniform sampler2D uEquirectB;
in vec3 vDir;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTransmit;

vec3 skyRadiance(vec3 d) {
    vec3 c = textureLod(uEquirectA, directionToEquirect(rotateY(d, uSkyA.x, -uSkyA.y)), 0.0).rgb * uSkyA.w;
    if (uSkyMix.x > 0.001) {
        vec3 b = textureLod(uEquirectB, directionToEquirect(rotateY(d, uSkyB.x, -uSkyB.y)), 0.0).rgb * uSkyB.w;
        c = mix(c, b, uSkyMix.x);
    }
    return c * uSkyTint.rgb * uSkyMix.y;
}

// ---- cloud noise: value noise with a quintic fade, octaves rotated against grid artefacts
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = hash12(i), b = hash12(i + vec2(1, 0)), c = hash12(i + vec2(0, 1)), d = hash12(i + vec2(1, 1));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}
const mat2 kOct = mat2(1.6, 1.2, -1.2, 1.6);   // x2 scale, 37 deg rotation
float fbm(vec2 p, int octaves) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 6; ++i) {
        if (i >= octaves) break;
        s += a * vnoise(p);
        p = kOct * p;
        a *= 0.5;
    }
    return s;
}
// coverage 0..1 at a point of the deck (uv in units of ~2.5 km)
float cloudDensity(vec2 uv, int octaves) {
    vec2 warp = vec2(fbm(uv * 0.6 + vec2(3.1, 7.7), 3), fbm(uv * 0.6 + vec2(8.3, 1.9), 3));
    float n = fbm(uv * 1.6 + 0.45 * warp, octaves);            // ~1.5 km cells: fair-weather cumulus
    float regional = vnoise(uv * 0.15 + 11.0);                 // clear and cloudier regions
    float cover = mix(0.66, 0.55, regional);                    // threshold: higher = less cloud
    float x = smoothstep(cover, cover + 0.10, n);
    return x * (0.75 + 0.25 * smoothstep(cover + 0.1, cover + 0.3, n));   // denser cores
}

void main() {
    vec3 d = normalize(vDir);
    vec3 c = skyRadiance(d);

    if (uFeatures2.w < 0.5 && d.y > 0.015) {   // the cloud deck (never in probe captures)
        const float H = 1800.0;
        float t = H / d.y;                               // distance to the deck along the ray
        vec2 uv = (uCamPos.xz + d.xz * t) / 2500.0 + uCamPos.w * vec2(0.0016, 0.0006);   // ~4 m/s drift
        int oct = t < 9000.0 ? 6 : t < 20000.0 ? 5 : 4;  // fewer octaves far away (no shimmer)
        float dens = cloudDensity(uv, oct);
        if (dens > 0.002) {
            vec3 s = normalize(uSunDir.xyz);
            // self-shadowing: two taps towards the sun through the deck
            vec2 toSun = s.xz / max(length(s.xz), 1e-3) * (0.06 + 0.12 * (1.0 - clamp(s.y, 0.0, 1.0)));
            float occ = 0.5 * (cloudDensity(uv + toSun * 0.5, 4) + cloudDensity(uv + toSun, 4));
            float lit = exp(-1.2 * occ);
            // lighting from the sky itself
            vec3 zen = skyRadiance(vec3(0.0, 1.0, 0.0));
            vec3 nearSun = skyRadiance(normalize(s + vec3(0.0, 0.21, 0.0)));   // ~12 deg above the sun
            float zl = max(dot(zen, vec3(0.2126, 0.7152, 0.0722)), 1e-6);
            float nl = dot(nearSun, vec3(0.2126, 0.7152, 0.0722));
            nearSun *= min(1.0, 3.0 * zl / max(nl, 1e-6));                      // tame the solar aureole
            float sunUp = smoothstep(-0.08, 0.04, s.y);
            float day = smoothstep(0.05, 0.35, s.y);                            // high sun: white light; low sun: its colour
            float nsl = dot(nearSun, vec3(0.2126, 0.7152, 0.0722));
            vec3 sunLight = mix(nearSun, vec3(nsl), 0.6 * day);
            float fwd = pow(max(dot(d, s), 0.0), 6.0);                          // silver lining towards the sun
            vec3 skyAvg = 0.5 * (zen + c);
            vec3 ambient = mix(vec3(dot(skyAvg, vec3(0.2126, 0.7152, 0.0722))), skyAvg, 0.35);   // grey-blue cloud base
            vec3 col = ambient * (1.15 - 0.3 * dens) + sunLight * sunUp * (1.5 * lit + 1.6 * fwd * (1.0 - 0.7 * dens));
            // aerial perspective: distant cloud fades into the horizon sky; thin at grazing angles
            float fade = smoothstep(0.015, 0.12, d.y) * exp(-t / 60000.0);
            c = mix(c, col, dens * fade * mix(0.6, 0.95, sunUp));   // thinner at night: stars between and through
        }
    }

    if (uFeatures2.z > 0.0 && d.y < 0.08)   // haze towards the horizon
        c = mix(c, uFogColor.rgb, smoothstep(0.08, -0.1, d.y) * 0.8);
    outColor = vec4(c, 1.0);
    outTransmit = vec4(0.0);
}
