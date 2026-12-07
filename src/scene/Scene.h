#pragma once
// Scene container: the node hierarchy plus everything the renderer and the
// application need to know about the world (lights, light probes, colliders,
// camera bookmarks, environment map).
#include "scene/Light.h"
#include "scene/SceneNode.h"

#include <string>
#include <vector>

namespace sv {

// Box-shaped region lit by its own captured light probe (see IBL / Renderer).
struct ProbeVolume {
    std::string name;
    glm::vec3   capturePosition{0.0f};
    AABB        box;
};

struct Collider {
    std::string name;
    AABB box;
    bool enabled = true;
};

struct CameraBookmark {
    std::string name;
    glm::vec3   position{0.0f};
    float       yawDeg = 0.0f, pitchDeg = 0.0f;
    float       fovDeg = 60.0f;
};

struct LightGroup {
    std::string name;
    bool  on = false;
    float level = 0.0f;       // animated towards on ? 1 : 0 (smooth dimming)
    float fadeSpeed = 4.0f;   // 1/s
};

struct EnvironmentSettings {
    std::string hdriPath;
    float yawDeg = 0.0f;          // rotates the HDRI (and therefore the extracted sun) around Y
    float skyIntensity = 1.0f;    // multiplier on sky radiance (ambient + background)
    glm::vec3 skyTint{1.0f};
    float sunIntensityScale = 1.0f;
    float fogDensity = 0.0f;      // exterior aerial perspective
    // If set, yawDeg is computed at load so the HDRI's sun ends up in this horizontal
    // direction (x,z) - lets us aim the sunlight through the windows deliberately.
    bool alignSun = true;
    glm::vec2 sunTargetXZ{0.6f, 0.8f};
};

class Scene {
public:
    SceneNode root{"root"};
    DirectionalLight sun;
    std::vector<LocalLight> lights;
    std::vector<LightGroup> groups;
    std::vector<ProbeVolume> probes;
    std::vector<Collider> colliders;
    std::vector<CameraBookmark> bookmarks;
    EnvironmentSettings environment;
    AABB shadowBounds;             // region that receives sun shadows

    int  addGroup(const std::string& name, bool on);
    int  findGroup(const std::string& name) const;
    void setGroup(int g, bool on);
    void toggleGroup(int g) { setGroup(g, !groups[g].on); }

    // Advances light fades. Returns true while something lighting-relevant is still changing.
    bool update(float dt);

    // Set when lighting/geometry changed so captured light probes must be refreshed.
    bool probesDirty = true;
};

} // namespace sv
