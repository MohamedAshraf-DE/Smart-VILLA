// Light gathering used by the forward PBR shader: sun shadows (2 cascades, PCSS),
// clustered local lights with cached spot-light shadow maps, screen-space contact
// shadows, interior light-probe blending and screen-space reflections.
// Requires frame.glsl.

layout(binding = 6)  uniform sampler2DArrayShadow uSunShadowCmp;   // hardware depth comparison (PCF)
layout(binding = 7)  uniform sampler2DArray       uSunShadowRaw;   // same texture, raw depth (blocker search)
layout(binding = 8)  uniform sampler2D            uSSAO;
layout(binding = 9)  uniform sampler2D            uBrdfLUT;
layout(binding = 10) uniform samplerCube          uSkyIrrA;
layout(binding = 11) uniform samplerCube          uSkyPreA;
layout(binding = 12) uniform samplerCube          uSkyIrrB;
layout(binding = 13) uniform samplerCube          uSkyPreB;
layout(binding = 14) uniform samplerCubeArray     uProbeIrr;
layout(binding = 15) uniform samplerCubeArray     uProbePre;
layout(binding = 16) uniform sampler2DShadow      uSpotAtlas;
layout(binding = 17) uniform sampler2D            uSceneDepth;     // prepass depth (opaque surfaces)
layout(binding = 18) uniform sampler2D            uPrevColor;      // last frame's HDR image (mip-mapped)
layout(binding = 19) uniform sampler2D            uSceneColor;     // opaque HDR image of this frame (refraction)

const vec2 POISSON[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.09418410, -0.92938870),
    vec2(0.34495938, 0.29387760), vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379), vec2(0.44323325, -0.97511554),
    vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367),
    vec2(0.14383161, -0.14100790));

float interleavedGradientNoise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

// ---------------------------------------------------------------------------------
// Sun shadow, Percentage-Closer Soft Shadows (Fernando 2005):
//  1. blocker search: average depth of occluders around the receiver
//  2. penumbra width = (d_receiver - d_blocker) * 2 tan(sun angular radius)
//  3. PCF over a disc of that width (hardware 2x2 comparisons, Poisson disc rotated per pixel)
// Cascade 0 covers the house and terrace at ~1 cm/texel, cascade 1 the whole site.
// ---------------------------------------------------------------------------------
float sunShadowCascade(int c, vec3 P, vec3 Ng, bool pcss) {
    float texel = uSunShadow[c].x;
    float NdotL = clamp(dot(Ng, uSunDir.xyz), 0.0, 1.0);
    vec3 offsetP = P + Ng * texel * 1.5 * (1.6 - NdotL);   // normal-offset bias
    vec4 lp = uSunViewProj[c] * vec4(offsetP, 1.0);
    vec3 sc = lp.xyz / lp.w * 0.5 + 0.5;
    if (any(lessThan(sc.xy, vec2(0.002))) || any(greaterThan(sc.xy, vec2(0.998))) || sc.z > 1.0) return -1.0;
    float zr = sc.z - 0.00015;
    float ang = interleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
    // Phase 9: a kernel of a few texels is already dense enough; rotating it per pixel only left a
    // dotted edge on every small shadow. The rotation comes in with the kernel's size.
    mat2 rot = mat2(1.0);
    vec2 texelUV = 1.0 / vec2(textureSize(uSunShadowRaw, 0).xy);

    float penumbraTexels = 1.5, blockers = 6.0;
    if (pcss) {
        float searchTexels = clamp(mix(0.06, 0.10, uFog2.x) / texel, 2.0, 24.0);   // 0.10 m: the half-shadow of a 20 m tree
        float sa = ang * smoothstep(2.5, 6.0, searchTexels);
        rot = mat2(cos(sa), sin(sa), -sin(sa), cos(sa));
        float blockerSum = 0.0;
        blockers = 0.0;
        for (int i = 0; i < 12; ++i) {
            float d = texture(uSunShadowRaw, vec3(sc.xy + rot * POISSON[i] * searchTexels * texelUV, float(c))).r;
            if (d < zr) { blockerSum += d; blockers += 1.0; }
        }
        if (blockers < 0.5) return 1.0;
        float distance = (zr - blockerSum / blockers) * uSunShadow[c].y;
        penumbraTexels = clamp(distance * 2.0 * uSunColor.w / texel, 1.0, 24.0);
    }
    ang *= smoothstep(3.0, 8.0, penumbraTexels);
    rot = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
    // the four outermost taps first: when they agree the whole kernel is in full light or full
    // shadow (most of a forest), and the other twelve would return the same value
    const int OUTER[4] = int[](0, 1, 7, 13);
    float lit = 0.0;
    for (int k = 0; k < 4; ++k)
        lit += texture(uSunShadowCmp, vec4(sc.xy + rot * POISSON[OUTER[k]] * penumbraTexels * texelUV, float(c), zr));
    // (Phase 9: and the blocker search agrees - otherwise single pixels in a wide penumbra snapped
    // to full light or full shadow)
    if ((lit < 0.001 && blockers > 10.5) || (lit > 3.999 && blockers < 1.5) || (!pcss && (lit < 0.001 || lit > 3.999))) return lit * 0.25;
    for (int i = 0; i < 16; ++i) {
        if (i == 0 || i == 1 || i == 7 || i == 13) continue;
        lit += texture(uSunShadowCmp, vec4(sc.xy + rot * POISSON[i] * penumbraTexels * texelUV, float(c), zr));
    }
    return lit / 16.0;
}

// Both cascades use PCSS (penumbra from blocker distance, so a 7 m tree casts the same
// soft-edged shadow on either side of the split) and are cross-faded over the outer 16%
// of cascade 0 - a hard switch showed as a straight seam across the lawn.
float mainSunShadow(vec3 P, vec3 Ng) {
    float s0 = sunShadowCascade(0, P, Ng, true);
    if (s0 < 0.0) {
        float s1 = sunShadowCascade(1, P, Ng, true);
        return s1 < 0.0 ? 1.0 : s1;
    }
    vec4 lp = uSunViewProj[0] * vec4(P, 1.0);
    vec2 e = abs(lp.xy / lp.w);                 // 0 at the cascade centre, 1 at its edge
    float w = smoothstep(0.84, 0.99, max(e.x, e.y));
    if (w > 0.0) {
        float s1 = sunShadowCascade(1, P, Ng, true);
        if (s1 >= 0.0) s0 = mix(s0, s1, w);
    }
    return s0;
}

float sunShadow(vec3 P, vec3 Ng) {
    if (uFeatures.x < 0.5) return 1.0;
    // Fade in by receiver position beyond the site. At the handoff even
    // receivers behind the camera use the overlap map, then fade back to
    // the moving pair. The original estate views retain their two maps.
    float north = uSunShadow[2].w;
    float blend = uSunShadow[2].z * max(smoothstep(0.0, 12.0, north - P.z),
                                        smoothstep(8.0, 25.0, north - uCamPos.z));
    if (blend <= 0.0) return mainSunShadow(P, Ng);
    float road = sunShadowCascade(2, P, Ng, true);
    if (road < 0.0) return mainSunShadow(P, Ng);
    if (blend >= 1.0) return road;
    return mix(mainSunShadow(P, Ng), road, blend);
}

// ---------------------------------------------------------------------------------
// Screen-space contact shadows: a short ray march towards the light through the depth
// buffer catches the small occlusions the shadow map is too coarse for (feet of
// furniture, objects resting on shelves) and grounds objects visually.
// ---------------------------------------------------------------------------------
float contactShadow(vec3 P, vec3 Ng, vec3 L, float maxDist) {
    if (uFeatures3.y < 0.5 || uFeatures2.w > 0.5) return 1.0;
    const int STEPS = 14;
    float jitter = interleavedGradientNoise(gl_FragCoord.xy + 13.7);
    // Phase 9: among the mountain's grass and ferns the hit-or-miss pattern of the jitter showed as
    // dots: less of it there, and a shadow that fades with the distance to what casts it
    jitter = mix(jitter, 0.5 + (jitter - 0.5) * 0.35, uFog2.x);
    vec3 start = P + Ng * 0.006;
    for (int i = 0; i < STEPS; ++i) {
        float t = (float(i) + jitter) / float(STEPS);
        t = t * t * maxDist + 0.01;
        vec3 q = start + L * t;
        vec4 c = uViewProj * vec4(q, 1.0);
        if (c.w <= 0.0) break;
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float sceneD = linearizeDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float diff = c.w - sceneD;
        if (diff > 0.004 && diff < 0.12 + t * 0.3) {
            vec2 e = abs(uv * 2.0 - 1.0);
            return max(smoothstep(0.85, 1.0, max(e.x, e.y)), uFog2.x * 0.85 * smoothstep(0.15, 0.95, t / maxDist));
        }
    }
    return 1.0;
}

// ---------------------------------------------------------------------------------
// Spot-light shadows: perspective shadow maps packed in one atlas (16 tiles), rendered
// once and re-rendered only when something inside the light's cone moves.
// ---------------------------------------------------------------------------------
float spotShadow(int tile, vec3 P, vec3 Ng, vec3 L, float dist) {
    if (tile < 0 || uFeatures.x < 0.5 || uFeatures3.z < 0.5) return 1.0;
    float bias = 0.004 + 0.012 * dist * (1.0 - clamp(dot(Ng, L), 0.0, 1.0));
    vec4 c = uSpotShadowMatrix[tile] * vec4(P + Ng * bias, 1.0);
    if (c.w <= 0.0) return 1.0;
    vec3 sc = c.xyz / c.w * 0.5 + 0.5;
    if (any(lessThan(sc, vec3(0.0))) || any(greaterThan(sc, vec3(1.0)))) return 1.0;
    float row = uAtlas.z;
    vec2 origin = vec2(mod(float(tile), row), floor(float(tile) / row)) * uAtlas.x;
    float border = uAtlas.y * 2.0 / uAtlas.x;
    float ang = interleavedGradientNoise(gl_FragCoord.xy + 7.0) * 6.2831853;
    mat2 rot = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
    float lit = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 uv = clamp(sc.xy + rot * POISSON[i] * 2.0 * uAtlas.y / uAtlas.x, vec2(border), vec2(1.0 - border));
        lit += texture(uSpotAtlas, vec3(origin + uv * uAtlas.x, sc.z - 0.0004));
    }
    return lit / 8.0;
}

// Cluster (froxel) of this fragment: screen tile x/y and exponential depth slice.
uint clusterIndex(float viewDepth) {
    uvec2 tile = uvec2(gl_FragCoord.xy / uCluster2.w);
    tile = min(tile, uvec2(uCluster.xy) - 1u);
    uint slice = uint(clamp(log(max(viewDepth, 1e-3)) * uCluster.w + uCluster2.x, 0.0, uCluster.z - 1.0));
    return (slice * uint(uCluster.y) + tile.y) * uint(uCluster.x) + tile.x;
}

// ---------------------------------------------------------------------------------
// Light probes. Each room has a cube-map probe captured from inside it (box-shaped
// influence volume). A fragment blends the two probes with the largest weights
// (1 inside the box and ON its faces - floors, walls and ceilings lie exactly on the
// box - fading out over 12 cm outside); outside every box the sky is used.
// Reflections are box-projected (Lagarde 2012) so they line up with the real walls.
// ---------------------------------------------------------------------------------
float probeWeight(int i, vec3 P) {
    vec3 d = max(uProbeMin[i].xyz - P, P - uProbeMax[i].xyz);
    float outside = max(d.x, max(d.y, d.z));
    return (1.0 - smoothstep(0.0, 0.12, outside)) * uProbeMin[i].w;
}

vec3 boxProject(int i, vec3 P, vec3 R) {
    vec3 rbmax = (uProbeMax[i].xyz - P) / R;
    vec3 rbmin = (uProbeMin[i].xyz - P) / R;
    vec3 far = max(rbmax, rbmin);
    float dist = min(min(far.x, far.y), far.z);
    return P + R * dist - uProbeCenter[i].xyz;
}

void sampleSky(vec3 N, vec3 R, float roughness, out vec3 irr, out vec3 pre) {
    // (the yaw of each HDRI is already baked into its convolved cube maps)
    irr = texture(uSkyIrrA, N).rgb * uSkyA.w;
    pre = textureLod(uSkyPreA, R, roughness * uSkyA.z).rgb * uSkyA.w;
    if (uSkyMix.x > 0.001) {
        vec3 irrB = texture(uSkyIrrB, N).rgb * uSkyB.w;
        vec3 preB = textureLod(uSkyPreB, R, roughness * uSkyB.z).rgb * uSkyB.w;
        irr = mix(irr, irrB, uSkyMix.x);
        pre = mix(pre, preB, uSkyMix.x);
    }
    // Phase 7: under rain cloud the reflected sky is an even grey (no sun disc, no blue):
    // the broadest mip of the reflection map gives its mean brightness around R
    if (uWeather.x > 0.001 && uFeatures2.w < 0.5) {
        vec3 wide = textureLod(uSkyPreA, R, uSkyA.z).rgb * uSkyA.w;
        if (uSkyMix.x > 0.001) wide = mix(wide, textureLod(uSkyPreB, R, uSkyB.z).rgb * uSkyB.w, uSkyMix.x);
        float lw = dot(wide, vec3(0.2126, 0.7152, 0.0722));
        pre = mix(pre, vec3(lw) * vec3(0.9, 0.93, 0.98), 0.9 * uWeather.x);
        irr = mix(irr, vec3(dot(irr, vec3(0.2126, 0.7152, 0.0722))) * vec3(0.92, 0.95, 1.0), 0.5 * uWeather.x);
    }
    irr *= uSkyTint.rgb;
    pre *= uSkyTint.rgb;
}

void sampleIndirect(vec3 P, vec3 N, vec3 R, float roughness, out vec3 irr, out vec3 pre) {
    int count = int(uFeatures3.w + 0.5);
    // outside every probe box (the whole exterior, the mountain road) the loop finds nothing
    if (any(lessThan(P, uProbeUnionMin.xyz)) || any(greaterThan(P, uProbeUnionMax.xyz))) count = 0;
    int best0 = -1, best1 = -1;
    float w0 = 0.0, w1 = 0.0;
    for (int i = 0; i < count; ++i) {
        float w = probeWeight(i, P);
        if (w > w0) { best1 = best0; w1 = w0; best0 = i; w0 = w; }
        else if (w > w1) { best1 = i; w1 = w; }
    }
    float total = w0 + w1;
    if (total > 1.0) { w0 /= total; w1 /= total; total = 1.0; }
    float wSky = 1.0 - total;
    irr = vec3(0.0);
    pre = vec3(0.0);
    if (wSky > 0.001) {
        vec3 si, sp;
        sampleSky(N, R, roughness, si, sp);
        irr += si * wSky;
        pre += sp * wSky;
    }
    if (best0 >= 0 && w0 > 0.0) {
        irr += texture(uProbeIrr, vec4(N, float(best0))).rgb * uProbeMax[best0].w * w0;
        vec3 Rp = normalize(mix(boxProject(best0, P, R), R, roughness * roughness));
        pre += textureLod(uProbePre, vec4(Rp, float(best0)), roughness * uProbeCenter[best0].w).rgb * uProbeMax[best0].w * w0;
    }
    if (best1 >= 0 && w1 > 0.0) {
        irr += texture(uProbeIrr, vec4(N, float(best1))).rgb * uProbeMax[best1].w * w1;
        vec3 Rp = normalize(mix(boxProject(best1, P, R), R, roughness * roughness));
        pre += textureLod(uProbePre, vec4(Rp, float(best1)), roughness * uProbeCenter[best1].w).rgb * uProbeMax[best1].w * w1;
    }
}

// ---------------------------------------------------------------------------------
// Screen-space reflections: march the reflected ray in view space against the depth
// buffer; on a hit, reuse LAST frame's image at the reprojected position (so the hit
// point is fully lit, including its own reflections). Rough surfaces read a blurrier
// mip. Returns rgb + confidence (0 = no hit -> keep the probe reflection).
// ---------------------------------------------------------------------------------
vec4 traceSSR(vec3 P, vec3 R, float roughness) {
    if (uFeatures3.x < 0.5 || uFeatures2.w > 0.5 || roughness > 0.5) return vec4(0.0);
    vec3 Pv = (uView * vec4(P, 1.0)).xyz;
    vec3 Rv = normalize(mat3(uView) * R);
    float jitter = fract(interleavedGradientNoise(gl_FragCoord.xy + 3.1) + uFog3.w);   // Phase 10: moves every frame, so TAA averages it
    float stepLen = 0.06 + 0.02 * -Pv.z * 0.05;
    float t = stepLen * (0.3 + jitter);
    float prevT = 0.0;
    bool hit = false;
    vec2 hitUV = vec2(0.0);
    for (int i = 0; i < 48; ++i) {
        vec3 q = Pv + Rv * t;
        if (q.z > -0.05) break;                       // behind the camera
        vec4 c = uProj * vec4(q, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float sceneZ = linearizeDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float diff = -q.z - sceneZ;
        if (diff > 0.0 && diff < 0.08 + stepLen * 1.5) {
            // binary refinement between the last two samples
            float a = prevT, b = t;
            for (int k = 0; k < 6; ++k) {
                float m = 0.5 * (a + b);
                vec3 qm = Pv + Rv * m;
                vec4 cm = uProj * vec4(qm, 1.0);
                vec2 um = cm.xy / cm.w * 0.5 + 0.5;
                float dz = -qm.z - linearizeDepth(textureLod(uSceneDepth, um, 0.0).r);
                if (dz > 0.0) b = m; else a = m;
                uv = um;
            }
            hit = true;
            hitUV = uv;
            t = b;
            break;
        }
        prevT = t;
        t += stepLen;
        stepLen *= 1.09;
    }
    if (!hit) return vec4(0.0);
    vec3 hitWorld = (uInvView * vec4(Pv + Rv * t, 1.0)).xyz;
    vec4 pc = uPrevViewProj * vec4(hitWorld, 1.0);
    vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
    if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) return vec4(0.0);
    vec2 e = abs(puv * 2.0 - 1.0);
    float edge = 1.0 - smoothstep(0.82, 1.0, max(e.x, e.y));
    float rough = 1.0 - smoothstep(0.25, 0.5, roughness);
    float facing = smoothstep(-0.2, 0.15, -Rv.z + 0.3);   // rays towards the camera are unreliable
    float lod = clamp(roughness * 10.0 + t * roughness * 0.6, 0.0, 6.0);
    vec3 col = textureLod(uPrevColor, puv, lod).rgb;
    return vec4(col, edge * rough * facing);
}
