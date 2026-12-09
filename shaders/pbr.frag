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
uniform vec4 uFade;   // z: ground-normal bend of lawn grass (see pbr.vert)

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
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
        if (uFeatures2.z > 0.0) col = mix(col, uFogColor.rgb, 1.0 - exp(-uFeatures2.z * max(viewDist - uFogColor.w, 0.0)));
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
        float sandW = 1.0 - smoothstep(1.0, 3.0, hs + (n1 - 0.5) * 1.4);
        float wet = 1.0 - smoothstep(-0.2, 0.6, hs);
        albedo = mix(albedo, rock, rockW);
        albedo = mix(albedo, sand * mix(1.0, 0.55, wet), sandW * (1.0 - rockW * 0.7));
        roughness = mix(roughness, 0.8, rockW);
        roughness = mix(roughness, mix(0.95, 0.3, wet), sandW);
        if (uFade.w == 2.0)   // mowing stripes on the lawn, as the blades show them (Phase 6)
            albedo *= 1.0 + 0.09 * grassMapAt(Pw.xz).r * mowShade(Pw, uCamPos.xyz);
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
            roughness = vegetation ? mix(roughness, roughness * 0.75, w)
                                   : mix(roughness, roughness * 0.25 + 0.05, w * 0.85);
            float flat_ = vegetation ? 0.0 : smoothstep(0.95, 0.995, Ng.y);
            float pn = valueNoise(P.xz * 0.28) * 0.7 + valueNoise(P.xz * 1.3 + 5.0) * 0.3;
            float pud = smoothstep(0.56, 0.7, pn) * flat_ * smoothstep(0.3, 0.9, uWeather.y) * expo;
            albedo *= 1.0 - 0.25 * pud;
            roughness = mix(roughness, 0.03, pud);
            N = normalize(mix(N, Ng, pud));
            if (uWeather.x > 0.001 && up > 0.5 && !vegetation) {
                vec2 rg = rainRipples(P.xz, uCamPos.w, length(fwidth(P.xz))) * uWeather.x * expo * (0.35 + 0.65 * pud);
                N = normalize(N + vec3(-rg.x, 0.0, -rg.y) * 0.18);
            }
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
        shadow = sunShadow(P, Ng);
        if (shadow > 0.0 && viewDist < 25.0) shadow *= contactShadow(P, Ng, L, 0.25);
        vec3 sunRad = uSunColor.rgb * shadow;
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
        ambient = diffuseIBL * multiBounceAO(ao, albedo) + specularIBL * specularOcclusion(NdotV, ao, roughness);
        if (foliage) ambient += albedo * irr * 0.25 * ao;
        if (ex.sheenRoughness > 0.0) ambient += ex.sheenColor * irr * (0.08 + 0.25 * pow(max(1.0 - NdotV, 0.0), 4.0)) * ao;
        if (ex.clearcoat > 0.0) {
            vec3 irrC, preC;
            sampleIndirect(P, Ng, reflect(-V, Ng), uClearcoat.y, irrC, preC);
            if (specOn > 0.5) {
                vec4 ssrC = traceSSR(P, reflect(-V, Ng), uClearcoat.y);
                preC = mix(preC, ssrC.rgb, ssrC.a);
            }
            float Fc = F_Schlick(max(dot(Ng, V), 1e-4), vec3(0.04)).r * ex.clearcoat;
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
        float fog = 1.0 - exp(-uFeatures2.z * max(viewDist - uFogColor.w, 0.0));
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
