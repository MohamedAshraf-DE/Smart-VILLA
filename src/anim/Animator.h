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
    float prevT = 0.0f;          // progress before this frame's step (obstruction: step back)
    float duration = 1.2f;       // seconds for a full open/close
    std::function<void(SceneNode&, float eased)> apply;
    AABB  pickBox;               // world-space box used for "look at + E" interaction
    int   colliderIndex = -1;    // collider disabled while open (doors you can walk through)
    float colliderOpenThreshold = 0.6f;
    // Phase 5: a hinged leaf keeps blocking while it swings and where it rests when open:
    // the collider is the world AABB of 'node' after every move (never disabled).
    bool  colliderFollowsNode = false;
    // Prompt "[E] <verbOn> <name>" / "[E] <verbOff> <name>" (doors: Open / Close,
    // switches: Turn on / Turn off, the car: Enter).
    std::string verbOn = "Open", verbOff = "Close";
    std::string pair;            // items with the same pair id switch together (both curtains)
    std::string room;            // Smart Home panel section ("" = not listed)
    bool pickable = true;        // false: panel / hotkey only (no "look at" prompt)
    std::function<void(Interactive&, bool on)> onSwitch;   // side effect when toggled (sound, light group)
    bool  colliderPlaced = false;
    int   lightGroup = -1;       // a switch: its state mirrors this light group (kept in sync by the app)
    // Collision box in the node's local frame: Jolt moves an oriented kinematic box with
    // the node (door leaf, slider, gate). The AABB collider above stays for picking.
    bool  hasCollisionBox = false;
    AABB  localCollision;
    bool  furniture = false;     // cabinet / appliance door or drawer: not a passage (door audit skips it)
    float waterGain = 0.0f;      // running water (tap, shower): loudness at 1 m while open

    bool moving() const { return t != target; }
    bool open() const { return target > 0.5f; }
};

class Animator {
public:
    Interactive& add(Interactive it);
    // Toggles the item (and every item of its pair). Returns the item or nullptr.
    Interactive* toggle(const std::string& key);
    void set(const std::string& key, bool open, bool instant = false);
    // returns true while any object is moving
    bool update(float dt, Scene& scene);
    // The item's new pose was obstructed (physics): undo this frame's step. A closing item
    // reverses and opens again (safety edge); an opening one stops where it is.
    // Returns true if it reversed.
    bool obstructed(int index);
    // nearest interactive hit by the ray within maxDist (or -1)
    int pick(const glm::vec3& origin, const glm::vec3& dir, float maxDist, const std::vector<Collider>* occluders = nullptr) const;

    std::vector<Interactive>& items() { return m_items; }
    Interactive* find(const std::string& key);

    static float easeInOut(float t);

private:
    std::vector<Interactive> m_items;
};

} // namespace sv
