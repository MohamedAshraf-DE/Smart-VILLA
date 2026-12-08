// Cook-Torrance microfacet BRDF (the same model used by UE4, Frostbite, Unity HDRP):
//
//   f(l,v) = kd * albedo / PI  +  D(h) * V(l,v) * F(v,h)
//
//   D : GGX / Trowbridge-Reitz normal distribution - how many microfacets face h
//   V : height-correlated Smith visibility = G / (4 (n.l)(n.v))  - microfacet self-shadowing
//   F : Schlick Fresnel - reflectance rises towards grazing angles
//   kd = (1 - F) * (1 - metallic): energy not reflected specularly is diffused (metals have none)
//
// alpha = roughness^2 (perceptual -> linear roughness remapping, Burley 2012).

float D_GGX(float NdotH, float a) {
    float a2 = a * a;
    float d = (NdotH * a2 - NdotH) * NdotH + 1.0;
    return a2 / (PI * d * d + 1e-7);
}

float V_SmithGGXCorrelated(float NdotV, float NdotL, float a) {
    float a2 = a * a;
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-6);
}

vec3 F_Schlick(float u, vec3 F0) {
    float f = pow(max(1.0 - u, 0.0), 5.0);   // max(): u can exceed 1 by rounding; pow(<0) is NaN
    return F0 + (vec3(1.0) - F0) * f;
}

// Fresnel for image-based lighting: roughness limits the grazing-angle boost (Lagarde)
vec3 F_SchlickRoughness(float NdotV, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(max(1.0 - NdotV, 0.0), 5.0);
}

// Direct lighting for one light with incoming direction L and radiance 'radiance'.
vec3 evaluateLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float a, vec3 F0,
                   float specularOn) {
    vec3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    vec3  F = F_Schlick(VdotH, F0);
    vec3  spec = D_GGX(NdotH, a) * V_SmithGGXCorrelated(NdotV, NdotL, a) * F;
    vec3  kd = (vec3(1.0) - F) * (1.0 - metallic);
    return (kd * albedo / PI + spec * specularOn) * radiance * NdotL;
}

// Multi-bounce ambient occlusion (Jimenez et al. 2016): bright surfaces inter-reflect,
// so their occlusion is less dark than the raw visibility term.
vec3 multiBounceAO(float visibility, vec3 albedo) {
    vec3 a = 2.0404 * albedo - 0.3324;
    vec3 b = -4.7951 * albedo + 0.6417;
    vec3 c = 2.7552 * albedo + 0.6903;
    return max(vec3(visibility), ((visibility * a + b) * visibility + c) * visibility);
}

// Specular occlusion from ambient occlusion (Lagarde & de Rousiers 2014)
float specularOcclusion(float NdotV, float ao, float roughness) {
    return clamp(pow(NdotV + ao, exp2(-16.0 * roughness - 1.0)) - 1.0 + ao, 0.0, 1.0);
}

// ---------------------------------------------------------------------------------
// Extra lobes used by specific materials
// ---------------------------------------------------------------------------------
// Sheen (fabric / velvet): Charlie distribution (Estevez & Kulla 2017) with the
// Neubelt visibility approximation. Gives the soft rim highlight of upholstery.
float D_Charlie(float NdotH, float sheenRoughness) {
    float a = max(sheenRoughness * sheenRoughness, 0.0078125);
    float invA = 1.0 / a;
    float sin2h = max(1.0 - NdotH * NdotH, 0.0078125);
    return (2.0 + invA) * pow(sin2h, invA * 0.5) / (2.0 * PI);
}
float V_Neubelt(float NdotV, float NdotL) {
    return clamp(1.0 / (4.0 * (NdotL + NdotV - NdotL * NdotV)), 0.0, 1.0);
}

struct SurfaceExtra {
    float clearcoat, clearcoatA;   // clear lacquer layer on top (car paint)
    vec3  sheenColor;
    float sheenRoughness;
};

// Base BRDF + optional clear-coat and sheen lobes for one light.
vec3 evaluateLightEx(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float a, vec3 F0,
                     float specularOn, SurfaceExtra ex) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    vec3 base = evaluateLight(N, V, L, radiance, albedo, metallic, a, F0, specularOn);
    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    if (ex.sheenRoughness > 0.0) {
        base += ex.sheenColor * D_Charlie(NdotH, ex.sheenRoughness) * V_Neubelt(NdotV, NdotL) * radiance * NdotL * specularOn;
    }
    if (ex.clearcoat > 0.0) {
        float Fc = F_Schlick(max(dot(V, H), 0.0), vec3(0.04)).r * ex.clearcoat;
        float coat = D_GGX(NdotH, ex.clearcoatA) * V_SmithGGXCorrelated(NdotV, NdotL, ex.clearcoatA) * Fc;
        base = base * (1.0 - Fc) + coat * radiance * NdotL * specularOn;
    }
    return base;
}
