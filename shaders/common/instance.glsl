// Per-instance transforms. Every draw call reads its object matrices from this storage
// buffer at index uInstanceBase + gl_InstanceID, so identical objects (plants, bollards,
// chairs, paving) are drawn with ONE instanced call (glDrawElementsInstanced).
struct InstanceData {
    mat4 model;        // object -> world (hierarchical transform, see SceneNode)
    mat4 normalMat;    // inverse-transpose of the 3x3 part (keeps normals perpendicular under non-uniform scale)
};
layout(std430, binding = 0) readonly buffer InstanceBuffer { InstanceData uInstances[]; };
uniform int  uInstanceBase;
uniform vec4 uWind;   // x sway amplitude at the top (m), y leaf flutter (m), z plant height (m), w phase scale
uniform vec2 uWindScale;   // Phase 8.3: global wind amount 0..1 (x this frame, y the previous frame; J toggles)

// Phase 8.1: procedural wind, hierarchical and spatially coherent (after GPU Gems 3 ch. 6,
// Zioma: trunk sway + branch motion + leaves, stateless, per vertex; and SlowTree's rule that
// a leaf card moves as one piece). Plants carry no branch data, so the branch and leaf phases
// are smooth functions of the rest position: points of one branch (one card) share a phase,
// distant branches do not. The earlier version gave every vertex its own flutter phase
// (4 rad/m), so each leaf card bent against itself every frame: the trees looked like they shook.
//   gusts   a noise field travelling downwind across the forest (~40 m patches), stronger in rain
//   trunk   bends quadratically with height, along and across the wind; tall trees are slower
//   branch  up-down and downwind motion growing with the distance from the trunk axis
//   leaves  small flutter along the card normal, coherent over a card
float windHash(vec3 p) {
    p = fract(p * 0.3183099 + vec3(0.71, 0.113, 0.419));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float windNoise(vec3 x) {   // value noise, 0..1
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(windHash(i), windHash(i + vec3(1, 0, 0)), f.x), mix(windHash(i + vec3(0, 1, 0)), windHash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(windHash(i + vec3(0, 0, 1)), windHash(i + vec3(1, 0, 1)), f.x), mix(windHash(i + vec3(0, 1, 1)), windHash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
vec3 applyWind(vec3 world, vec3 origin, vec3 normal, float time, float treeScale, float amount) {
    if ((uWind.x <= 0.0 && uWind.y <= 0.0) || amount <= 0.0) return world;
    const vec2 dir = vec2(0.8, 0.6);
    const vec2 perp = vec2(-0.6, 0.8);
    vec3 rest = world;
    vec3 rel = rest - origin;
    float height = uWind.z * treeScale;
    float h = clamp(rel.y / max(height, 0.1), 0.0, 1.5);
#ifdef MAX_PROBES   // frame constants included (the shadow pass has no weather and no wind)
    float storm = 1.0 + 1.3 * uWeather.x;   // a rain front brings wind
#else
    float storm = 1.0;
#endif
    float gust = (0.55 + 0.9 * windNoise(vec3((origin.xz - dir * time * 6.0) / 38.0, time * 0.04))) * storm;
    float f = 6.0 / sqrt(height + 2.0);    // rad/s: a 14 m tree ~0.24 Hz, a shrub ~0.5 Hz
    float ph = windHash(floor(origin * 7.0)) * 6.2831853 * uWind.w;
    // trunk: a lean downwind that breathes with the gusts, plus a smaller cross-wind sway
    float along = (0.55 + 0.45 * sin(time * f + ph)) * gust;
    float across = (sin(time * f * 1.37 + ph * 1.9) * 0.7 + sin(time * f * 2.9 + ph * 0.6) * 0.3) * 0.3 * gust;
    vec2 bend = (dir * along + perp * across) * uWind.x * amount * treeScale * h * h;
    world.xz += bend;
    world.y -= 0.5 * dot(bend, bend) / max(rel.y, 0.5);   // the bent stem keeps its length
    // branches: tips move more than the parts near the trunk
    float r = length(rel.xz);
    float bw = clamp(r / max(height * 0.3, 0.2), 0.0, 1.0) * min(h, 1.0);
    float bph = windNoise(rest * 0.35) * 6.2831853;
    float b = (sin(time * f * 2.3 + bph) * 0.75 + sin(time * f * 4.1 + bph * 1.6) * 0.25) * gust * bw;
    world.y += b * uWind.x * amount * 0.30;
    world.xz += dir * b * uWind.x * amount * 0.18;
    // Gusts modulate phase by a bounded amount. Multiplying a changing
    // frequency by absolute time made flutter accelerate with session age.
    if (uWind.y == 0.0) return world;
    float lph = windNoise(rest * 0.7 + 13.0) * 6.2831853;
    float fl = sin(time * 9.0 + lph + (gust - 1.0) * 2.0);
    world += normal * fl * uWind.y * amount * min(h, 1.0) * gust;
    return world;
}
