#pragma once
// Phase-2 visual-quality prototype: one living room of the future villa.
//
// Everything architectural (floor slab, walls with window/door openings, ceiling and
// roof overhang, glazing frames, walnut slat wall, marble chimney breast with a linear
// fireplace, skirting, terrace pavers, planter wall, lawn) is generated procedurally in
// build(). Only furniture, plants and the garden tree are imported models.
#include "anim/Animator.h"
#include "render/Texture.h"
#include "scene/Scene.h"

namespace sv {

enum class TimeOfDay { Day = 0, Evening = 1, Night = 2, Count = 3 };
const char* timeOfDayName(TimeOfDay t);

class LivingRoomScene {
public:
    bool build(Scene& scene, Animator& animator, TextureCache& textures);
    void applyTimeOfDay(Scene& scene, TimeOfDay t);

    int groupInterior = -1, groupFireplace = -1, groupHallway = -1;
    size_t proceduralTriangles = 0, importedTriangles = 0;
    double modelLoadSeconds = 0.0;
};

} // namespace sv
