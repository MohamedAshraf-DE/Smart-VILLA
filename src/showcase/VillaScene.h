#pragma once
// Phase 3: the complete luxury villa. Phase 4: professional BlenderKit assets (car, trees,
// planting, bedroom/bath/kitchen furnishing, art, wall TV), enlarged vanishing-edge pool,
// instanced lawn grass, TV light group.
//
// Two-storey modern villa (white rendered volumes, cedar cladding, deep cantilevered
// slabs, panoramic glazing) on a landscaped plot with a terrace, pool, garden, driveway
// and garage. Layout (ground floor y = 0, first floor y = 3.6, +Z = south / garden):
//
//   ground floor   living room (double height) | entrance hall + floating stair | kitchen + dining
//   first floor    gallery over the hall | corridor | master bedroom + bath | bedroom 2 + bath
//   outside        north: entrance court, driveway, garage   south: terrace, pool, lawn, trees
//
// ALL architecture is procedural (ArchKit / MeshBuilder); imported GLBs are furniture
// (authored in Blender, tools/blender/author_furniture.py, or licensed downloads prepared by
// tools/blender/prepare_assets.py), plants, trees and the car.
//
// Time of day: four HDRI skies (afternoon, sunset, blue hour, night) cross-faded with
// matching sun, exposure limits, colour grade and light groups (DayPhase).
#include "anim/Animator.h"
#include "render/Texture.h"
#include "scene/Scene.h"

#include <string>
#include <vector>

namespace sv {

enum class DayPhase { Day = 0, Sunset = 1, BlueHour = 2, Night = 3, RainyDusk = 4, Count = 5 };   // Phase 10: a wet, overcast blue evening (it brings its own rain)
DayPhase dayPhaseFromName(const std::string& name);   // command line: day, sunset, bluehour, night, rainydusk
const char* dayPhaseName(DayPhase p);

class VillaScene {
public:
    bool build(Scene& scene, Animator& animator, TextureCache& textures);

    // Starts a smooth transition (seconds = 0: immediate).
    void setPhase(Scene& scene, DayPhase p, float seconds = 4.0f);
    DayPhase phase() const { return m_target; }
    void update(Scene& scene, float dt);
    bool transitioning() const { return m_t < 1.0f; }

    // Cinematic walkthrough path (exterior approach -> interior -> terrace)
    std::vector<CameraBookmark> tourPath() const { return m_tour; }

    // Writes model placements, lights, probes and bookmarks as JSON (for the Blender
    // validation script and for the future Unity HDRP port).
    void exportLayout(const Scene& scene, const std::string& path) const;

    // Light groups. Phase 5: the interior is split into independent room circuits
    // (interiorGroups; groupInterior is the entrance hall circuit, the first of them).
    int groupInterior = -1, groupExterior = -1, groupPool = -1, groupFireplace = -1, groupTV = -1;
    int groupRadio = -1;   // Phase 7: the bedroom clock radio (its "on" lamp)
    int groupRoof = -1, groupStreet = -1, groupCar = -1, groupFridge = -1, groupOven = -1, groupHob = -1;
    std::vector<int> interiorGroups;
    SceneNode* carNode = nullptr;   // the drivable car (CarController binds to it)
    void setInterior(Scene& scene, bool on) const { for (int g : interiorGroups) scene.setGroup(g, on); }
    size_t proceduralTriangles = 0, importedTriangles = 0;
    double modelLoadSeconds = 0.0;

    struct Placement {
        std::string file, category, node;
        glm::vec3 position{0.0f};
        float yawDeg = 0.0f, scale = 1.0f;
        AABB bounds;
    };

private:
    struct PhaseSettings {
        int sky = 0;
        float skyIntensity = 1.0f, sunScale = 1.0f, fog = 0.0f, emissive = 1.0f;
        glm::vec3 skyTint{1.0f};
        float expMin = -5.0f, expMax = 5.0f, expBias = 0.0f;
        ColorGrade grade;
        bool interior = false, exterior = false, pool = false, roof = false, street = false;
    };
    PhaseSettings settingsFor(DayPhase p) const;
    void apply(Scene& scene, const PhaseSettings& a, const PhaseSettings& b, float t);

    DayPhase m_target = DayPhase::Day;
    PhaseSettings m_from, m_to;
    float m_t = 1.0f, m_duration = 4.0f, m_probeTimer = 0.0f;
    std::vector<CameraBookmark> m_tour;
    std::vector<Placement> m_placements;
};

} // namespace sv
