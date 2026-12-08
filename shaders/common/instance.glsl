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

// Gentle procedural wind for vegetation: the whole plant sways (quadratic with height,
// so the base stays planted) and leaves flutter at a higher frequency.
vec3 applyWind(vec3 world, vec3 origin, vec3 normal, float time) {
    if (uWind.x <= 0.0 && uWind.y <= 0.0) return world;
    float h = clamp((world.y - origin.y) / max(uWind.z, 0.1), 0.0, 1.5);
    float phase = dot(origin.xz, vec2(0.37, 0.21)) * uWind.w;
    vec2 dir = normalize(vec2(0.8, 0.6));
    float gust = 0.65 + 0.35 * sin(time * 0.31 + phase * 0.5);
    float sway = (sin(time * 0.93 + phase) * 0.7 + sin(time * 2.17 + phase * 1.7) * 0.3) * gust;
    world.xz += dir * sway * uWind.x * h * h;
    float flutter = sin(time * 6.3 + dot(world.xz, vec2(3.1, 2.7)) + world.y * 4.0);
    world += normal * flutter * uWind.y * h;
    return world;
}
