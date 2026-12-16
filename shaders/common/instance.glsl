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

uniform vec4 uWind2;       // Phase 9: x branch swing (rad), y twig flutter (rad), z mode (0 no data, 1 tree, 2 clumps), w answer to wakes

// Phase 9: hierarchical wind. The plants carry the hierarchy in their vertices, after Unreal's
// Pivot Painter 2 (pivot of the branch, branch id, distance from the twig's attachment; built by
// world/scripts/p9), so every level turns about its real joint and stays connected:
//   field    gusts are a noise field travelling with the wind; direction and strength vary slowly
//            over time (Renderer: uWindState) and from place to place, so a gust visibly crosses
//            the forest and reaches one side of a crown before the other
//   trunk    bends quadratically with height, slower for taller trees; keeps its length
//   branch   turns about its pivot: pressed downwind by the gust, swinging at its own frequency;
//            carried along by the trunk's bend at the height of the pivot
//   twig     turns about its attachment, coherent over the twig, so no card bends against itself
//   clumps   ferns, grass and shrubs bend about their own root in a circular arc
//   wakes    a passing vehicle pushes low plants aside and drags the air around the branches;
//            both swing back to rest (Application: VegetationWake)
// Detail fades with distance (twigs 30-60 m, branches 55-85 m: before the impostors take over).
// Everything is a function of the rest pose and the given state, so last frame's pose can be
// evaluated exactly for the motion vectors. Meshes without branch data keep the Phase 8.1
// approximation, in the same wind field.
uniform vec4 uWindState, uWindStatePrev;   // xy direction * strength, zw distance travelled by the gusts (m)
uniform vec4 uFeet, uFeetPrev;             // xyz, radius
uniform vec4 uWake[8], uWakePrev[8];       // path of the vehicle: xyz, push strength
uniform vec4 uDraft, uDraftPrev;           // xz airflow along the vehicle

#ifdef MAX_PROBES   // needs the frame constants (the shadow pass has none, and no wind)
struct WindState { vec4 field; vec4 feet; vec4 wake[8]; vec4 draft; float time; float amount; };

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
// wind vector at a place (xz, 1 = a normal breeze)
vec2 windAt(vec2 xz, WindState w) {
    float g = windNoise(vec3((xz - w.field.zw) / 38.0, w.time * 0.04));
    float g2 = windNoise(vec3((xz - w.field.zw * 1.25) / 13.0, 7.0 + w.time * 0.09));
    float turn = (windNoise(vec3((xz - w.field.zw * 0.6) / 70.0, 31.0)) - 0.5) * 0.9;
    vec2 d = w.field.xy * (0.42 + 0.85 * g * g + 0.45 * g2 * g);
    float c = cos(turn), s = sin(turn);
    return vec2(c * d.x - s * d.y, s * d.x + c * d.y);
}
vec3 turnAbout(vec3 v, vec3 axis, float ang) {   // Rodrigues; axis normalised
    float c = cos(ang), s = sin(ang);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}
// What the vehicle and the walker do to a low plant at p: xy push direction * strength
vec2 wakePush(vec3 p, WindState w) {
    vec2 push = vec2(0.0);
    if (w.feet.w > 0.0) {
        vec2 d = p.xz - w.feet.xz;
        float l = length(d) + 1e-3;
        push += d / l * (1.0 - smoothstep(w.feet.w * 0.35, w.feet.w * 1.3, l)) * (1.0 - smoothstep(0.5, 1.4, abs(p.y - w.feet.y))) * 1.1;
    }
    vec2 c = p.xz - w.wake[0].xz;
    if (dot(c, c) > 6400.0) return push;
    float best = 1e9, str = 0.0;
    vec2 away = vec2(0.0), along = vec2(0.0);
    for (int i = 0; i < 7; ++i) {
        vec2 a = w.wake[i].xz, ab = w.wake[i + 1].xz - a;
        float t = clamp(dot(p.xz - a, ab) / max(dot(ab, ab), 1e-4), 0.0, 1.0);
        vec2 d = p.xz - (a + ab * t);
        float q = dot(d, d);
        if (q < best) { best = q; away = d; along = -ab; str = mix(w.wake[i].w, w.wake[i + 1].w, t); }
    }
    float l = sqrt(best) + 1e-3;
    float k = (1.0 - smoothstep(1.2, 4.2, l)) * (1.0 - smoothstep(0.8, 2.5, abs(p.y - w.wake[0].y)));
    return push + (away / l * 0.65 + along / max(length(along), 1e-3) * 0.55) * str * k;
}

vec3 applyWind(vec3 world, vec3 origin, vec3 normal, vec4 branch, float hinge, WindState w, float treeScale) {
    if ((uWind.x <= 0.0 && uWind.y <= 0.0 && uWind2.z <= 0.0) || w.amount <= 0.0) return world;
    vec3 rest = world;
    float dist = distance(uCamPos.xyz, origin);
    float id = windHash(floor(origin * 7.0));

    if (uWind2.z > 1.5) {   // ---- ground cover: a clump bends about its root --------------------
        float fade = 1.0 - smoothstep(28.0, 46.0, dist);
        if (fade <= 0.0) return world;
        vec3 arm = rest - branch.xyz;
        float ph = (id + branch.w) * 6.2831853;
        vec2 wv = windAt(branch.xz, w);
        float f = 2.6 + 1.5 * branch.w;
        float osc = 0.62 + 0.30 * sin(w.time * f + ph) + 0.14 * sin(w.time * f * 2.3 + ph * 1.7);
        vec2 lean = wv * uWind2.x * osc + vec2(-wv.y, wv.x) * uWind2.x * 0.35 * sin(w.time * f * 0.83 + ph * 2.1);
        lean += wakePush(branch.xyz, w) * uWind2.w;
        lean *= w.amount * fade;
        float a = length(lean);
        if (a < 1e-4) return world;
        vec2 d = lean / a;
        float along = clamp(hinge / max(uWind.z, 0.05), 0.0, 1.2);        // tip leans, root stays
        float ang = min(a, 1.25) * along;
        world = branch.xyz + turnAbout(arm, vec3(d.y, 0.0, -d.x), ang);
        world += normal * sin(w.time * 7.0 + ph * 3.0 + dot(rest, vec3(2.1, 1.3, 1.7))) * uWind2.y * along * length(wv) * w.amount * fade;
        return world;
    }

    vec3 rel = rest - origin;
    float height = uWind.z * treeScale;
    vec2 wv = windAt(origin.xz, w);
    float ph = id * 6.2831853 * uWind.w;
    float f = 6.0 / sqrt(height + 2.0);    // rad/s: a 14 m tree ~0.24 Hz, a shrub ~0.5 Hz
    bool data = uWind2.z > 0.5;
    bool onBranch = data && branch.w >= 0.0;
    // trunk: a lean downwind that breathes with the gusts, plus a smaller cross-wind sway. A branch
    // is carried by the trunk at the height of its own pivot.
    float hy = onBranch ? branch.y - origin.y : rel.y;
    float h = clamp(hy / max(height, 0.1), 0.0, 1.5);
    float along = 0.55 + 0.45 * sin(w.time * f + ph);
    float across = (sin(w.time * f * 1.37 + ph * 1.9) * 0.7 + sin(w.time * f * 2.9 + ph * 0.6) * 0.3) * 0.3;
    vec2 bend = (wv * along + vec2(-wv.y, wv.x) * across) * uWind.x * w.amount * treeScale * h * h;
    vec3 carry = vec3(bend.x, -0.5 * dot(bend, bend) / max(hy, 0.5), bend.y);   // the bent stem keeps its length

    if (data) {
        if (!onBranch) return world + carry;
        float bFade = 1.0 - smoothstep(55.0, 85.0, dist);
        if (bFade > 0.0) {
            float bh = branch.w * 6.2831853;
            vec2 bv = windAt(branch.xz, w);
            vec2 air = vec2(0.0);
            vec2 wd = branch.xz - w.wake[0].xz;                            // airflow of a vehicle going by
            float near = 1.0 - smoothstep(3.0, 11.0, length(wd));
            if (near > 0.0) air = w.draft.xz * near * (1.0 - smoothstep(2.5, 7.0, branch.y - w.wake[0].y)) * uWind2.w;
            bv += air;
            float power = length(bv);
            vec3 arm = rest - branch.xyz;
            float len = length(arm);
            // a twig turns first, about its attachment
            float tFade = 1.0 - smoothstep(30.0, 60.0, dist);
            if (tFade > 0.0 && hinge > 0.0) {
                float lp = windNoise(rest * 0.9 + 13.0) * 6.2831853 + bh * 3.0;
                float tw = sin(w.time * 5.3 + lp) * 0.65 + sin(w.time * 8.7 + lp * 1.7) * 0.35;
                vec3 tn = vec3(0.35 * sin(lp), 1.0, 0.35 * cos(lp));       // mostly up and down
                arm += (tn * tw + vec3(bv.x, -0.25, bv.y) * 0.5) * hinge * uWind2.y * min(power, 2.5) * w.amount * tFade;
            }
            // then the whole branch about its pivot: pressed downwind and nodding at its own rate
            float fb = (1.5 + 1.1 * branch.w) * (1.0 + 2.0 / (height + 2.0));
            float s1 = sin(w.time * fb + bh), s2 = sin(w.time * fb * 1.83 + bh * 2.3), s3 = sin(w.time * fb * 0.61 + bh * 1.3);
            float flexible = 0.45 + 0.55 * clamp(len / 2.0, 0.0, 1.0);     // stiffer at the joint
            float amp = uWind2.x * w.amount * bFade * flexible;
            vec3 press = cross(normalize(arm + vec3(0.0, 1e-4, 0.0)), vec3(bv.x, 0.0, bv.y));   // axis and lever of the wind's push
            float pl = length(press);
            if (pl > 1e-4) arm = turnAbout(arm, press / pl, pl * amp * (0.55 + 0.45 * s3));
            vec2 o = arm.xz / max(length(arm.xz), 1e-3);
            arm = turnAbout(arm, vec3(-o.y, 0.0, o.x), amp * power * (0.62 * s1 + 0.25 * s2));   // nod
            arm = turnAbout(arm, vec3(0.0, 1.0, 0.0), amp * power * 0.35 * s2);                  // sideways
            world = branch.xyz + arm;
        }
        return world + carry;
    }

    // ---- no branch data: phases are smooth functions of the rest position (Phase 8.1) ---------
    world += carry;
    float gust = length(wv);
    vec2 dir = wv / max(gust, 1e-3);
    float r = length(rel.xz);
    float bw = clamp(r / max(height * 0.3, 0.2), 0.0, 1.0) * min(h, 1.0);
    float bph = windNoise(rest * 0.35) * 6.2831853;
    float b = (sin(w.time * f * 2.3 + bph) * 0.75 + sin(w.time * f * 4.1 + bph * 1.6) * 0.25) * gust * bw;
    world.y += b * uWind.x * w.amount * 0.30;
    world.xz += dir * b * uWind.x * w.amount * 0.18;
    if (uWind.y == 0.0) return world;
    float lph = windNoise(rest * 0.7 + 13.0) * 6.2831853;
    float fl = sin(w.time * 9.0 + lph + (gust - 1.0) * 2.0);
    world += normal * fl * uWind.y * w.amount * min(h, 1.0) * gust;
    return world;
}
#endif
