#pragma once
// Interactive, animated objects (doors, sliding glass, curtains ...).
//
// Each Interactive has a normalised state t in [0,1] (0 = closed, 1 = open) that moves
// towards its target at a constant rate (seconds-based, so frame-rate independent).
// An easing curve turns t into a smooth motion value e, and the object's apply()
// callback converts e into a TRANSFORM of its scene node, e.g.
//     hinged door   : node.rotation = rotateY(e * 95 deg)          (rotation)
//     sliding glass : node.position.x = closedX - e * 2.1 m          (translation)
//     curtain       : node.scale.x   = mix(1.0, 0.22, e)             (scaling)
#include "scene/Scene.h"

#include <functional>
#include <string>
#include <vector>

namespace sv {

struct Interactive {
    std::string name;            // shown in the UI ("Hallway door")
    std::string key;             // short id used by hotkeys / capture scripts
    SceneNode*  node = nullptr;
    float t = 0.0f, target = 0.0f;
    float duration = 1.2f;       // seconds for a full open/close
    std::function<void(SceneNode&, float eased)> apply;
    AABB  pickBox;               // world-space box used for "look at + E" interaction
    int   colliderIndex = -1;    // collider disabled while open (doors you can walk through)
    float colliderOpenThreshold = 0.6f;

    bool moving() const { return t != target; }
    bool open() const { return target > 0.5f; }
};

class Animator {
public:
    Interactive& add(Interactive it);
    void toggle(const std::string& key);
    void set(const std::string& key, bool open, bool instant = false);
    // returns true while any object is moving
    bool update(float dt, Scene& scene);
    // nearest interactive hit by the ray within maxDist (or -1)
    int pick(const glm::vec3& origin, const glm::vec3& dir, float maxDist) const;

    std::vector<Interactive>& items() { return m_items; }
    Interactive* find(const std::string& key);

    static float easeInOut(float t);

private:
    std::vector<Interactive> m_items;
};

} // namespace sv
