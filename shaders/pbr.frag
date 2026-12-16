// Forward PBR shading (Cook-Torrance GGX, see common/brdf.glsl):
//   direct  : sun (2 PCSS cascades + contact shadows) + clustered local lights
//             (cached spot shadow maps, optional contact shadows)
//   indirect: sky IBL (two time-of-day skies cross-faded) blended with per-room light
//             probes; screen-space reflections replace the probe reflection where the
//             reflected ray hits something visible on screen
//   special : glass (thin, tinted transmission), water (waves, refraction, absorption,
//             Fresnel reflection), pool caustics, fabric sheen, clear-coat car paint,
//             foliage translucency, procedural fireplace flame
#include "common/lodfade.glsl"
#include "common/frame.glsl"
#include "common/brdf.glsl"
#include "common/material.glsl"
#include "common/lighting.glsl"
#include "common/grass.glsl"
#include "common/weather.glsl"
#include "common/ground.glsl"
uniform vec4 uFade;   // z: ground-normal bend of lawn grass (see pbr.vert)
// Phase 8: texture sets of the mountain road and the forest floor (Scene::globalTextures)
layout(binding = 25) uniform sampler2D uRoadHeight;    // asphalt scan displacement: water fills the low pores first
layout(binding = 30) uniform sampler2D uRoadAlbedo;    // asphalt scan (shows through worn paint)
layout(binding = 23) uniform sampler2D uRoadMacro;     // Phase 8.3: 30 m aerial asphalt scan (cracks, sealant, stains)

float cellEdge(vec2 p);

uniform vec2 uForestTree;
in vec3 vCrown;
in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
    vec3 restPos;   // position before the wind: shadow lookups (the cached shadow map does not sway)
} fs;
flat in float vLodFade;

// Dual-source blending (transparent pass, glBlendFunc(ONE, SRC1_COLOR)):
//   final = outColor + background * outTransmit
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outTransmit;

// ---------------------------------------------------------------------------------
// Local light (point or spot): windowed inverse-square falloff (Karis 2013).
// ---------------------------------------------------------------------------------
vec3 shadeLocal(uint i, vec3 P, vec3 N, vec3 Ng, vec3 V, vec3 albedo, float metallic, float a, vec3 F0,
                float specOn, SurfaceExtra ex, float viewDist, bool foliage) {
    LocalLight l = uLights[i];
    vec3 Lv = l.posRange.xyz - P;
    float d2 = dot(Lv, Lv);
    float range = l.posRange.w;
    if (d2 > range * range) return vec3(0.0);
    float dist = sqrt(d2);
    vec3 L = Lv / dist;
    float win = clamp(1.0 - (d2 * d2) / (range * range * range * range), 0.0, 1.0);
    float atten = win * win / max(d2, 0.01);
    if (l.dirCosOuter.w > -1.5)
        atten *= smoothstep(l.dirCosOuter.w, l.params.x, dot(-L, l.dirCosOuter.xyz));
    if (l.params.w > 0.0) {
        // Phase 8: low-beam headlamp. Elevation of the ray relative to the beam axis (deg):
        // below the axis the intensity drops ~2.3x per degree (the road far ahead, lit at a
        // grazing angle, gets the hot spot; the ground just in front only a 0.5 % floor), above it
        // a sharp cut-off (no glare into the trees and the sky)
        float e = degrees(asin(clamp(-L.y, -1.0, 1.0)) - asin(clamp(l.dirCosOuter.y, -1.0, 1.0)));
        atten *= e < 0.0 ? max(exp(e * 0.85 * l.params.w), 0.005) : exp(-e * 2.5 * l.params.w);
    }
    if (atten <= 0.0) return vec3(0.0);
    float vis = 1.0;
    if (l.params.y > -0.5) vis = spotShadow(int(l.params.y + 0.5), P, Ng, L, dist);
    if (vis > 0.0 && l.params.z > 0.5 && viewDist < 10.0) vis *= contactShadow(P, Ng, L, min(0.3, dist * 0.5));
    if (vis <= 0.0) return vec3(0.0);
    // a physical emitter has a size: widen the lobe so tiny highlights do not alias
    float aL = clamp(a + l.color.w / (2.0 * dist), a, 1.0);
    vec3 rad = l.color.rgb * atten * vis;
    vec3 c = evaluateLightEx(N, V, L, rad, albedo, metallic, aL, F0, specOn, ex);
    if (foliage) c += albedo * rad * max(dot(-N, L), 0.0) * 0.35 / PI;
    return c;
}

// Pool caustics. The rippled surface focuses sunlight into a network of bright lines on
// the floor and walls; a classic real-time stand-in is the edge set of an animated
// Voronoi diagram (distance to the 2nd-nearest minus the nearest feature point, F2 - F1,
// is 0 on the cell borders). Two layers at different scales and speeds interfere like
// real caustics. 'blur' widens the lines: deeper surfaces and distant pixels get softer,
// lower-contrast caustics (light focuses at a finite depth; no sub-pixel aliasing).
vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}
float causticEdge(vec2 p, float t) {
    vec2 i = floor(p), f = fract(p);
    float d1 = 8.0, d2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 g = vec2(x, y);
            vec2 h = hash22(i + g);
            vec2 o = 0.5 + 0.4 * sin(t * (0.5 + 0.6 * h) + 6.2831 * h);
            float d = length(g + o - f);
            if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) d2 = d;
        }
    return d2 - d1;
}
// Static cell noise: distance to the nearest cell border (F2 - F1), for crack networks.
float cellEdge(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    float d1 = 8.0, d2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 g = vec2(x, y);
            vec2 o = 0.5 + 0.42 * sin(6.2831 * hash22(i + g));
            float d = length(g + o - f);
            if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) d2 = d;
        }
    return d2 - d1;
}

// Returns a light multiplier with mean ~1 (caustics redistribute light, they do not add it).
float caustics(vec2 p, float t, float blur) {
    float w = 0.07 + blur;
    float c = (1.0 - smoothstep(0.0, w, causticEdge(p * 3.4, t * 0.9))) +
              0.6 * (1.0 - smoothstep(0.0, w, causticEdge(p * 5.3 + 7.3, t * 1.25)));
    float contrast = 0.07 / w;              // blurred caustics lose contrast, not energy
    return 1.0 + (c - 0.32) * 1.6 * contrast;
}

// Pool water surface (GPU Gems 1, ch. 1: sum of directional waves with an analytic
// normal). A pool is sheltered water: no swell, only wind ruffle - capillary-gravity
// ripples of 0.12-0.9 m with millimetre amplitudes (slope k*A ~ 0.013 each). Phase speed
// from the capillary-gravity dispersion relation w^2 = g k + (sigma / rho) k^3.
// px = pixel footprint on the surface (m): waves shorter than ~2 pixels fade out, so the
// surface never aliases into sparkle at a distance (their slope variance goes into the
// glint roughness instead).
vec3 waterNormal(vec2 p, float t, float px, out float lostSlope) {
    const vec4 W[6] = vec4[](vec4(0.94, 0.34, 0.90, 0.0020), vec4(0.62, 0.78, 0.55, 0.0012),
                             vec4(0.99, -0.14, 0.37, 0.0008), vec4(0.31, 0.95, 0.26, 0.00055),
                             vec4(0.83, -0.56, 0.18, 0.00038), vec4(-0.20, 0.98, 0.12, 0.00025));
    vec2 g = vec2(0.0);
    lostSlope = 0.0;
    for (int i = 0; i < 6; ++i) {
        vec2 d = normalize(W[i].xy);
        float k = 6.2831853 / W[i].z;
        float w = sqrt(9.81 * k + 7.3e-5 * k * k * k);
        float keep = 1.0 - smoothstep(0.2 * W[i].z, 0.55 * W[i].z, px);
        float slope = k * W[i].w;
        g += d * slope * cos(dot(d, p) * k - w * t + float(i) * 1.7) * keep;
        lostSlope += slope * slope * 0.5 * (1.0 - keep);
    }
    // fine wind-driven cat's-paw ripples drifting across the pool
    float e = 0.02;
    vec2 q = p * 7.0 + vec2(t * 0.35, t * 0.22);
    float keepN = 1.0 - smoothstep(0.03, 0.09, px);
    float n0 = valueNoise(q), nx = valueNoise(q + vec2(e, 0)), nz = valueNoise(q + vec2(0, e));
    float gust = 0.6 + 0.4 * valueNoise(p * 0.35 + vec2(t * 0.05, 0.0));
    g += vec2(nx - n0, nz - n0) / e * 0.0016 * keepN * gust;
    lostSlope += 0.0002 * (1.0 - keepN);
    return normalize(vec3(-g.x, 1.0, -g.y));
}

// Open sea (Phase 5). Deep-water gravity waves: dispersion w^2 = g k, a spread of 8
// directional components from swell (60 m) to wind chop (1.6 m) travelling towards the
// shore (-z), plus drifting noise ripples. Waves shorter than ~2 pixels are filtered out
// and their slope variance widens the sun glint instead (no shimmering at the horizon).
vec3 seaNormal(vec2 p, float t, float px, out float lostSlope) {
    const vec4 W[8] = vec4[](vec4(0.18, -1.0, 61.0, 0.018), vec4(-0.45, -0.89, 37.0, 0.022), vec4(0.65, -0.76, 23.0, 0.028),
                             vec4(-0.15, -0.99, 14.5, 0.034), vec4(0.85, -0.53, 8.8, 0.040), vec4(-0.72, -0.69, 5.3, 0.045),
                             vec4(0.35, -0.94, 3.1, 0.050), vec4(-0.92, -0.38, 1.7, 0.050));
    vec2 g = vec2(0.0);
    lostSlope = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 d = normalize(W[i].xy);
        float k = 6.2831853 / W[i].z;
        float w = sqrt(9.81 * k);
        float keep = 1.0 - smoothstep(0.12 * W[i].z, 0.45 * W[i].z, px);
        float slope = W[i].w;   // k * amplitude
        g += d * slope * cos(dot(d, p) * k - w * t + float(i) * 2.3) * keep;
        lostSlope += slope * slope * 0.5 * (1.0 - keep);
    }
    float e = 0.05;
    vec2 q = p * 1.3 + vec2(t * 0.25, -t * 0.4);
    float keepN = 1.0 - smoothstep(0.08, 0.3, px);
    float n0 = valueNoise(q), nx = valueNoise(q + vec2(e, 0)), nz = valueNoise(q + vec2(0, e));
    g += vec2(nx - n0, nz - n0) / e * 0.05 * keepN;
    vec2 q2 = p * 0.11 + vec2(-t * 0.03, t * 0.02);   // broad wind patches: rougher and smoother areas
    g *= 0.7 + 0.6 * valueNoise(q2);
    lostSlope += 0.0012 * (1.0 - keepN);
    return normalize(vec3(-g.x, 1.0, -g.y));
}

// Phase 10: the mist standing on the bay (uFog3): density falls off with height over the water,
// integrated along the view ray.
float bayMist(vec3 P, float viewDist) {
    if (uFog3.x <= 0.0) return 0.0;
    float H = uFog3.z, dy = P.y - uCamPos.y;
    float atEye = exp(clamp(-(uCamPos.y - uFog3.y) / H, -20.0, 0.5));
    float k = abs(dy) > 0.05 ? (1.0 - exp(clamp(-dy / H, -20.0, 20.0))) / (dy / H) : 1.0;
    return uFog3.x * viewDist * atEye * k * smoothstep(5.0, 60.0, viewDist);
}

// Phase 10: rain beads on waxed paint and glass, in the car's own frame so they ride with it. One bead
// per cell of a grid on the face the surface looks to; returns the slope of the water (car frame) and
// in 'cover' how much of the pixel is bead. Beads smaller than a pixel fade into a duller coat.
vec3 carBeads(vec3 l, vec3 n, float px, out float cover, out float lost) {
    vec3 an = abs(n);
    int ax = an.y > max(an.x, an.z) ? 1 : an.x > an.z ? 0 : 2;
    vec2 p = ax == 1 ? l.xz : ax == 0 ? l.zy : l.xy;
    vec2 slope = vec2(0.0);
    cover = 0.0;
    lost = 0.0;
    for (int k = 0; k < 3; ++k) {
        float cell = k == 0 ? 0.034 : k == 1 ? 0.017 : 0.009;
        float keep = 1.0 - smoothstep(0.22, 0.55, px / cell);
        lost += (1.0 - keep) / 3.0;
        if (keep <= 0.0 || cover > 0.5) continue;
        vec2 q = p / cell + float(k) * 7.31, id = floor(q), f = fract(q) - 0.5;
        vec2 h = hash22(id + float(k) * 13.0), h2 = hash22(id + 41.7);
        if (h2.x > 0.62) continue;
        vec2 d = f - (h - 0.5) * 0.42;
        if (ax != 1) d.y *= 0.72;               // on upright panels they hang, a little longer than wide
        float r = mix(0.12, 0.30, h2.y);
        d /= r;
        float e = dot(d, d);
        if (e < 1.0) { slope = d * keep * (0.55 + 0.45 * e); cover = keep; }
    }
    return ax == 1 ? vec3(slope.x, 0.0, slope.y) : ax == 0 ? vec3(0.0, slope.y, slope.x) : vec3(slope, 0.0);
}

void main() {
    if (lodDiscard(vLodFade)) discard;
    vec2 uv = materialUV(fs.uv);
    vec4 albedoSample = texture(uAlbedoMap, uv);
    vec4 base = albedoSample * uBaseColor;
    outTransmit = vec4(0.0);

    // alpha test (leaves). With MSAA, alpha-to-coverage instead: the alpha becomes the
    // fraction of covered samples, sharpened to one pixel of transition (smooth, no
    // shimmering edges when the leaves move).
    if (uModes.x == 1) {
        if (uModes.z == 1) {
            base.a = clamp((base.a - uAlphaCutoff) / max(fwidth(base.a), 1e-4) + 0.5, 0.0, 1.0);
            if (base.a <= 0.0) discard;
        } else if (base.a < uAlphaCutoff) discard;
    }

    // ---- procedural flame (fireplace) ------------------------------------------
    if (uChannels.w == SHADING_FLAME) {
        float t = uCamPos.w;
        vec2 p = fs.uv;   // u along the burner (0..1), v height (0..1)
        float n = valueNoise(vec2(p.x * 9.0, p.y * 3.0 - t * 2.4)) * 0.6 + valueNoise(vec2(p.x * 23.0, p.y * 6.0 - t * 4.1)) * 0.4;
        float height = 0.35 + 0.65 * n;
        float shape = smoothstep(height, height * 0.35, p.y) * smoothstep(0.0, 0.06, p.x) * smoothstep(1.0, 0.94, p.x);
        vec3 col = mix(vec3(1.0, 0.25, 0.04), vec3(1.0, 0.75, 0.35), smoothstep(0.5, 0.0, p.y)) * shape;
        col += vec3(0.25, 0.35, 1.0) * smoothstep(0.08, 0.0, p.y) * 0.6 * smoothstep(0.0, 0.1, p.x) * smoothstep(1.0, 0.9, p.x);
        outColor = vec4(col * uEmissive, 0.0);
        outTransmit = vec4(1.0);   // purely additive
        return;
    }

    vec3 P = fs.worldPos;
    vec3 V = normalize(uCamPos.xyz - P);
    float viewDist = length(uCamPos.xyz - P);
    bool capture = uFeatures2.w > 0.5;
    float specOn = uFeatures2.y;

    // ---- water surface ------------------------------------------------------------
    if (uChannels.w == SHADING_WATER || uChannels.w == SHADING_SEA) {
        bool sea = uChannels.w == SHADING_SEA;
        float lostSlope;
        vec3 N = sea ? seaNormal(P.xz, uCamPos.w, length(fwidth(P.xz)), lostSlope)
                     : waterNormal(P.xz, uCamPos.w, length(fwidth(P.xz)), lostSlope);
        if (uWeather.x > 0.001) {   // Phase 7: rain rings on the pool and the sea
            vec2 rg = rainRipples(P.xz, uCamPos.w, length(fwidth(P.xz))) * uWeather.x * rainExposure(P);
            N = normalize(N + vec3(-rg.x, 0.0, -rg.y) * 0.22);
        }
        if (dot(N, V) < 0.05) N = normalize(N + V * (0.05 - dot(N, V)));
        float NdotV = max(dot(N, V), 1e-3);
        float Fw = F_Schlick(NdotV, vec3(0.02)).r;   // water IOR 1.33 -> F0 = 0.02
        vec3 R = reflect(-V, N);
        if (sea) R.y = abs(R.y);   // grazing rays reflect the sky, never the ground below the horizon
        vec3 irr, pre;
        float reflRough = sea ? clamp(sqrt(lostSlope) * 0.8, 0.02, 0.35) : 0.02;
        sampleIndirect(P, R, R, reflRough, irr, pre);
        vec4 ssr = (!sea || viewDist < 160.0) ? traceSSR(P, R, reflRough) : vec4(0.0);
        vec3 refl = mix(pre, ssr.rgb, ssr.a);
        vec3 upIrr, dummy;
        sampleIndirect(P, vec3(0.0, 1.0, 0.0), vec3(0.0, 1.0, 0.0), 1.0, upIrr, dummy);
        vec3 sunSpec = vec3(0.0);
        if (uSunDir.w > 0.5) {
            vec3 L = uSunDir.xyz;
            vec3 H = normalize(V + L);
            float NdotL = max(dot(N, L), 0.0);
            float aw = sqrt((sea ? 0.03 * 0.03 : 0.012 * 0.012) + 2.0 * lostSlope);   // filtered ripples widen the glint
            sunSpec = D_GGX(max(dot(N, H), 0.0), aw) * V_SmithGGXCorrelated(NdotV, NdotL, aw) * Fw * uSunColor.rgb * NdotL *
                      sunShadow(P, vec3(0, 1, 0));
            upIrr += uSunColor.rgb * max(L.y, 0.0) / PI * 0.5;
        }
        // refraction: look up the opaque image behind the surface, displaced by the waves,
        // and attenuate it with the path length through the water (Beer-Lambert)
        vec3 refr;
        if (!capture) {
            vec2 suv = gl_FragCoord.xy * uScreen.zw;
            float surfDepth = linearizeDepth(gl_FragCoord.z);
            vec2 ruv = clamp(suv + N.xz * (sea ? 0.04 : 0.11) / max(surfDepth * 0.25, 1.0), vec2(0.001), vec2(0.999));
            float behind = linearizeDepth(textureLod(uSceneDepth, ruv, 0.0).r);
            if (behind < surfDepth) { ruv = suv; behind = linearizeDepth(textureLod(uSceneDepth, ruv, 0.0).r); }
            float thickness = clamp((behind - surfDepth) * mix(0.45, 1.0, NdotV), 0.0, 30.0);
            vec3 T = exp(-uWaterAbsorb.rgb * thickness);
            refr = textureLod(uSceneColor, ruv, 0.0).rgb * T + (uWaterScatter.rgb * upIrr + uWaterGlow.rgb) * (1.0 - T);
            if (sea) {   // surf: broken white water where the sea runs onto the beach
                float wash = 1.0 - smoothstep(0.0, 1.4, thickness);
                float n = valueNoise(P.xz * 0.6 + vec2(0.0, uCamPos.w * 0.35)) * 0.6 + valueNoise(P.xz * 2.1 - uCamPos.w * 0.2) * 0.4;
                float foam = wash * smoothstep(0.35, 0.75, n + wash * 0.4) * (0.6 + 0.4 * sin(uCamPos.w * 0.9 + P.x * 0.05));
                refr = mix(refr, upIrr * 0.75, clamp(foam, 0.0, 1.0));
            }
        } else {
            refr = uWaterScatter.rgb * upIrr + uWaterGlow.rgb;
        }
        vec3 col = refr * (1.0 - Fw) + refl * Fw * specOn + sunSpec * specOn;
        if (uFeatures2.z > 0.0) col = mix(col, uFogColor.rgb, 1.0 - exp(-uFeatures2.z * max(viewDist - uFogColor.w, 0.0) - bayMist(P, viewDist)));
        outColor = vec4(col, 1.0);
        outTransmit = vec4(0.0);   // opaque: the background is already in 'refr'
        return;
    }

    vec3 albedo = base.rgb;
    if (uUV2.y > 0.0) {   // macro variation hides texture tiling on large surfaces
        float m = valueNoise(fs.worldPos.xz * 0.45) * 0.65 + valueNoise(fs.worldPos.xz * 1.7 + 7.0) * 0.35;
        albedo *= mix(1.0, 0.82 + 0.36 * m, uUV2.y);
    }
    float metallic  = uPBR.x * pickChannel(texture(uMetallicMap, uv), uChannels.y);
    float roughness = uPBR.y * pickChannel(texture(uRoughnessMap, uv), uChannels.x);
    float matAO     = mix(1.0, pickChannel(texture(uOcclusionMap, uv), uChannels.z), uPBR.w);
    if (uForestTree.x > 0.0) {
        // Occlusion within a crown survives the switch to two crossed cards.
        // Keep the tint tied to the root, even as the branches move.
        float top = smoothstep(0.18, 0.96, vCrown.x);
        float card = uForestTree.y;
        // Phase 8.3: tree-to-tree variation between a deeper blue-green and a yellower
        // green (it used to drift to a grey-blue, which the haze turned white).
        vec3 variation = mix(vec3(0.84, 0.95, 0.86), vec3(1.10, 1.04, 0.84), vCrown.y);
        albedo *= variation * mix(0.84 - 0.20 * card, 1.04, top);
        matAO *= mix(0.69 - 0.20 * card, 1.0, top) * vCrown.z;   // Phase 9: baked occlusion inside the crown
        roughness = max(roughness, card > 0.5 ? 0.82 : 0.68);   // a card stands for a whole crown: no glossy sheet
    }
    if (uFade.w == 1.0) {   // lawn blade (Phase 6): colour from the lawn albedo, varied per blade
        float v = clamp(fs.uv.y, 0.0, 1.0);   // MSAA samples outside the blade extrapolate v below 0 (pow -> NaN)
        float rb = floor(fs.uv.x * 0.5) / 16.0;
        vec3 col = uBaseColor.rgb * mix(0.55, 1.1, v);                          // deep in the sward -> lit tips
        col = mix(col, col * vec3(1.12, 1.05, 0.8), smoothstep(0.7, 1.0, v) * 0.3);    // slightly drier tips
        col *= 0.86 + 0.28 * rb;
        col.r *= 0.92 + 0.16 * fract(rb * 7.13);
        albedo = col * (1.0 + 0.09 * mowShade(fs.worldPos, uCamPos.xyz));
        matAO = mix(0.45, 1.0, pow(v, 0.6));                                    // self-occlusion of the turf
        roughness = 0.7;   // no grazing sheen on the blade edges
    }

    // ---- landscape (Phase 5): the lawn texture away from the garden turns into dry
    // Mediterranean meadow, rock on steep ground and sand / wet sand at the shoreline.
    // Weights come from the slope of the geometric normal and the height above the sea.
    float rockW = 0.0;
    float forestW = 0.0, openW = 0.0, forestN = 0.0, sandW = 0.0;
    vec3 groundN = vec3(0.0, 1.0, 0.0);
    if (uChannels.w == SHADING_TERRAIN) {
        vec3 Pw = fs.worldPos;
        float slope = 1.0 - normalize(fs.normal).y;
        float n1 = valueNoise(Pw.xz * 0.045), n2 = valueNoise(Pw.xz * 0.7 + 3.1), n3 = valueNoise(Pw.xz * 0.013 + 9.0);
        float away = smoothstep(42.0, 90.0, length(Pw.xz));
        float dry = away * (0.25 + 0.45 * n1);
        albedo = mix(albedo, albedo * vec3(1.12, 1.02, 0.72) * 0.92, dry);                  // sun-dried meadow
        float macchia = away * smoothstep(0.45, 0.7, n3) * 0.75;                             // dark evergreen scrub
        albedo = mix(albedo, vec3(0.075, 0.10, 0.045) * (0.8 + 0.4 * n2), macchia);
        albedo *= mix(1.0, 0.82 + 0.36 * n3, smoothstep(60.0, 200.0, length(Pw.xz)));
        vec3 rock = mix(vec3(0.33, 0.30, 0.26), vec3(0.55, 0.52, 0.47), n2) * (0.75 + 0.35 * n1);
        rockW = smoothstep(0.22, 0.4, slope + (n1 - 0.5) * 0.18);
        float hs = Pw.y - uWater.x;
        vec3 sand = vec3(0.64, 0.57, 0.44) * (0.88 + 0.24 * n2);
        sandW = 1.0 - smoothstep(1.0, 3.0, hs + (n1 - 0.5) * 1.4);
        float wet = 1.0 - smoothstep(-0.2, 0.6, hs);
        albedo = mix(albedo, rock, rockW);
        albedo = mix(albedo, sand * mix(1.0, 0.55, wet), sandW * (1.0 - rockW * 0.7));
        roughness = mix(roughness, 0.8, rockW);
        roughness = mix(roughness, mix(0.95, 0.3, wet), sandW);
        if (uFade.w == 2.0)   // mowing stripes on the lawn, as the blades show them (Phase 6)
            albedo *= 1.0 + 0.09 * grassMapAt(Pw.xz).r * mowShade(Pw, uCamPos.xyz);
        // Phase 8: north of the estate the meadow gives way to the mountain forest - leaf and
        // needle litter under the trees, bare soil and stones on the cut slopes, moss in the damp
        // hollows - and, seen from afar, the canopy itself (trees are planted near the road only)
        forestW = smoothstep(58.0, 105.0, -Pw.z) * (1.0 - smoothstep(1500.0, 2100.0, abs(Pw.x)));
        {   // the scenic valley below the ridge road is open grassland (world/scripts/design_world.py)
            float va = (Pw.x - 205.0) * -0.136 + (Pw.z + 497.0) * 0.991;
            float vb = -(Pw.x - 205.0) * 0.991 + (Pw.z + 497.0) * -0.136;
            float valley = smoothstep(10.0, 35.0, va) * (1.0 - smoothstep(270.0, 340.0, va)) *
                           exp(-pow(vb / (34.0 + 0.3 * max(va, 0.0)), 2.0)) * (0.75 + 0.5 * n1);
            float zone = forestW;
            forestW *= 1.0 - smoothstep(0.3, 0.6, valley);
            // Phase 9: the open valley is covered by the same scans, with grass and moss in the lead
            openW = zone - forestW;
            forestW = zone;
        }
        if (forestW > 0.0 && textureSize(uGroundAH, 0).x > 1) {
            Ground gr = mountainGround(Pw, normalize(fs.normal), viewDist, openW);
            vec3 g = gr.albedo;
            float bare = smoothstep(0.42, 0.7, slope + (n1 - 0.5) * 0.25);
            // the canopy from afar: dark cedar green with drifts of autumn maple and larch
            float canopy = smoothstep(200.0, 520.0, viewDist) * (1.0 - bare * 0.35) * (1.0 - openW);
            float aut = smoothstep(0.5, 0.75, valueNoise(Pw.xz * 0.006 + 4.0) * 0.6 + valueNoise(Pw.xz * 0.03) * 0.4);
            vec3 crown = mix(vec3(0.024, 0.040, 0.022), vec3(0.085, 0.050, 0.020), aut * 0.45);
            crown = mix(crown, vec3(0.095, 0.085, 0.028), smoothstep(0.62, 0.8, valueNoise(Pw.xz * 0.011 + 9.0)) * 0.4);
            // tree tops ~5 m apart: lit crowns and dark gaps, fading into an even tone far away
            float tops = valueNoise(Pw.xz * 0.23) * 0.6 + valueNoise(Pw.xz * 0.61 + 3.0) * 0.4;
            crown *= mix(1.0, 0.35 + 1.3 * smoothstep(0.25, 0.75, tops), 1.0 - smoothstep(500.0, 1600.0, viewDist) * 0.6);
            crown *= 0.75 + 0.5 * valueNoise(Pw.xz * 0.02);
            g = mix(g, crown, canopy);
            albedo = mix(albedo, g, forestW);
            roughness = mix(roughness, gr.rough, forestW);
            matAO *= mix(1.0, gr.occlusion, forestW * (1.0 - canopy));
            groundN = gr.normal;
            vec2 bd = Pw.xz - vec2(-420.0, -1449.0), bq = vec2(dot(bd, vec2(-0.9532, -0.3023)), dot(bd, vec2(0.3023, -0.9532)));   // along and to the right of the bridge
            float bayIn = uFog3.y > 100.0 && bq.y > -195.0 && abs(bq.x) < 235.0 + 0.22 * max(bq.y, 0.0) ? 1.0 : 0.0;
            if (bayIn > 0.5) {   // Phase 10: the bay's shore: pebbles and grey sand, dark where the water reaches
                float hw = Pw.y - uFog3.y + (n1 - 0.5) * 1.1, shore = 1.0 - smoothstep(0.9, 1.9, hw);
                float peb = valueNoise(Pw.xz * 9.0) * 0.6 + valueNoise(Pw.xz * 23.0) * 0.4;
                vec3 sand = mix(vec3(0.105, 0.098, 0.085), vec3(0.20, 0.19, 0.17), smoothstep(0.35, 0.8, peb)) * (0.8 + 0.4 * n1);
                float soaked = 1.0 - smoothstep(0.05, 0.40, Pw.y - uFog3.y);
                albedo = mix(albedo, sand * mix(1.0, 0.45, soaked), shore);
                roughness = mix(roughness, mix(0.9, 0.35, soaked), shore);
            }
            rockW *= 1.0 - forestW;
            sandW = 0.0;
            forestN = forestW * (1.0 - canopy);
            if (bayIn > 0.5) forestN *= smoothstep(0.05, 0.40, Pw.y - uFog3.y);
        }
    }

    // ---- Phase 8: mountain road (asphalt and road paint) --------------------------------
    // fs.uv on the asphalt = (lateral offset from the centre line, station) in metres
    float roadWater = -1.0;   // >= 0 on the road: how readily water stands there (0..1)
    if (uChannels.w == SHADING_ROAD) {
        vec3 Pw = fs.worldPos;
        float n1 = valueNoise(Pw.xz * 0.11), n2 = valueNoise(Pw.xz * 0.9 + 3.7), n3 = valueNoise(Pw.xz * 3.1 + 1.3);
        if (uWater.z < 0.5) {
            vec2 r = fs.uv;
            float lat = abs(r.x);
            // a second, rotated and shifted sample of the scan blended by noise: no visible repeat
            vec2 uv2 = mat2(0.8, 0.6, -0.6, 0.8) * uv * 0.71 + vec2(0.37, 0.61);
            float m = smoothstep(0.35, 0.65, valueNoise(Pw.xz * 0.35 + 2.0));
            albedo = mix(albedo, texture(uAlbedoMap, uv2).rgb * uBaseColor.rgb, m);
            roughness = mix(roughness, uPBR.y * texture(uRoughnessMap, uv2).r, m);
            // Phase 9: the scan is a warm, dusty brown; a used mountain road is a neutral dark grey
            float grey = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
            albedo = mix(vec3(grey), albedo, 0.28) * vec3(0.60, 0.615, 0.635);
            albedo *= 0.8 + 0.32 * n1;   // oxidised binder in places, darker where it is younger
            // wheel paths: polished and darkened by rubber, very slightly rutted (water stands there)
            float wander = 0.13 * sin(r.y * 0.085) + 0.09 * (n1 - 0.5);
            vec2 delta = (vec2(lat - wander) - vec2(0.95, 2.55)) / (0.32 + 0.10 * n2);
            float track = dot(exp(-delta * delta), vec2(1.0)) * (0.72 + 0.45 * n2);
            // The scanned aggregate is lost in the distance. Fade its response
            // with the footprint instead of sharpening unresolved grains.
            float nearGrain = 1.0 - smoothstep(0.018, 0.09, length(fwidth(r)));
            float grain = (texture(uRoadHeight, uv).r - 0.5) * nearGrain;
            albedo *= 1.0 - 0.14 * track + grain * 0.55;
            roughness *= 1.0 - 0.16 * track + grain * 0.24;
            // Phase 9: the stones themselves. Where the binder is worn off (between the wheel paths,
            // towards the edges) the light aggregate stands out; a second, finer octave of the height
            // map keeps the surface crisp right in front of the car
            float fine = (texture(uRoadHeight, uv * 3.1 + 0.37).r - 0.5) * (1.0 - smoothstep(0.004, 0.022, length(fwidth(r))));
            float worn = clamp(0.35 + 0.5 * n1 - 0.55 * track + 0.4 * smoothstep(2.4, 3.4, lat), 0.0, 1.0);
            float stone = smoothstep(0.06, 0.22, grain + fine * 0.35) * worn;
            albedo = mix(albedo * (1.0 + fine * 0.35), vec3(0.135, 0.132, 0.126) * (0.75 + 0.5 * n3), stone * 0.42);
            // Phase 8.3: macro layer from a 30 m aerial scan of weathered asphalt (Poly Haven
            // aerial_asphalt_01, found through BlenderKit): real crack sealant, tyre arcs, oil and
            // water stains, in road space so it follows the bends. Only its luminance is used,
            // relative to the scan's mean, softened and slightly blurred (the fine aggregate
            // comes from the 2.6 m scan above). This replaces the procedural crack network,
            // whose stretched cell edges read as long straight lines across the lanes.
            float crack = 0.0;
            if (textureSize(uRoadMacro, 0).x > 1) {
                vec2 muv = vec2(r.x + 11.3, r.y) / 30.0;
                float aerL = dot(texture(uRoadMacro, muv, 1.0).rgb, vec3(0.2126, 0.7152, 0.0722)) / 0.129;
                float aerB = dot(texture(uRoadMacro, muv, 4.0).rgb, vec3(0.2126, 0.7152, 0.0722)) / 0.129;   // stains, patches
                float macro = pow(clamp(aerL, 0.3, 2.2), 0.5) * pow(clamp(aerB, 0.6, 1.5), 0.2);
                albedo *= mix(1.0, macro, 0.8);
                crack = smoothstep(0.62, 0.38, aerL / max(aerB, 0.2)) * nearGrain;   // dark, thin features: sealant and cracks
                roughness = mix(roughness, 0.5, crack * 0.5);
                roughness *= mix(1.0, 1.08 - 0.16 * smoothstep(0.6, 1.0, 1.0 / max(aerB, 0.5)), 0.6);   // darker = polished by tyres
            }
            // repair patches: occasional rectangles of newer, darker asphalt with sealed seams
            float cell = floor(r.y / 37.0);
            float hp = hash12(vec2(cell, 7.1));
            if (hp < 0.3) {
                float s0 = cell * 37.0 + 2.0 + 24.0 * hash12(vec2(cell, 3.3)), L = 1.8 + 6.0 * hash12(vec2(cell, 5.9));
                float la = -3.1 + 3.6 * hash12(vec2(cell, 9.4)), lw = 1.0 + 1.9 * hash12(vec2(cell, 2.2));
                vec2 q = vec2(r.x - la, r.y - s0), sz = vec2(lw, L);
                vec2 dd = min(q, sz - q);
                float inside = min(dd.x, dd.y);
                float aa = max(fwidth(inside), 1e-4);
                float patchW = smoothstep(-aa, aa, inside);
                // newer binder: darker, but not a black rectangle; the edges are feathered by wear
                float wornEdge = 0.6 + 0.4 * valueNoise(r * 3.0 + cell);
                albedo = mix(albedo, albedo * vec3(0.78, 0.78, 0.80), patchW * wornEdge);
                roughness = mix(roughness, roughness * 0.94, patchW);
                float seam = 1.0 - smoothstep(0.015, 0.03 + aa, abs(inside));
                albedo *= 1.0 - 0.3 * seam * wornEdge;
            }
            // Phase 9: the edge breaks up. Soil, gravel and needles from the shoulder lie over the last
            // half metre, held back by the asphalt's own relief (height-blended scans of the ground),
            // and the asphalt is chipped along its rim; now and then litter drifts further in.
            float rim = lat + (n2 - 0.5) * 0.42 + (n3 - 0.5) * 0.20 + (n1 - 0.5) * 0.35;
            vec2 duv = Pw.xz / 1.9;
            vec2 gdx = dFdx(duv), gdy = dFdy(duv);
            vec4 earth = textureGrad(uGroundAH, vec3(duv, 3.0), gdx, gdy);
            vec4 litter = textureGrad(uGroundAH, vec3(duv * 1.3 + 0.4, n1 > 0.5 ? 0.0 : 2.0), gdx * 1.3, gdy * 1.3);
            float cover = smoothstep(2.95, 3.75, rim) * 1.25 + smoothstep(0.66, 0.86, n1 * 0.6 + n2 * 0.4) * 0.35 * smoothstep(1.7, 3.2, lat);
            cover *= 1.0 - smoothstep(3.50, 3.62, lat);                              // the lay-by and the plaza are paved and swept
            cover *= smoothstep(8.0, 26.0, r.y) * (1.0 - smoothstep(5634.0, 5650.0, r.y)) * (1.0 - smoothstep(4700.0, 4716.0, r.y) * (1.0 - smoothstep(5134.0, 5150.0, r.y)));   // nor across the junction at the gate , the turnaround and the bridge over the bay
            float loose = smoothstep(0.0, 0.16, cover - 1.02 + 0.55 * mix(earth.a, litter.a, 0.5) - grain * 0.25);
            vec3 dirt = mix(earth.rgb * 0.85, litter.rgb, smoothstep(0.45, 0.6, n2 * 0.5 + n1 * 0.5));
            float film = smoothstep(2.6, 3.6, rim) * 0.35 * (1.0 - smoothstep(3.50, 3.62, lat)) * smoothstep(8.0, 26.0, r.y);                           // dust washed into the pores
            albedo = mix(albedo, dirt * 0.8, film * (1.0 - smoothstep(0.35, 0.75, grain + 0.5)));
            albedo = mix(albedo, dirt, loose);
            roughness = mix(roughness, 0.95, loose);
            roadWater = clamp(0.4 * track + 0.95 * smoothstep(2.5, 3.4, lat) * (1.0 - smoothstep(3.6, 4.2, lat)) + 0.35 * crack, 0.0, 1.0);
        } else {
            // paint: worn through where tyres cross it, dirty, the aggregate showing
            float wear = smoothstep(0.5, 0.85, n3 * 0.55 + n2 * 0.3 + 0.25 * valueNoise(Pw.xz * 11.0));
            vec3 asp = texture(uRoadAlbedo, Pw.xz / 2.6).rgb;
            albedo = mix(albedo, asp * 0.85, wear * 0.8);
            albedo *= 0.86 + 0.14 * n1;
            roughness = mix(roughness, 0.88, wear * 0.6);
            roadWater = 0.0;   // raised: a wet film, no standing water
        }
    }
    if (uChannels.w == SHADING_STANDARD && uWater.z == 4.0) {
        // Dust collects under the folded rail and along the sheltered lip.
        vec3 p = fs.restPos;
        float deposits = valueNoise(p.xz * 0.65) * 0.45 + valueNoise(p.xz * 4.5) * 0.28
                       + 0.27 * max(-normalize(fs.normal).y, 0.0);
        float grime = smoothstep(0.22, 0.81, deposits);
        albedo *= mix(vec3(1.0), vec3(0.67, 0.61, 0.54), grime);
        roughness += 0.23 * grime;
        // Phase 10: decades of mountain weather. Chalked, greyed paint, algae on the shaded side and
        // along the edges, rust bleeding from chips and running down below them
        float chalk = valueNoise(p.xz * 0.21 + 4.0);
        albedo *= mix(vec3(0.50, 0.53, 0.54), vec3(0.74, 0.75, 0.73), chalk);
        float algae = smoothstep(0.50, 0.78, valueNoise(p.xz * 0.9 + p.y * 2.0) * 0.6 + valueNoise(p.xz * 7.0 + p.y * 9.0) * 0.4);
        albedo = mix(albedo, albedo * vec3(0.50, 0.60, 0.38), algae * 0.75);
        float hc = p.x * 0.73 + p.z * 0.69;
        float chip = smoothstep(0.66, 0.80, valueNoise(vec2(hc * 5.0, p.y * 14.0)) * 0.65 + valueNoise(vec2(hc * 19.0, p.y * 31.0)) * 0.35);
        float run = smoothstep(0.62, 0.86, valueNoise(vec2(hc * 13.0, p.y * 0.9 + 3.0))) * 0.55;
        float rust = clamp(chip + run * smoothstep(0.35, 0.7, chalk), 0.0, 1.0);
        albedo = mix(albedo, mix(vec3(0.115, 0.050, 0.022), vec3(0.070, 0.034, 0.020), chalk), rust * 0.85);
        roughness = mix(roughness, 0.9, max(rust, algae * 0.6));
    }
    // Phase 8: retaining walls - run-off streaks below the coping, moss and algae patches
    if (uChannels.w == SHADING_STANDARD && uWater.z > 2.5 && uWater.z < 3.5) {
        vec3 Pw = fs.worldPos;
        float hcoord = Pw.x * 0.7 + Pw.z * 0.7;
        float streak = valueNoise(vec2(hcoord * 2.3, Pw.y * 0.08)) * 0.7 + valueNoise(vec2(hcoord * 7.0, Pw.y * 0.2)) * 0.3;
        albedo *= mix(1.0, 0.55, smoothstep(0.45, 0.85, streak));
        float moss = smoothstep(0.55, 0.8, valueNoise(Pw.xz * 0.6 + Pw.y * 0.3) * 0.7 + valueNoise(Pw.xz * 3.0 + Pw.y) * 0.3);
        albedo = mix(albedo, vec3(0.05, 0.075, 0.025), moss * 0.7);
        roughness = mix(roughness, 0.95, moss);
    }

    // ---- normal: geometric -> tangent frame -> normal map ----------------------------
    vec3 Ng = fs.normal * inversesqrt(max(dot(fs.normal, fs.normal), 1e-12));   // safe normalize
    // double-sided: back faces use the flipped normal - except ground-bent grass (uFade.z),
    // whose normal already points up for both sides of the blade
    if (uModes.y == 1 && !gl_FrontFacing && uFade.z <= 0.0) Ng = -Ng;
    vec3 N = Ng;
    if (uFeatures.z > 0.5 && uPBR.z > 0.0) {
        vec3 T = normalize(fs.tangent.xyz - Ng * dot(Ng, fs.tangent.xyz));
        vec3 B = cross(Ng, T) * fs.tangent.w;
        vec2 nxy = texture(uNormalMap, uv * uUV2.zw).rg * 2.0 - 1.0;
        float c = cos(uUV2.x), s = sin(uUV2.x);
        nxy = vec2(c * nxy.x + s * nxy.y, -s * nxy.x + c * nxy.y) * uPBR.z * (1.0 - rockW);   // undo the UV rotation (grass relief fades out on rock and sand)
        vec3 nts = vec3(nxy, sqrt(max(1.0 - dot(nxy, nxy), 0.0)));
        N = normalize(T * nts.x + B * nts.y + Ng * nts.z);
        if (forestN > 0.0) N = normalize(mix(N, groundN, forestN));
    }
    bool foliage = uChannels.w == SHADING_FOLIAGE;
    // ---- Phase 7: wet surfaces ------------------------------------------------------
    // Only where the rain reaches (cover map): ground, terraces, roofs, walls (less), and
    // not indoors. Water fills the pores of rough, porous materials, so they darken
    // (Lagarde 2013: up to ~45 % for porous, little for smooth or metallic ones), and a thin
    // film makes every wet surface glossier (roughness towards ~0.05 on flat ground, so
    // screen-space reflections appear). On flat open ground puddles form (noise mask:
    // darker, mirror-smooth, the bump of the surface drowned) with rain rings in them.
    if (uWeather.y > 0.001) {
        float expo = inCarCabin(P) ? 0.0 : rainExposure(P);
        float up = smoothstep(0.2, 0.9, Ng.y);
        float w = uWeather.y * expo * mix(0.35, 1.0, up);
        if (w > 0.001) {
            float porous = mix(0.25, 1.0, smoothstep(0.2, 0.7, roughness)) * (1.0 - metallic);
            // grass, leaves and the lawn hold drops, not a film: darker, only a little glossier
            bool vegetation = foliage || uFade.w > 0.0 || uChannels.w == SHADING_TERRAIN;
            albedo *= 1.0 - (vegetation ? 0.25 : 0.45) * w * porous;
            if (roadWater >= 0.0)   // asphalt: the film fills the texture slowly - matt-wet (a soft sheen), not a mirror
            {
                // Phase 10: rain running over a dense mountain road. The film levels the fine texture: near
                // the car a dark, smooth surface with a soft sheen of the sky, the aggregate only just there
                float film = w * smoothstep(0.35, 1.0, uWeather.y);
                roughness = mix(mix(roughness, roughness * 0.62 + 0.12, w), 0.30 + 0.10 * valueNoise(P.xz * 0.5 + 9.0), film * 0.8);
                N = normalize(mix(N, Ng, film * 0.72));
                albedo *= 1.0 - 0.30 * film;
            }
            else
                roughness = uChannels.w == SHADING_TERRAIN && forestN > 0.0 ? roughness   // Phase 10: soaked litter and moss are dark, not glossy
                          : vegetation ? mix(roughness, roughness * 0.75, w)
                                       : mix(roughness, roughness * 0.25 + 0.05, w * 0.85);
            float flat_ = vegetation ? 0.0 : smoothstep(0.95, 0.995, Ng.y);
            float pn = valueNoise(P.xz * 0.28) * 0.7 + valueNoise(P.xz * 1.3 + 5.0) * 0.3;
            float pud = smoothstep(0.56, 0.7, pn) * flat_ * smoothstep(0.3, 0.9, uWeather.y) * expo;
            if (roadWater >= 0.0) {
                // Phase 8: on the road the water runs off the crown and the superelevation and stands
                // where the road holds it: the gutters at the low edge, the wheel-path ruts, the
                // patch seams - and, as the rain goes on, in the low pores of the aggregate itself
                // (the scan's height map: the film rises through the texture, Lagarde 2013)
                float hgt = texture(uRoadHeight, uv).r;
                float level = smoothstep(0.15, 1.0, uWeather.y);
                // low spots: a broad, sparse depression field (settlement) on top of the gutters and ruts
                float dip = 0.95 * smoothstep(0.60, 0.82, valueNoise(P.xz * 0.21 + 5.0) * 0.75 + valueNoise(P.xz * 0.9) * 0.25);
                float pool = max(roadWater * 0.9, dip) + (valueNoise(P.xz * 1.7 + 3.0) - 0.5) * 0.3;
                // Phase 10: no shore line. The water thins out over a broad margin where the film takes over
                pud = smoothstep(-0.22, 0.26, level * pool - 0.33 - hgt * 0.22) * flat_ * expo;
                pud *= pud * (3.0 - 2.0 * pud) * 0.5 + 0.5;
                float pores = smoothstep(0.0, 0.2, level * 0.62 - hgt) * w;   // the deepest pores of the aggregate glint
                roughness = mix(roughness, 0.18, pores * 0.15);
            }
            albedo *= 1.0 - 0.25 * pud;
            roughness = mix(roughness, 0.03, pud);
            N = normalize(mix(N, Ng, pud));
            if (uWeather.x > 0.001 && up > 0.5 && !vegetation) {
                vec2 rg = rainRipples(P.xz, uCamPos.w, length(fwidth(P.xz))) * uWeather.x * expo * (0.35 + 0.65 * pud);
                N = normalize(N + vec3(-rg.x, 0.0, -rg.y) * 0.18);
            }
        }
    }
    // Phase 10: beads of rain on the car's paint and windows (outside only)
    vec3 Nc = Ng;                        // normal of the clear coat
    float ccRough = uClearcoat.y;
    if (uWeather.y > 0.05 && uCarInfo.x > 0.5 && !capture && viewDist < 14.0 && (uClearcoat.x > 0.5 || uModes.x == 2)) {
        vec3 l = (uCarFrame * vec4(P, 1.0)).xyz;
        if (abs(l.x) < 1.15 && l.y > 0.1 && l.y < 1.6 && abs(l.z) < 2.65 && !(uModes.x == 2 && inCarCabin(uCamPos.xyz))) {
            mat3 toCar = mat3(uCarFrame);
            float bead, lost;
            vec3 g = carBeads(l, toCar * Ng, length(fwidth(P)) * 0.7, bead, lost);
            float wet = smoothstep(0.05, 0.6, uWeather.y);
            vec3 gw = transpose(toCar) * g * wet;
            Nc = normalize(Ng + gw * 0.55);
            if (dot(Nc, V) < 0.02) Nc = normalize(Nc + V * (0.02 - dot(Nc, V)));
            N = normalize(N + gw * (uModes.x == 2 ? 0.55 : 0.30));
            ccRough = mix(uClearcoat.y, 0.16, lost * wet * 0.45);
        }
    }
    float NdotV = max(dot(N, V), 1e-4);

    // Geometric specular anti-aliasing (Kaplanyan 2016): widen the lobe where the normal
    // varies quickly across a pixel, which removes sparkling on glossy, bumpy surfaces.
    roughness = clamp(roughness, 0.045, 1.0);
    float a = roughness * roughness;
    vec3 dndx = dFdx(N), dndy = dFdy(N);
    float variance = 0.25 * (dot(dndx, dndx) + dot(dndy, dndy));
    a = sqrt(clamp(a * a + min(2.0 * variance, 0.18), 0.0, 1.0));

    vec3 F0 = mix(vec3(0.04), albedo, metallic);   // 4% reflectance for dielectrics
    SurfaceExtra ex;
    ex.clearcoat = uClearcoat.x;
    ex.clearcoatA = max(uClearcoat.y * uClearcoat.y, 0.002);
    ex.sheenColor = uSheen.rgb;
    ex.sheenRoughness = uSheen.w;

    // ---- direct light ------------------------------------------------------------
    vec3 direct = vec3(0.0);
    float shadow = 1.0;
    if (uSunDir.w > 0.5) {
        vec3 L = uSunDir.xyz;
        // swaying leaves keep their own shadow: looked up where the leaf rests, since the
        // cached shadow map holds the plants unanimated (otherwise leaves slide in and out of
        // their own shadow texels and the canopy shimmers)
        shadow = sunShadow((foliage || uForestTree.x > 0.0) ? fs.restPos : P, Ng);
        // not on leaves: a screen-space march through alpha-tested cards finds the card's own
        // neighbours, and the result flickers as the camera or the wind moves them
        if (shadow > 0.0 && viewDist < 25.0 && !foliage) shadow *= contactShadow(P, Ng, L, 0.25);
        vec3 sunRad = uSunColor.rgb * shadow;
        // Phase 8: inside the car the sun has come through tinted glass (the shadow map lets
        // glass through untouched); about 60 % of it is transmitted
        if (uModes.x != 2 && inCarCabin(P)) sunRad *= 0.6;
        if (uWater.y > 0.0 && P.y < uWater.x) {   // underwater: caustics, light absorbed on the way down
            float depthW = uWater.x - P.y;
            // project along the refracted sun ray up to the surface (Snell: sin t = sin i / 1.33)
            vec2 Lr = L.xz / 1.33;
            vec2 sp = P.xz + Lr * depthW / max(sqrt(1.0 - dot(Lr, Lr)), 0.3);
            float c = caustics(sp, uCamPos.w, 0.03 * depthW + 6.0 * length(fwidth(P.xz)));
            sunRad *= mix(1.0, max(c, 0.0), uWater.y) * exp(-uWaterAbsorb.rgb * depthW * 1.6);
        }
        direct += evaluateLightEx(N, V, L, sunRad, albedo, metallic, a, F0, specOn, ex);
        if (foliage)   // thin leaves transmit light (back-lit glow)
            direct += albedo * sunRad * max(dot(-N, L), 0.0) * 0.45 / PI;
    }
    int lightsHere = 0;
    if (capture) {
        for (int i = 0; i < uLightCount.x; ++i)
            direct += shadeLocal(uint(i), P, N, Ng, V, albedo, metallic, a, F0, specOn, ex, viewDist, foliage);
        lightsHere = uLightCount.x;
    } else {
        float viewZ = -(uView * vec4(P, 1.0)).z;
        uint cl = clusterIndex(viewZ);
        uint count = min(uClusterCount[cl], uint(CLUSTER_MAX_LIGHTS));
        lightsHere = int(count);
        for (uint k = 0u; k < count; ++k)
            direct += shadeLocal(uClusterLight[cl * uint(CLUSTER_MAX_LIGHTS) + k], P, N, Ng, V, albedo, metallic, a, F0,
                                 specOn, ex, viewDist, foliage);
    }

    // ---- indirect light (image-based lighting) -----------------------------------
    float ssao = 1.0;
    if (uFeatures.y > 0.5 && !capture) ssao = texture(uSSAO, gl_FragCoord.xy * uScreen.zw).r;
    float ao = matAO * ssao;

    vec3 ambient;
    vec3 diffuseIBL = vec3(0.0), specularIBL = vec3(0.0);
    vec3 F = F_SchlickRoughness(NdotV, F0, roughness);
    vec3 kd = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 R = reflect(-V, N);
    if (uFeatures.w > 0.5) {
        vec3 irr, pre;
        sampleIndirect(P, N, R, roughness, irr, pre);
        if (specOn > 0.5 && uModes.x != 2) {
            vec4 ssr = traceSSR(P, R, roughness);
            pre = mix(pre, ssr.rgb, ssr.a);
        }
        // split-sum approximation (Karis 2013): prefiltered radiance * (F0 * A + B)
        vec2 brdf = texture(uBrdfLUT, vec2(NdotV, roughness)).rg;
        diffuseIBL = kd * albedo * irr;
        specularIBL = pre * (F * brdf.x + brdf.y) * specOn;
        // Phase 8.3: inside a crown most needles see other needles, not the sky: the sky
        // reflection of the forest trees is occluded much more than their diffuse light
        // Phase 9: low plants see little sky from under the canopy and from between each other
        if (foliage && uForestTree.x <= 0.0) specularIBL *= mix(1.0, 0.22, smoothstep(-50.0, -60.0, P.z));
        if (uForestTree.x > 0.0 && foliage) specularIBL *= mix(0.55, 0.35, uForestTree.y);
        // Phase 10: the pale glaze on the slopes. At grazing angles the litter mirrored the whole bright
        // sky, though its own relief and the plants on it hide nearly all of it; rain drains it further
        if (forestN > 0.0) specularIBL *= mix(1.0, mix(0.30, 0.16, uWeather.y), forestN);
        if (foliage && P.z < -55.0) specularIBL *= 1.0 - 0.45 * uWeather.y;
        ambient = diffuseIBL * multiBounceAO(ao, albedo) + specularIBL * specularOcclusion(NdotV, ao, roughness);
        if (foliage) ambient += albedo * irr * 0.25 * ao;
        if (ex.sheenRoughness > 0.0) ambient += ex.sheenColor * irr * (0.08 + 0.25 * pow(max(1.0 - NdotV, 0.0), 4.0)) * ao;
        if (ex.clearcoat > 0.0) {
            vec3 irrC, preC;
            sampleIndirect(P, Ng, reflect(-V, Nc), ccRough, irrC, preC);
            if (specOn > 0.5) {
                vec4 ssrC = traceSSR(P, reflect(-V, Nc), ccRough);
                preC = mix(preC, ssrC.rgb, ssrC.a);
            }
            float Fc = F_Schlick(max(dot(Nc, V), 1e-4), vec3(0.04)).r * ex.clearcoat;
            ambient = ambient * (1.0 - Fc) + preC * Fc * specOn * specularOcclusion(NdotV, ao, uClearcoat.y);
            specularIBL += preC * Fc;
        }
    } else {
        ambient = kd * albedo * uSkyMix.z * ao;   // flat ambient (comparison mode)
    }

    vec3 emissive = uEmissive * texture(uEmissiveMap, uv).rgb * uSkyMix.w;
    vec3 color = direct + ambient + emissive;

    // ---- glass: thin dielectric, reflection added + tinted transmission ------------
    if (uModes.x == 2) {
        float Fg = F_Schlick(NdotV, vec3(0.04)).r;
        color = specularIBL + emissive;
        if (uSunDir.w > 0.5) {   // sun glint on glass
            vec3 H = normalize(V + uSunDir.xyz);
            float NdotL = max(dot(N, uSunDir.xyz), 0.0);
            color += D_GGX(max(dot(N, H), 0.0), a) * V_SmithGGXCorrelated(NdotV, NdotL, a) *
                     F_Schlick(max(dot(V, H), 0.0), F0) * uSunColor.rgb * NdotL * shadow;
        }
        vec3 T = base.rgb * uTransmission * (1.0 - Fg);
        vec3 absorbed = (vec3(1.0) - T - vec3(Fg)) * (1.0 - uTransmission);   // frosted / opaque part
        color += max(absorbed, 0.0) * (direct + diffuseIBL) * 0.5;
        outTransmit = vec4(T, 1.0);
    } else if (uModes.x == 3) {
        outTransmit = vec4(1.0);   // additive
    }

    // ---- exterior aerial perspective ----------------------------------------------
    if (uFeatures2.z > 0.0) {
        float od = uFeatures2.z * max(viewDist - uFogColor.w, 0.0);
        if (uFog2.w > 0.0) {   // height fog: density w * exp(-(y - base) / falloff), integrated along the view ray
            float H = uFog2.z, dy = P.y - uCamPos.y;
            float atEye = exp(clamp(-(uCamPos.y - uFog2.y) / H, -20.0, 1.5));
            float k = abs(dy) > 0.05 ? (1.0 - exp(clamp(-dy / H, -20.0, 20.0))) / (dy / H) : 1.0;
            od += uFog2.w * viewDist * atEye * k * smoothstep(2.0, 25.0, viewDist);
        }
        od += bayMist(P, viewDist);
        if (uCarInfo.z > 0.0 && uFeatures2.w < 0.5) {
            // Phase 9.1: the dense fog drifts in banks: thicker and thinner patches (~10 m) carried
            // slowly along, sampled at three points of the ray, denser in the lowest metres
            vec3 ray = P - uCamPos.xyz;
            float reach = min(1.0, 55.0 / max(viewDist, 1.0)), n = 0.0;
            for (int i = 0; i < 3; ++i) {
                vec3 q = uCamPos.xyz + ray * reach * (0.22 + 0.36 * float(i));
                n += valueNoise(q.xz * 0.085 + vec2(q.y * 0.11 - uCamPos.w * 0.055, uCamPos.w * 0.03)) * 0.65 +
                     valueNoise(q.xz * 0.24 + vec2(uCamPos.w * 0.09, q.y * 0.3)) * 0.35;
            }
            od *= mix(1.0, 0.42 + 1.16 * n / 3.0, uCarInfo.z);
        }
        float fog = 1.0 - exp(-od);
        vec3 fogLight = uFogColor.rgb;
        if (uModes.x >= 2) fogLight *= 1.0 - dot(outTransmit.rgb, vec3(1.0 / 3.0));
        color = mix(color, fogLight, fog);
    }

    // ---- debug views (developer mode only; bypass tone mapping) ---------------------
    int dbg = int(uFeatures2.x + 0.5);
    if (dbg == 1) color = albedo;
    else if (dbg == 2) color = N * 0.5 + 0.5;
    else if (dbg == 3) color = vec3(roughness);
    else if (dbg == 4) color = vec3(metallic);
    else if (dbg == 5) color = vec3(ao);
    else if (dbg == 6) color = direct;
    else if (dbg == 7) color = ambient;
    else if (dbg == 8) color = vec3(shadow);
    else if (dbg == 9) color = specularIBL;
    else if (dbg == 10) {
        float t = clamp(float(lightsHere) / 24.0, 0.0, 1.0);
        color = mix(vec3(0.05, 0.1, 0.4), mix(vec3(0.1, 0.8, 0.2), vec3(1.0, 0.15, 0.05), smoothstep(0.4, 1.0, t)), smoothstep(0.0, 0.4, t));
        color *= 0.6 + 0.4 * albedo;
    }

    // one NaN pixel would spread through the HDR history (SSR, refraction, bloom) and blacken
    // every glossy surface in later frames - never let one out
    if (any(isnan(color)) || any(isinf(color))) color = vec3(0.0);
    outColor = vec4(color, base.a);
}
