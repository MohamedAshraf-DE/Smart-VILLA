// Phase 6 lawn grass, after GPU Gems 1 ch. 7 ("Rendering Countless Blades of Waving Grass"):
// a textured lawn everywhere, with real blades near the viewer whose density falls with
// distance, and wind that moves only the upper part of each blade.
//
// Blades come from a 2 x 2 m tile mesh (2,304 blades) instanced over the lawn with 90 deg
// rotations, in three levels of detail that hold the blades with r < 1, 0.5 and 0.2 (the
// tile's blades are sorted by r, so each level is a prefix of the full one). Each blade vertex carries its root (aNormal.xz), height / width / facing and a
// random number r in [0, 1) (aTangent); the vertex shader builds the blade:
//   ground   root.y = terrain height from uGrassMap.g; blades off the turf (uGrassMap.r) vanish
//   density  a blade is drawn while r < keep(d), keep = min(1, (d0 / d)^2): a blade's screen
//            area falls as 1 / d^2, so this keeps the number of blades per pixel about constant
//            (and the vertex work per pixel too); faded to 0 between the last two LOD radii.
//            Near the threshold a blade shrinks smoothly (no popping, no visible circle) and
//            blades widen as they thin, so the coverage stays even.
//   shape    the centre line is a circular arc of the blade's length bent by the lean angle
//            a (tip angle): x = h (1 - cos a v) / a, y = h sin(a v) / a  -> length preserved
//   lean     mowing direction of its stripe + travelling wind gusts + flutter + benders
//            (player, car axles) that push blades aside
// Maintained-lawn stripes: alternate 1.1 m bands are mown in opposite directions, so their
// blades lean +z / -z. Seen along the stripes, blades leaning away show their lit faces
// (lighter band) and blades leaning towards the viewer their shaded sides (darker band).
// The ground texture beyond the blades gets the same view-dependent shade (mowShade).

layout(binding = 22) uniform sampler2D uGrassMap;   // r: turf coverage 0..1, g: ground height (m)
uniform vec4 uGrassRect;      // x0, z0, 1 / width, 1 / depth (m) of the map
uniform vec4 uGrassLod;       // x full-density radius d0, y fade start, z fade end (m), w width gain when thinned
uniform vec4 uGrassBend[4];   // benders: xyz position, w radius (0 = unused)

float grassHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

float grassNoise(vec2 p) {   // value noise, 0..1
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(grassHash(i), grassHash(i + vec2(1, 0)), u.x), mix(grassHash(i + vec2(0, 1)), grassHash(i + vec2(1, 1)), u.x), u.y);
}

// +1 / -1 for the two mowing directions (soft 0.2 m transition between the bands)
float mowStripe(float x) { return smoothstep(-0.3, 0.3, sin(x * 3.14159265 / 1.1)) * 2.0 - 1.0; }

// -1..1: how much the stripe's blades lean away from (+) or towards (-) the viewer
float mowShade(vec3 P, vec3 eye) {
    vec2 v = P.xz - eye.xz;
    float l = length(v);
    return l > 1e-3 ? mowStripe(P.x) * v.y / l : 0.0;
}

vec2 grassMapAt(vec2 xz) { return textureLod(uGrassMap, (xz - uGrassRect.xy) * uGrassRect.zw, 0.0).rg; }
