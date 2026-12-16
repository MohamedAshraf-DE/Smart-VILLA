#pragma once
// Phase 8.4: transient effect sprites drawn after the transparent pass: tyre smoke, sparks,
// nitro flames and skid marks. The game fills Renderer::effects each frame; the renderer
// uploads them to a storage buffer and draws one instanced quad per sprite (fx.vert/.frag).
#include <glm/glm.hpp>

namespace sv {

enum class FxKind : int {
    Smoke = 0,   // camera-facing soft puff, lit by the sky and the sun (alpha blended)
    Glow = 1,    // emissive: a streak along axisU (sparks) or a round flame (axisU = 0), additive
    Decal = 2,   // a quad lying on the road (axisU along, axisV across): darkens what is below
    Leaf = 3,    // Phase 9: a falling leaf (axisU along the blade, axisV across), lit by sun and sky
};

struct FxSprite {        // std430, 64 bytes; must match shaders/fx.vert
    glm::vec4 posSize;   // xyz centre (world), w half size of a billboard / width of a streak
    glm::vec4 color;     // rgb albedo (smoke) or emission (glow, x the emissive scale); a opacity
    glm::vec4 axisU;     // xyz streak / decal half axis, w = FxKind
    glm::vec4 axisV;     // xyz decal half axis across, w = rotation (smoke) or seed
};

} // namespace sv
