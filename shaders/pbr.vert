// Scene vertex shader (main pass, probe capture and the depth/normal prepass).
#include "common/frame.glsl"
#include "common/instance.glsl"
#include "common/grass.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent;
layout(location = 4) in vec4 aBranch;   // Phase 9: branch pivot (object space), branch id (< 0: trunk)
layout(location = 5) in vec2 aTwig;     // metres from the twig's attachment, baked crown occlusion

// invariant: the depth-only pre-pass and the shading pass are different programs built
// from this same source; they must produce bit-identical depth for the LEQUAL test.
invariant gl_Position;
// Use the same arithmetic for both wind evaluations. Contraction differences
// in windHash can otherwise change the phase between identical poses.
precise gl_Position;

// Distance fade of small instanced plants (lawn grass): x start, y end (m); 0 = off.
// z: bend the normal towards +Y (0..1) so grass is shaded like the ground it grows from.
// w: 1 = procedural lawn blades (Phase 6, see common/grass.glsl), 2 = lawn ground (stripes)
uniform vec4 uFade;
uniform vec2 uForestTree;
out vec3 vCrown;   // relative height, stable tree-to-tree variation, baked crown occlusion

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec4 tangent;
    vec2 uv;
    vec3 restPos;   // position before the wind: shadow lookups (the cached shadow map does not sway)
} vs;
flat out float vLodFade;   // dithered LOD cross-fade code (common/lodfade.glsl)

#ifdef WRITE_MOTION
layout(std430, binding = 1) readonly buffer PreviousModels { mat4 previousModel[]; };
uniform float uPreviousTime;
precise out vec4 vPrevClip;
#endif

void main() {
    InstanceData inst = uInstances[uInstanceBase + gl_InstanceID];
    vCrown = vec3(0.0, 0.0, 1.0);
    vLodFade = inst.normalMat[3][3];
#ifdef WRITE_MOTION
    vPrevClip = vec4(0.0);   // lawn blades do not participate in this prepass
#endif
    if (uFade.w == 1.0) {   // ---- lawn blade (Phase 6) -------------------------------------
        vec3 root = (inst.model * vec4(aNormal.x, 0.0, aNormal.y, 1.0)).xyz;
        vec2 gm = grassMapAt(root.xz);
        root.y = gm.g;
        float d = distance(uCamPos.xyz, root);
        float keep = min(1.0, uGrassLod.x * uGrassLod.x / (d * d));            // ~constant blades per pixel
        float thin = 1.0 - keep;
        keep *= 1.0 - smoothstep(uGrassLod.y, uGrassLod.z, d);
        float s = smoothstep(aTangent.w, aTangent.w + 0.1, keep) * smoothstep(0.3, 0.7, gm.r);
        float hv = grassHash(root.xz * 3.7);
        float h = aTangent.x * s * (0.85 + 0.3 * hv);
        float w = aTangent.y * mix(1.0, uGrassLod.w, thin);
        float v = aUV.y;
        float time = uCamPos.w;
        float rest = 0.3 + 0.6 * fract(hv * 13.7);                              // blades splay from the crown
        vec3 face = normalize(mat3(inst.model) * vec3(cos(aTangent.z), 0.0, sin(aTangent.z)));   // blade's flat side (tile rotation applied)
        vec2 lean = face.xz * rest;                                             // a blade bends over its flat side
        lean += vec2(0.0, 0.34 * mowStripe(root.x));                           // mown direction
        vec2 wdir = vec2(0.8, 0.6);
        float g = grassNoise(root.xz * 0.11 - wdir * time * 1.9);               // gusts roll across the lawn
        float gust = 0.12 + 0.88 * g * g;
        float flutter = sin(time * 3.3 + hv * 6.2832 + dot(root.xz, vec2(0.9, 1.7)));
        lean += wdir * mix(0.22, gust * (0.5 + 0.15 * flutter), uWindScale.x);   // Phase 8.3: calm = a slight settled lean
        for (int i = 0; i < 4; ++i) {                                           // pushed aside by feet / wheels
            if (uGrassBend[i].w <= 0.0) continue;
            vec2 dd = root.xz - uGrassBend[i].xz;
            float dl = length(dd) + 1e-3;
            float k = (1.0 - smoothstep(uGrassBend[i].w * 0.4, uGrassBend[i].w, dl)) * (1.0 - smoothstep(0.4, 1.4, abs(root.y - uGrassBend[i].y)));
            lean += dd / dl * k * 1.4;
        }
        float a = length(lean);
        if (a > 1.4) { lean *= 1.4 / a; a = 1.4; }
        vec2 ld = a > 1e-4 ? lean / a : vec2(0.0, 1.0);
        float ang = a * v;
        float along = a > 1e-3 ? h * (1.0 - cos(ang)) / a : 0.0;
        float up = a > 1e-3 ? h * sin(ang) / a : h * v;
        vec3 sideV = vec3(-face.z, 0.0, face.x);
        float side = aUV.x - 0.5;
        vec3 world = root + vec3(ld.x * along, up, ld.y * along) + sideV * side * w * pow(max(1.0 - v, 0.0), 0.75);
        vec3 bendT = normalize(vec3(ld.x * sin(ang), cos(ang), ld.y * sin(ang)));   // along the blade
        vec3 n = normalize(cross(sideV, bendT));
        // show the face towards the viewer - decided once per blade (from its root), never per
        // vertex: opposite normals on one blade interpolate through zero (NaN after normalize)
        if (dot(cross(sideV, vec3(0.0, 1.0, 0.0)), uCamPos.xyz - root) < 0.0) n = -n;
        n = normalize(n + sideV * side * 0.9);                                  // rounded (V) cross-section
        n = normalize(mix(n, vec3(0.0, 1.0, 0.0), uFade.z));
        vs.worldPos = world;
        vs.restPos = world;
        vs.normal = n;
        vs.tangent = vec4(sideV, 1.0);
        vs.uv = vec2(aUV.x + 2.0 * floor(hv * 15.99), v);                     // integer part: per-blade random
        gl_Position = uViewProj * vec4(world, 1.0);
        return;
    }
    vec4 world = inst.model * vec4(aPosition, 1.0);
    vec3 n = normalize(mat3(inst.normalMat) * aNormal);
    if (uFade.z > 0.0) n = normalize(mix(n, vec3(0.0, 1.0, 0.0), uFade.z));
    vs.restPos = world.xyz;
    float treeScale = 1.0;
    if (uForestTree.x > 0.0) {
        treeScale = max(0.01, length(inst.model[1].xyz));
        vCrown.x = (world.y - inst.model[3].y) / (treeScale * uForestTree.x);
        vCrown.y = windHash(floor(inst.model[3].xyz * 2.0));
    }
    vCrown.z = aTwig.y;
    vec4 branch = vec4((inst.model * vec4(aBranch.xyz, 1.0)).xyz, aBranch.w);
    world.xyz = applyWind(world.xyz, inst.model[3].xyz, n, branch, aTwig.x * treeScale, WindState(uWindState, uFeet, uWake, uDraft, uCamPos.w, uWindScale.x), treeScale);
    if (uFade.y > 0.0) {   // shrink towards a point just below the ground: thins out smoothly
        vec3 o = inst.model[3].xyz;
        float f = 1.0 - smoothstep(uFade.x, uFade.y, distance(uCamPos.xyz, o));
        world.xyz = mix(o - vec3(0.0, 0.04, 0.0), world.xyz, f);
        vs.restPos = world.xyz;
    }
#ifdef WRITE_MOTION
    // Same local vertex, previous pose. Evaluate wind only for this single-sample
    // pass, leaving the MSAA depth and colour vertex programs identical.
    int i = int(inst.normalMat[3].x);
    mat4 model = inst.model;
    if (i >= 0) model = previousModel[i];
    vec4 oldBranch = vec4((model * vec4(aBranch.xyz, 1.0)).xyz, aBranch.w);
    vec3 old = applyWind((model * vec4(aPosition, 1.0)).xyz, model[3].xyz, n, oldBranch, aTwig.x * treeScale,
                         WindState(uWindStatePrev, uFeetPrev, uWakePrev, uDraftPrev, uPreviousTime, uWindScale.y), treeScale);
    vPrevClip = uPrevViewProj * vec4(old, 1.0);
#endif
    vs.worldPos = world.xyz;
    vs.normal   = n;
    vs.tangent  = vec4(normalize(mat3(inst.model) * aTangent.xyz), aTangent.w);
    vs.uv       = aUV;
    gl_Position = uViewProj * world;   // world -> view -> clip (perspective projection)
}
