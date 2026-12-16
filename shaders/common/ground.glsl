// Phase 9: mountain ground from six scans (world/scripts/p9/build_ground.py), blended by their height
// maps: litter settles between the stones, moss sits on top of them, instead of a transparent cross-fade.
//   0 needle litter, 1 moss and twigs, 2 maple leaves, 3 earth and stones, 4 lichened rock, 5 short grass
// What grows where comes from the planted forest itself (uGroundSite): canopy cover, fallen leaves, grass,
// road shoulder. Steep cuts are projected from the side, so nothing is stretched down the slope.
layout(binding = 26) uniform sampler2DArray uGroundAH;   // rgb albedo, a height
layout(binding = 27) uniform sampler2DArray uGroundN;    // xy normal
layout(binding = 31) uniform sampler2D uGroundSite;      // r canopy, g maple leaves, b grass, a shoulder
const vec4 GROUND_RECT = vec4(-1240.0, -1700.0, 1980.0, 1660.0);   // x0, z0, width, depth (m) of uGroundSite
const float GROUND_SIZE[6] = float[6](2.3, 2.6, 1.9, 2.8, 3.6, 1.7);   // metres per tile

struct Ground { vec3 albedo; vec3 normal; float rough; float occlusion; };

// One projection of one layer. Two copies of the scan at shifted places, chosen by slow noise: no visible tiling.
void groundTap(vec2 uv, int layer, float pick, vec2 dx, vec2 dy, out vec4 ah, out vec2 n) {
    float i = floor(pick), f = smoothstep(0.25, 0.75, pick - i);
    vec2 oa = sin(vec2(3.0, 7.0) * (i + 1.0)), ob = sin(vec2(3.0, 7.0) * (i + 2.0));
    vec4 a = textureGrad(uGroundAH, vec3(uv + oa, layer), dx, dy), b = textureGrad(uGroundAH, vec3(uv + ob, layer), dx, dy);
    f = clamp(f + (b.a - a.a) * 0.5 * (1.0 - abs(2.0 * f - 1.0)), 0.0, 1.0);
    ah = mix(a, b, f);
    n = mix(textureGrad(uGroundN, vec3(uv + oa, layer), dx, dy).rg, textureGrad(uGroundN, vec3(uv + ob, layer), dx, dy).rg, f) * 2.0 - 1.0;
}

Ground mountainGround(vec3 P, vec3 Ng, float dist, float open) {
    float slope = 1.0 - Ng.y;
    float big = valueNoise(P.xz * 0.037 + 5.0), mid = valueNoise(P.xz * 0.21 + 2.0), small = valueNoise(P.xz * 1.1 + 8.0);
    vec2 suv = (P.xz - GROUND_RECT.xy) / GROUND_RECT.zw;
    vec4 site = vec4(0.65, 0.1, 0.25, 0.0);                        // beyond the planted area: forest
    vec2 e = smoothstep(vec2(0.0), vec2(0.03), suv) * (1.0 - smoothstep(vec2(0.97), vec2(1.0), suv));
    site = mix(site, texture(uGroundSite, suv), e.x * e.y);

    site.b = max(site.b, open * (0.55 + 0.45 * mid));
    site.r *= 1.0 - open;

    // wants: what could lie here, before the height maps decide
    float w[6];
    float steep = smoothstep(0.16, 0.40, slope + (mid - 0.5) * 0.16 + (small - 0.5) * 0.06);
    float cliff = smoothstep(0.44, 0.62, slope + (mid - 0.5) * 0.14);
    w[0] = (0.30 + 0.75 * site.r) * (1.0 - 0.75 * steep);
    w[1] = (0.22 + 0.75 * smoothstep(0.35, 0.75, big) + 0.3 * site.b) * (1.0 - 0.45 * steep);
    w[2] = site.g * (0.5 + 0.9 * smoothstep(0.3, 0.7, mid)) * (1.0 - 0.55 * steep);
    w[3] = 0.10 + 0.95 * steep + 1.1 * site.a * (0.5 + small);
    w[4] = cliff * 1.5;
    w[5] = site.b * (0.45 + 0.8 * smoothstep(0.35, 0.65, small * 0.5 + mid * 0.5)) * (1.0 - 0.7 * steep) * (1.0 - 0.6 * site.a);

    // projections: from above, and from the two sides where the ground stands up
    vec3 pw = pow(abs(Ng), vec3(5.0));
    pw.y *= 1.6;
    pw /= pw.x + pw.y + pw.z;
    vec3 dPx = dFdx(P), dPy = dFdy(P);
    float pick = valueNoise(P.xz * 0.33 + P.y * 0.2) * 7.0;

    float best = 0.0;
    vec4 ah[6];
    vec3 nr[6];
    float hs[6];
    for (int i = 0; i < 6; ++i) {
        hs[i] = 0.0;
        if (w[i] < 0.06) continue;
        float s = 1.0 / GROUND_SIZE[i];
        ah[i] = vec4(0.0);
        nr[i] = vec3(0.0);
        vec4 a; vec2 n;
        // normals: tangent-space slopes added to the surface normal in world axes (no tangents needed)
        if (pw.y > 0.04) { groundTap(vec2(P.x, -P.z) * s, i, pick, vec2(dPx.x, -dPx.z) * s, vec2(dPy.x, -dPy.z) * s, a, n); ah[i] += a * pw.y; nr[i] += vec3(n.x, 0.0, -n.y) * pw.y; }
        if (pw.x > 0.04) { groundTap(vec2(P.z, P.y) * s, i, pick, dPx.zy * s, dPy.zy * s, a, n); ah[i] += a * pw.x; nr[i] += vec3(0.0, n.y, n.x) * pw.x; }
        if (pw.z > 0.04) { groundTap(vec2(P.x, P.y) * s, i, pick, dPx.xy * s, dPy.xy * s, a, n); ah[i] += a * pw.z; nr[i] += vec3(n.x, n.y, 0.0) * pw.z; }
        hs[i] = w[i] + (ah[i].a - 0.5) * 0.75;
        best = max(best, hs[i]);
    }
    float depth = mix(0.14, 0.5, smoothstep(25.0, 120.0, dist)), sum = 0.0;   // sharp borders near, soft far (stable)
    Ground g;
    g.albedo = vec3(0.0);
    float h = 0.0;
    vec3 dn = vec3(0.0);
    for (int i = 0; i < 6; ++i) {
        if (w[i] < 0.06) continue;
        float k = max(hs[i] - best + depth, 0.0);
        sum += k;
        g.albedo += ah[i].rgb * k;
        dn += nr[i] * k;
        h += ah[i].a * k;
    }
    sum = max(sum, 1e-4);
    g.albedo /= sum;
    h /= sum;
    dn /= sum;
    // broad variation of damp and dry ground, the dark hollows of the scans
    g.albedo *= (0.72 + 0.56 * big) * (0.86 + 0.28 * mid);
    g.albedo = mix(g.albedo, g.albedo * vec3(0.72, 0.86, 0.58), smoothstep(0.45, 0.8, big) * 0.5 * (1.0 - cliff));   // green tinge of algae and moss
    // beyond the reach of the planted meshes the ground itself carries their pattern: dark tufts and
    // fern stands, straw-coloured grass, in clumps of half a metre to several metres
    float far = smoothstep(14.0, 42.0, dist) * (1.0 - steep * 0.8);
    float tuft = valueNoise(P.xz * 1.9 + 3.0) * 0.45 + valueNoise(P.xz * 0.72 + 17.0) * 0.55, stand = valueNoise(P.xz * 0.17 + 31.0);
    float herb = smoothstep(0.46, 0.66, tuft * 0.65 + stand * 0.35), straw = smoothstep(0.52, 0.74, (1.0 - tuft) * 0.5 + valueNoise(P.xz * 0.31 + 7.0) * 0.5) * (0.25 + 0.75 * site.b);
    g.albedo = mix(g.albedo, vec3(0.034, 0.050, 0.018) * (0.6 + 0.8 * tuft), herb * far * 0.85);
    g.albedo = mix(g.albedo, vec3(0.145, 0.118, 0.058), straw * far * 0.55);
    g.albedo *= mix(1.0, 0.80, site.b * (1.0 - 0.5 * steep));
    float t1 = valueNoise((P.xz + vec2(0.25, 0.0)) * 1.9 + 3.0) - valueNoise((P.xz - vec2(0.25, 0.0)) * 1.9 + 3.0), t2 = valueNoise((P.xz + vec2(0.0, 0.25)) * 1.9 + 3.0) - valueNoise((P.xz - vec2(0.0, 0.25)) * 1.9 + 3.0);
    dn += vec3(-t1, 0.0, -t2) * 0.9 * far * (1.0 - smoothstep(90.0, 260.0, dist));
    float relief = 1.0 - smoothstep(30.0, 140.0, dist) * 0.65;
    g.normal = normalize(Ng + dn * 1.15 * relief);
    g.rough = mix(0.96, 0.86, smoothstep(0.4, 0.9, h));
    g.occlusion = mix(0.55, 1.0, smoothstep(0.05, 0.6, h)) * mix(1.0, 0.52, site.r * (1.0 - 0.4 * steep));   // light lost under the canopy
    return g;
}
