// Phase 5: builders for the villa's interactive elements, so every door, slider, switch
// and appliance uses the same Interactive mechanism (Animator): a normalised state t,
// an eased transform applied to a scene node, a pick box for "look at + E", a context
// prompt ("[E] Open Bedroom door") and an optional side effect (light group, sound).
#include "showcase/VillaInternal.h"

#include "audio/Audio.h"
#include "core/Log.h"

#include <algorithm>
#include <cmath>

namespace sv::villa {

namespace {
vec3 yawDir(float deg) {   // direction of local +X after arch::yawQuat(deg)
    float r = glm::radians(deg);
    return {std::cos(r), 0.0f, -std::sin(r)};
}
AABB pointsBox(std::initializer_list<vec3> pts, float pad, float y0, float y1) {
    AABB b{vec3(1e9f), vec3(-1e9f)};
    for (const vec3& p : pts) { b.min = glm::min(b.min, p); b.max = glm::max(b.max, p); }
    b.min -= vec3(pad, 0, pad);
    b.max += vec3(pad, 0, pad);
    b.min.y = y0;
    b.max.y = y1;
    return b;
}
} // namespace

// Hinged leaf (ROTATION about the vertical hinge line). The leaf is modelled from the
// hinge along local +X; closedYaw orients it in the wall, openDeg is the swing. Its
// collider is the world AABB of the leaf wherever it is (closed, swinging, open), so the
// doorway is blocked while the door moves and free beside the open leaf.
void hingedDoor(Ctx& c, const HingeSpec& s) {
    SceneNode* hinge = c.scene.root.addChild(std::string(s.name) + " hinge");
    hinge->transform.position = s.hinge;
    hinge->transform.rotation = arch::yawQuat(s.closedYaw);
    SceneNode* leaf = hinge->addChild(std::string(s.name) + " leaf");
    Arch d(c.scene, &c.v.proceduralTriangles);
    const float w = s.width, h = s.height, t = s.thick * 0.5f;
    if (s.cabinet) {   // slab front + a vertical bronze pull at the free edge, on the front face
        float side = std::cos(glm::radians(s.closedYaw)) >= 0.0f ? 1.0f : -1.0f;
        d.box(s.leaf ? s.leaf : c.m.walnut, {0.0f, 0.0f, -t}, {w, h, t});
        float z0 = side * t, z1 = side * (t + 0.03f);
        d.box(c.m.bronze, {w - 0.05f, h * 0.38f, std::min(z0, z1)}, {w - 0.03f, h * 0.38f + 0.7f, std::max(z0, z1)});
    } else if (s.glassLeaf) {   // frameless glass door: clear pane, slim bronze rails top and bottom
        d.box(c.m.glass, {0.01f, 0.06f, -0.006f}, {w - 0.01f, h - 0.04f, 0.006f});
        d.box(c.m.frame, {0.0f, 0.0f, -0.02f}, {w, 0.06f, 0.02f});
        d.box(c.m.frame, {0.0f, h - 0.04f, -0.02f}, {w, h, 0.02f});
        d.box(c.m.brass, {w - 0.1f, 0.85f, -0.05f}, {w - 0.08f, 1.35f, 0.05f});
    } else {
        d.box(s.leaf ? s.leaf : c.m.oak, {-0.015f, 0.0f, -t}, {w + 0.01f, h, t});   // laps the lining: no light gap
        for (float side : {1.0f, -1.0f}) {   // lever handles both faces
            float z0 = side * t, z1 = side * (t + 0.055f);
            d.box(c.m.brass, {w - 0.12f, 1.0f, std::min(z0, z1)}, {w - 0.1f, 1.02f, std::max(z0, z1)});
            d.box(c.m.brass, {w - 0.26f, 1.0f, std::min(z1 - side * 0.015f, z1)}, {w - 0.1f, 1.02f, std::max(z1 - side * 0.015f, z1)});
        }
    }
    d.flush(leaf);
    c.scene.colliders.push_back({s.name, AABB{s.hinge - vec3(0.05f), s.hinge + vec3(0.05f)}});   // placed on first update
    Interactive it;
    it.name = s.name;
    it.key = s.key;
    it.node = hinge;
    it.duration = s.duration;
    it.room = s.room;
    const float yaw0 = s.closedYaw, swing = s.openDeg;
    it.apply = [yaw0, swing](SceneNode& n, float e) { n.transform.rotation = arch::yawQuat(yaw0 + swing * e); };
    vec3 closedEnd = s.hinge + yawDir(yaw0) * w, openEnd = s.hinge + yawDir(yaw0 + swing) * w;
    vec3 mid = s.hinge + yawDir(yaw0 + swing * 0.5f) * w;
    it.pickBox = pointsBox({s.hinge, closedEnd, openEnd, mid}, 0.25f, s.hinge.y, s.hinge.y + h);
    it.colliderIndex = static_cast<int>(c.scene.colliders.size()) - 1;
    it.colliderFollowsNode = true;
    it.hasCollisionBox = true;
    it.localCollision = AABB{{0.0f, 0.0f, -std::max(t, 0.02f)}, {w, h, std::max(t, 0.02f)}};
    it.onSwitch = [glass = s.glassLeaf](Interactive&, bool open) {
        audio::play(open ? (glass ? audio::Sfx::SlideOpen : audio::Sfx::DoorOpen) : audio::Sfx::DoorClose);
    };
    if (s.cabinet) {
        it.furniture = true;
        it.pair = s.pair;
        Scene* scene = &c.scene;
        it.onSwitch = [scene, g = s.lightGroup](Interactive&, bool open) {
            audio::play(open ? audio::Sfx::DoorOpen : audio::Sfx::Click, open ? 0.35f : 0.6f);
            if (g >= 0) scene->setGroup(g, open);
        };
    }
    c.animator.add(it);
}

// Drawer (TRANSLATION out of a cabinet run): 'front' = the cabinet face at the drawer
// (x of a run facing -X), the box slides 'depth' * 0.8 out along -X. The bin (oak sides,
// felt-lined bottom) is modelled behind the front so it appears as the drawer opens.
void drawer(Ctx& c, const char* key, vec3 front, float y0, float y1, float z0, float z1, float depth, const std::string& room) {
    SceneNode* n = c.scene.root.addChild(std::string("drawer ") + key);
    n->transform.position = front;
    Arch a(c.scene, &c.v.proceduralTriangles);
    const float g = 0.0015f, ty0 = y0 + g, ty1 = y1 - g, tz0 = z0 + g, tz1 = z1 - g;
    a.box(c.m.walnut, {-0.02f, ty0, tz0}, {0.0f, ty1, tz1});
    float zc = (z0 + z1) * 0.5f, hw = std::min(0.2f, (z1 - z0) * 0.3f);
    a.box(c.m.bronze, {-0.04f, ty1 - 0.06f, zc - hw}, {-0.02f, ty1 - 0.045f, zc + hw});
    const float bd = depth - 0.05f, by0 = ty0 + 0.02f, by1 = ty1 - 0.04f;
    a.box(c.m.oak, {0.0f, by0, tz0 + 0.03f}, {bd, by0 + 0.012f, tz1 - 0.03f});           // bottom
    a.box(c.m.felt ? c.m.felt : c.m.oak, {0.012f, by0 + 0.012f, tz0 + 0.045f}, {bd - 0.012f, by0 + 0.016f, tz1 - 0.045f});
    for (float z : {tz0 + 0.03f, tz1 - 0.042f}) a.box(c.m.oak, {0.0f, by0, z}, {bd, by1, z + 0.012f});   // sides
    a.box(c.m.oak, {bd - 0.012f, by0, tz0 + 0.03f}, {bd, by1, tz1 - 0.03f});                            // back
    a.flush(n);
    Interactive it;
    it.name = "Drawer";
    it.key = key;
    it.node = n;
    it.duration = 0.55f;
    it.room = "";   // not listed in the panel (look at it + E)
    (void)room;
    it.furniture = true;
    const float x0 = front.x, travel = -depth * 0.8f;
    it.apply = [x0, travel](SceneNode& node, float e) { node.transform.position.x = x0 + travel * e; };
    it.pickBox = AABB{{front.x - 0.12f, y0, z0}, {front.x + 0.02f, y1, z1}};
    it.hasCollisionBox = true;
    it.localCollision = AABB{{-0.04f, y0, z0}, {bd, y1, z1}};
    it.onSwitch = [](Interactive&, bool open) { audio::play(open ? audio::Sfx::SlideOpen : audio::Sfx::Click, 0.4f); };
    c.animator.add(it);
}

// Running water (SCALING): thin transmissive jets hang from the outlet; the node's y
// scale grows 0 -> 1 as the water is turned on, so the stream falls from the outlet.
// spread = 0: one jet (tap); > 0: a rain-shower head of three rings of fine jets.
void waterStream(Ctx& c, const char* key, const char* name, vec3 outlet, float length, float spread, const AABB& pick,
                 const std::string& room, float gain) {
    static MaterialPtr water;
    if (!water) {
        water = std::make_shared<Material>();
        water->name = "running water";
        water->alphaMode = AlphaMode::Glass;
        water->baseColor = glm::vec4(0.82f, 0.9f, 0.95f, 1.0f);
        water->roughness = 0.08f;
        water->transmission = 0.6f;
        water->castShadow = false;
        water->doubleSided = true;
    }
    SceneNode* n = c.scene.root.addChild(std::string(name) + " water");
    n->transform.position = outlet;
    n->transform.scale = vec3(1.0f, 0.001f, 1.0f);
    Arch a(c.scene, &c.v.proceduralTriangles);
    if (spread <= 0.0f) {
        a.of(water).addCylinder({0.0f, -length, 0.0f}, 0.007f, length, 12, false);
    } else {
        int rings[3] = {6, 11, 16};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < rings[r]; ++k) {
                float ang = 6.2831853f * (k + 0.5f * r) / rings[r], rad = spread * (r + 1) / 3.0f;
                a.of(water).addCylinder({rad * std::cos(ang), -length, rad * std::sin(ang)}, 0.0022f, length, 5, false);
            }
    }
    a.flush(n);
    Interactive it;
    it.name = name;
    it.key = key;
    it.node = n;
    it.duration = 0.35f;
    it.room = room;
    it.verbOn = "Turn on";
    it.verbOff = "Turn off";
    it.pickBox = pick;
    it.furniture = true;
    it.waterGain = gain;
    it.apply = [](SceneNode& node, float e) { node.transform.scale.y = std::max(e, 0.001f); };
    it.onSwitch = [](Interactive&, bool) { audio::play(audio::Sfx::Click, 0.5f); };
    c.animator.add(it);
}

// Sliding glass panel (TRANSLATION along X) on the inner track at z; travel < 0 slides west.
void slidingGlass(Ctx& c, const char* key, const char* name, float x0, float x1, float y0, float y1, float z, float travel,
                  const std::string& room) {
    SceneNode* n = c.scene.root.addChild(name);
    n->transform.position = {x0, y0, z};
    Arch a(c.scene, &c.v.proceduralTriangles);
    float w = x1 - x0, h = y1 - y0, f = 0.06f;
    a.box(c.m.frame, {0, 0, -0.035f}, {f, h, 0.035f});
    a.box(c.m.frame, {w - f, 0, -0.035f}, {w, h, 0.035f});
    a.box(c.m.frame, {f, 0, -0.035f}, {w - f, 0.07f, 0.035f});
    a.box(c.m.frame, {f, h - 0.07f, -0.035f}, {w - f, h, 0.035f});
    float px = travel < 0 ? w - f - 0.03f : f + 0.015f;   // pull on the leading edge
    a.box(c.m.steel, {px, h * 0.36f, -0.05f}, {px + 0.015f, std::min(h * 0.36f + 0.45f, 1.5f), 0.05f});
    a.box(c.m.glass, {f, 0.07f, -0.006f}, {w - f, h - 0.07f, 0.006f});
    a.flush(n);
    c.scene.colliders.push_back({name, AABB{{x0, y0, z - 0.06f}, {x1, y1, z + 0.06f}}});
    Interactive it;
    it.name = name;
    it.key = key;
    it.node = n;
    it.duration = 2.0f;
    it.room = room;
    it.apply = [x0, travel](SceneNode& node, float e) { node.transform.position.x = x0 + travel * e; };
    it.pickBox = AABB{{std::min(x0, x0 + travel), y0, z - 0.6f}, {std::max(x1, x1 + travel), y0 + std::min(h, 2.6f), z + 0.6f}};
    it.colliderIndex = static_cast<int>(c.scene.colliders.size()) - 1;
    it.colliderOpenThreshold = 0.5f;
    it.hasCollisionBox = true;
    it.localCollision = AABB{{0.0f, 0.0f, -0.035f}, {w, h, 0.035f}};
    it.onSwitch = [](Interactive&, bool open) { audio::play(open ? audio::Sfx::SlideOpen : audio::Sfx::SlideClose); };
    c.animator.add(it);
}

// A smart switch bound to a light group: the state shown in prompts / the panel IS the
// group's state (Application keeps them in sync, so phase changes and the panel agree).
void groupSwitch(Ctx& c, const std::string& key, const std::string& name, int group, const AABB& pick, const std::string& room,
                 bool pickable) {
    Interactive it;
    it.name = name;
    it.key = key;
    it.duration = 0.15f;
    it.room = room;
    it.lightGroup = group;
    it.verbOn = "Turn on";
    it.verbOff = "Turn off";
    it.pickBox = pick;
    it.pickable = pickable;
    Scene* scene = &c.scene;
    it.onSwitch = [scene, group](Interactive&, bool on) {
        scene->setGroup(group, on);
        audio::play(audio::Sfx::Click);
    };
    c.animator.add(it);
}

// Wall plate (bronze rocker on a white plate) + a switch for one room's lighting circuit.
// 'normal' points out of the wall into the room.
void wallSwitch(Ctx& c, Arch& a, const std::string& room, int group, vec3 p, vec3 normal) {
    vec3 n = glm::normalize(normal), side = glm::normalize(glm::cross(vec3(0, 1, 0), n));
    vec3 half = glm::abs(side) * 0.045f + vec3(0, 0.06f, 0) + glm::abs(n) * 0.006f;
    a.box(c.library["SV_plaster_white"] ? c.library["SV_plaster_white"] : c.m.plaster, p - half + n * 0.006f, p + half + n * 0.006f);
    vec3 rh = glm::abs(side) * 0.02f + vec3(0, 0.03f, 0) + glm::abs(n) * 0.005f;
    a.box(c.m.bronze, p - rh + n * 0.016f, p + rh + n * 0.016f);
    AABB pick{p - glm::abs(side) * 0.18f - vec3(0, 0.18f, 0) - glm::abs(n) * 0.05f,
              p + glm::abs(side) * 0.18f + vec3(0, 0.18f, 0) + glm::abs(n) * 0.12f};
    groupSwitch(c, "light:" + room, room + " lights", group, pick, room, true);
}

void buildSmartHome(Ctx& c, SceneNode* root) {
    Arch a(c.scene, &c.v.proceduralTriangles);
    struct W { const char* room; vec3 p, n; };
    for (const W& w : {W{"Living room", {-3.01f, 1.1f, -3.0f}, {-1, 0, 0}}, W{"Entrance hall", {-2.4f, 1.1f, -5.69f}, {0, 0, 1}},
                       W{"Kitchen", {1.16f, 1.1f, -2.55f}, {1, 0, 0}}, W{"Dining", {1.16f, 1.1f, 0.5f}, {1, 0, 0}},
                       W{"Gallery & corridor", {0.99f, F1 + 1.1f, -1.6f}, {-1, 0, 0}},
                       W{"Master bedroom", {2.62f, F1 + 1.1f, 0.18f}, {0, 0, 1}}, W{"Bedroom 2", {6.75f, F1 + 1.1f, 0.18f}, {0, 0, 1}},
                       W{"Master bath", {5.8f, F1 + 1.1f, -1.57f}, {0, 0, -1}}, W{"Bath 2", {6.8f, F1 + 1.1f, -1.57f}, {0, 0, -1}},
                       W{"Garage", {10.32f, 1.1f, -5.0f}, {1, 0, 0}}}) {
        int g = c.scene.findGroup(w.room);
        if (g < 0) { LOG_WARN("smart home: no light circuit '%s'", w.room); continue; }
        wallSwitch(c, a, w.room, g, w.p, w.n);
    }
    // roof terrace circuit: switch inside the stair pavilion, beside the door
    wallSwitch(c, a, "Rooftop", c.v.groupRoof, {-0.04f, ROOF + 0.06f + 1.1f, 4.55f}, {-1, 0, 0});
    c.animator.find("light:Rooftop")->name = "Rooftop lights";
    // fireplace: look at the burner and press E
    groupSwitch(c, "fireplace", "Fireplace", c.v.groupFireplace, AABB{{-8.3f, 0.5f, -5.75f}, {-5.7f, 1.2f, -5.0f}}, "Living room", true);
    // circuits without a wall switch in view: panel (U) and hotkeys only
    groupSwitch(c, "light:exterior", "Facade & garden lights", c.v.groupExterior, AABB{}, "Garden & pool", false);
    groupSwitch(c, "light:pool", "Pool lights", c.v.groupPool, AABB{}, "Garden & pool", false);
    groupSwitch(c, "light:street", "Driveway & road lights", c.v.groupStreet, AABB{}, "Estate", false);
    a.flush(root);
}

} // namespace sv::villa
