// Forward PBR shading: sun (shadow-mapped, PCSS soft shadows) + local point/spot lights
// + image-based ambient light from the sky and from captured interior light probes.
#include "common/frame.glsl"
#include "common/brdf.glsl"
#include "common/material.glsl"

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
} fs;

layout(binding = 6)  uniform sampler2DShadow uShadowMap;     // hardware depth comparison (PCF)
layout(binding = 7)  uniform sampler2D       uShadowDepth;   // same texture, raw depth (blocker search)
layout(binding = 8)  uniform sampler2D       uSSAO;
layout(binding = 9)  uniform sampler2D       uBrdfLUT;
layout(binding = 10) uniform samplerCube     uSkyIrradiance;
layout(binding = 11) uniform samplerCube     uSkyPrefilter;
layout(binding = 12) uniform samplerCube     uProbe0Irradiance;
layout(binding = 13) uniform samplerCube     uProbe0Prefilter;
layout(binding = 14) uniform samplerCube     uProbe1Irradiance;
layout(binding = 15) uniform samplerCube     uProbe1Prefilter;

layout(location = 0) out vec4 outColor;

// ---------------------------------------------------------------------------------
// Sun shadow: Percentage-Closer Soft Shadows (Fernando 2005).
//  1. blocker search: average depth of occluders around the receiver
//  2. penumbra width = (d_receiver - d_blocker) * 2 tan(sun angular radius)
//     -> shadows are sharp where an object touches the floor and soft far from it
//  3. PCF: average of hardware depth comparisons over a disc of that width
// Samples use a Poisson disc rotated per pixel (interleaved gradient noise) to trade
// banding for fine noise.
// ---------------------------------------------------------------------------------
const vec2 POISSON[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.09418410, -0.92938870),
    vec2(0.34495938, 0.29387760), vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379), vec2(0.44323325, -0.97511554),
    vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367),
    vec2(0.14383161, -0.14100790));

float interleavedGradientNoise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

float sunShadow(vec3 P, vec3 Ngeo) {
    if (uFeatures.x < 0.5) return 1.0;
    float texel = uShadowParams.x;
    float NdotL = clamp(dot(Ngeo, uSunDir.xyz), 0.0, 1.0);
    // normal-offset bias: move the lookup point off the surface, more at grazing angles
    vec3 offsetP = P + Ngeo * texel * uShadowParams.w * (1.5 - NdotL);
    vec4 lp = uSunViewProj * vec4(offsetP, 1.0);
    vec3 sc = lp.xyz / lp.w * 0.5 + 0.5;
    if (any(lessThan(sc, vec3(0.0))) || any(greaterThan(sc, vec3(1.0)))) return 1.0;
    float zr = sc.z - 0.0002;

    float ang = interleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
    mat2 rot = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
    vec2 texelUV = 1.0 / vec2(textureSize(uShadowDepth, 0));

    // 1. blocker search (radius in metres -> texels)
    float searchTexels = clamp(0.05 / texel, 2.0, 24.0);
    float blockerSum = 0.0, blockers = 0.0;
    for (int i = 0; i < 16; ++i) {
        float d = texture(uShadowDepth, sc.xy + rot * POISSON[i] * searchTexels * texelUV).r;
        if (d < zr) { blockerSum += d; blockers += 1.0; }
    }
    if (blockers < 0.5) return 1.0;
    float blocker = blockerSum / blockers;

    // 2. penumbra estimate (metres -> texels)
    float distance = (zr - blocker) * uShadowParams.y;
    float penumbraTexels = clamp(distance * 2.0 * uShadowParams.z / texel, 1.0, 28.0);

    // 3. filtered comparison
    float lit = 0.0;
    for (int i = 0; i < 16; ++i)
        lit += texture(uShadowMap, vec3(sc.xy + rot * POISSON[i] * penumbraTexels * texelUV, zr));
    return lit / 16.0;
}

// ---------------------------------------------------------------------------------
// Light probes: weight of each interior probe (1 inside its box, fading out over 10 cm)
// and box-projected reflections (parallax-corrected cube map, Lagarde 2012) so that
// reflections of the room line up with the actual walls instead of being "at infinity".
// ---------------------------------------------------------------------------------
float probeWeight(int i, vec3 P) {
    vec3 d = max(uProbeMin[i].xyz - P, P - uProbeMax[i].xyz);
    float outside = max(d.x, max(d.y, d.z));
    return (1.0 - smoothstep(0.0, 0.1, outside)) * uProbeMin[i].w;
}

vec3 boxProject(int i, vec3 P, vec3 R) {
    vec3 rbmax = (uProbeMax[i].xyz - P) / R;
    vec3 rbmin = (uProbeMin[i].xyz - P) / R;
    vec3 far = max(rbmax, rbmin);
    float dist = min(min(far.x, far.y), far.z);
    return P + R * dist - uProbeCenter[i].xyz;
}

void main() {
    vec2 uv = materialUV(fs.uv);
    vec4 albedoSample = texture(uAlbedoMap, uv);
    vec4 base = albedoSample * uBaseColor;
    if (uModes.x == 1 && base.a < uAlphaCutoff) discard;

    // ---- procedural flame (fireplace) ------------------------------------------
    if (uChannels.w == SHADING_FLAME) {
        float t = uCamPos.w;
        vec2 p = fs.uv;   // u along the burner (0..1), v height (0..1)
        float n = valueNoise(vec2(p.x * 9.0, p.y * 3.0 - t * 2.4)) * 0.6 + valueNoise(vec2(p.x * 23.0, p.y * 6.0 - t * 4.1)) * 0.4;
        float height = 0.35 + 0.65 * n;
        float shape = smoothstep(height, height * 0.35, p.y) * smoothstep(0.0, 0.06, p.x) * smoothstep(1.0, 0.94, p.x);
        vec3 col = mix(vec3(1.0, 0.25, 0.04), vec3(1.0, 0.75, 0.35), smoothstep(0.5, 0.0, p.y)) * shape;
        col += vec3(0.25, 0.35, 1.0) * smoothstep(0.08, 0.0, p.y) * 0.6 * smoothstep(0.0, 0.1, p.x) * smoothstep(1.0, 0.9, p.x);
        outColor = vec4(col * uEmissive, 0.0);   // alpha 0 -> purely additive with premultiplied blending
        return;
    }

    vec3 albedo = base.rgb;
    if (uUV2.y > 0.0) {
        float m = valueNoise(fs.worldPos.xz * 0.45) * 0.65 + valueNoise(fs.worldPos.xz * 1.7 + 7.0) * 0.35;
        albedo *= mix(1.0, 0.82 + 0.36 * m, uUV2.y);
    }
    float metallic  = uPBR.x * pickChannel(texture(uMetallicMap, uv), uChannels.y);
    float roughness = uPBR.y * pickChannel(texture(uRoughnessMap, uv), uChannels.x);
    float matAO     = mix(1.0, pickChannel(texture(uOcclusionMap, uv), uChannels.z), uPBR.w);

    // ---- normal: geometric -> tangent frame -> normal map ----------------------------
    vec3 Ng = normalize(fs.normal);
    if (uModes.y == 1 && !gl_FrontFacing) Ng = -Ng;
    vec3 N = Ng;
    if (uFeatures.z > 0.5 && uPBR.z > 0.0) {
        vec3 T = normalize(fs.tangent.xyz - Ng * dot(Ng, fs.tangent.xyz));
        vec3 B = cross(Ng, T) * fs.tangent.w;
        vec2 nxy = texture(uNormalMap, uv * uUV2.zw).rg * 2.0 - 1.0;
        float c = cos(uUV2.x), s = sin(uUV2.x);
        nxy = vec2(c * nxy.x + s * nxy.y, -s * nxy.x + c * nxy.y) * uPBR.z;   // undo the UV rotation
        vec3 nts = vec3(nxy, sqrt(max(1.0 - dot(nxy, nxy), 0.0)));
        N = normalize(T * nts.x + B * nts.y + Ng * nts.z);
    }

    vec3 P = fs.worldPos;
    vec3 V = normalize(uCamPos.xyz - P);
    float NdotV = max(dot(N, V), 1e-4);

    // Geometric specular anti-aliasing (Kaplanyan 2016): widen the lobe where the normal
    // varies quickly across a pixel, which removes sparkling on glossy, bumpy surfaces.
    roughness = clamp(roughness, 0.045, 1.0);
    float a = roughness * roughness;
    vec3 dndx = dFdx(N), dndy = dFdy(N);
    float variance = 0.25 * (dot(dndx, dndx) + dot(dndy, dndy));
    a = sqrt(clamp(a * a + min(2.0 * variance, 0.18), 0.0, 1.0));

    vec3 F0 = mix(vec3(0.04), albedo, metallic);   // 4% reflectance for dielectrics
    float specOn = uFeatures2.y;

    // ---- direct light ------------------------------------------------------------
    vec3 direct = vec3(0.0);
    float shadow = 1.0;
    if (uSunDir.w > 0.5) {
        vec3 L = uSunDir.xyz;
        shadow = sunShadow(P, Ng);
        direct += evaluateLight(N, V, L, uSunColor.rgb * shadow, albedo, metallic, a, F0, specOn);
        if (uChannels.w == SHADING_FOLIAGE)   // thin leaves transmit light (back-lit glow)
            direct += albedo * uSunColor.rgb * shadow * max(dot(-N, L), 0.0) * 0.45 / PI;
    }
    for (int i = 0; i < uLightCount.x; ++i) {
        vec3 Lv = uLightPos[i].xyz - P;
        float d2 = dot(Lv, Lv);
        float range = uLightPos[i].w;
        if (d2 > range * range) continue;
        vec3 L = Lv * inversesqrt(d2);
        // inverse-square falloff windowed to reach exactly 0 at 'range' (Karis 2013)
        float win = clamp(1.0 - (d2 * d2) / (range * range * range * range), 0.0, 1.0);
        float atten = win * win / max(d2, 0.01);
        if (uLightSpot[i].w > -1.5)
            atten *= smoothstep(uLightSpot[i].w, uLightSpot2[i].x, dot(-L, uLightSpot[i].xyz));
        if (atten <= 0.0) continue;
        direct += evaluateLight(N, V, L, uLightColor[i].rgb * atten, albedo, metallic, a, F0, specOn);
    }

    // ---- indirect light (image-based lighting) -----------------------------------
    float ssao = 1.0;
    if (uFeatures.y > 0.5 && uFeatures2.w < 0.5) ssao = texture(uSSAO, gl_FragCoord.xy * uScreen.zw).r;
    float ao = matAO * ssao;

    vec3 ambient;
    vec3 diffuseIBL = vec3(0.0), specularIBL = vec3(0.0);
    vec3 F = F_SchlickRoughness(NdotV, F0, roughness);
    vec3 kd = (vec3(1.0) - F) * (1.0 - metallic);
    if (uFeatures.w > 0.5) {
        vec3 R = reflect(-V, N);
        float w0 = probeWeight(0, P), w1 = probeWeight(1, P);
        float wSky = clamp(1.0 - w0 - w1, 0.0, 1.0);
        vec3 irr = texture(uSkyIrradiance, N).rgb * uExtra.x * wSky;
        float lodSky = roughness * uSkyRot.w;
        vec3 pre = textureLod(uSkyPrefilter, R, lodSky).rgb * uExtra.x * wSky;
        if (w0 > 0.0) {
            irr += texture(uProbe0Irradiance, N).rgb * uProbeMax[0].w * w0;
            vec3 Rp = normalize(mix(boxProject(0, P, R), R, roughness * roughness));
            pre += textureLod(uProbe0Prefilter, Rp, roughness * uProbeCenter[0].w).rgb * uProbeMax[0].w * w0;
        }
        if (w1 > 0.0) {
            irr += texture(uProbe1Irradiance, N).rgb * uProbeMax[1].w * w1;
            vec3 Rp = normalize(mix(boxProject(1, P, R), R, roughness * roughness));
            pre += textureLod(uProbe1Prefilter, Rp, roughness * uProbeCenter[1].w).rgb * uProbeMax[1].w * w1;
        }
        // split-sum approximation (Karis 2013): prefiltered radiance * (F0 * A + B)
        vec2 brdf = texture(uBrdfLUT, vec2(NdotV, roughness)).rg;
        diffuseIBL = kd * albedo * irr;
        specularIBL = pre * (F * brdf.x + brdf.y) * specOn;
        ambient = diffuseIBL * multiBounceAO(ao, albedo) + specularIBL * specularOcclusion(NdotV, ao, roughness);
    } else {
        ambient = kd * albedo * uSkyTint.w * ao;   // flat ambient (comparison mode)
    }

    vec3 emissive = uEmissive * texture(uEmissiveMap, uv).rgb * uExtra.y;
    vec3 color = direct + ambient + emissive;

    // ---- glass: premultiplied alpha -> reflection added, background attenuated ---
    float alpha = 1.0;
    if (uModes.x == 2) {
        float Fg = F.r;
        color = specularIBL + emissive;   // glass has no diffuse term: light is reflected or transmitted
        if (uSunDir.w > 0.5) {   // sun glint on glass
            vec3 H = normalize(V + uSunDir.xyz);
            float NdotL = max(dot(N, uSunDir.xyz), 0.0);
            color += D_GGX(max(dot(N, H), 0.0), a) * V_SmithGGXCorrelated(NdotV, NdotL, a) *
                     F_Schlick(max(dot(V, H), 0.0), F0) * uSunColor.rgb * NdotL * shadow;
        }
        alpha = 1.0 - (1.0 - Fg) * uTransmission;
    }

    // ---- exterior aerial perspective ----------------------------------------------
    float dist = length(uCamPos.xyz - P);
    if (uFeatures2.z > 0.0) {
        float fog = 1.0 - exp(-uFeatures2.z * max(dist - uFogColor.w, 0.0));
        color = mix(color, uFogColor.rgb * alpha, fog);
    }

    // ---- debug views (bypass tone mapping, see Renderer::DebugView) -----------------
    int dbg = int(uFeatures2.x + 0.5);
    if (dbg == 1) color = albedo;
    else if (dbg == 2) color = N * 0.5 + 0.5;
    else if (dbg == 3) color = vec3(roughness);
    else if (dbg == 4) color = vec3(metallic);
    else if (dbg == 5) color = vec3(ao);
    else if (dbg == 6) color = direct;
    else if (dbg == 7) color = ambient;
    else if (dbg == 8) color = vec3(shadow);

    outColor = vec4(color, alpha);
}
