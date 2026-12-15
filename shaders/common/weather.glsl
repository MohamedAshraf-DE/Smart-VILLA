// Phase 7: rain. The cover map is a top-down orthographic depth image of the static scene
// (roofs, ceilings, balconies, trees, terrain), rendered once when it first rains: a point
// is under the open sky when nothing static lies above it, i.e. when its own depth in that
// view is not behind the stored (topmost) surface. Used by the drops (no rain indoors or in
// the garage), the wet-surface shading (only exposed surfaces get wet) and the ripples.
layout(binding = 24) uniform sampler2D uRainMap;

// 1 = open sky above P, 0 = covered; soft over a few centimetres (4 taps, ~6 cm texels)
float rainExposure(vec3 P) {
    if (uWeather.z < 0.5) return 1.0;
    vec4 c = uRainViewProj * vec4(P, 1.0);
    vec2 uv = c.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 1.0;
    float d = c.z * 0.5 + 0.5;
    float bias = 0.06 / uWeather2.w;   // 6 cm: a surface is never covered by itself
    vec2 px = 0.5 / vec2(textureSize(uRainMap, 0));
    float e = 0.0;
    e += step(d - bias, texture(uRainMap, uv + vec2(-px.x, -px.y)).r);
    e += step(d - bias, texture(uRainMap, uv + vec2( px.x, -px.y)).r);
    e += step(d - bias, texture(uRainMap, uv + vec2(-px.x,  px.y)).r);
    e += step(d - bias, texture(uRainMap, uv + vec2( px.x,  px.y)).r);
    return e * 0.25;
}

// The car is not in the cover map (it moves): its body box keeps drops out, and its cabin
// (below the roof, between the pillars; Phase 8: out to the door cards and, below the
// windscreen, forward over the dashboard) stays dry
bool inCarBody(vec3 p) {
    if (uCarInfo.x < 0.5) return false;
    vec3 l = (uCarFrame * vec4(p, 1.0)).xyz;
    return abs(l.x) < 1.0 && l.y > -0.1 && l.y < 1.45 && abs(l.z) < 2.55;
}
bool inCarCabin(vec3 p) {
    if (uCarInfo.x < 0.5) return false;
    vec3 l = (uCarFrame * vec4(p, 1.0)).xyz;
    return abs(l.x) < (l.y < 0.99 ? 0.87 : 0.70) && l.y > 0.2 && l.y < 1.30 && l.z > -1.25 && l.z < (l.y < 0.99 ? 1.08 : 0.95);
}

float wHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Expanding rings where drops land (slope of the water film, xz). Two staggered layers of
// 25 cm cells, each with one drop per ~1.1 s at a random point and phase; a ring is a
// short damped wave train travelling outwards at ~0.4 m/s that fades as it spreads.
// px = pixel footprint (m): rings smaller than a few pixels fade out instead of aliasing.
vec2 rainRipples(vec2 p, float t, float px) {
    float keep = 1.0 - smoothstep(0.004, 0.011, px);   // within ~4-6 m only (no sparkle further away)
    if (keep <= 0.0) return vec2(0.0);
    vec2 g = vec2(0.0);
    for (int k = 0; k < 2; ++k) {
        vec2 q = p * 4.0 + float(k) * vec2(0.37, 0.71);
        vec2 cell = floor(q), f = fract(q) - 0.5;
        float h = wHash(cell + float(k) * 17.0);
        float ph = fract(t * 0.9 + h);
        vec2 c = (vec2(wHash(cell + 3.1), wHash(cell + 7.7)) - 0.5) * 0.5;
        vec2 d = f - c;
        float r = length(d), R = ph * 0.45;
        float ring = sin((r - R) * 42.0) * smoothstep(0.1, 0.0, abs(r - R)) * (1.0 - ph) * (1.0 - ph);
        g += d / max(r, 1e-3) * ring;
    }
    return g * keep;
}
