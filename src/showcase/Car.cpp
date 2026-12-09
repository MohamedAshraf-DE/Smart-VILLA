#include "showcase/Car.h"

#include "audio/Audio.h"
#include "audio/EngineSound.h"
#include "core/Log.h"

#include <GL/freeglut.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

namespace sv {

namespace {
glm::mat4 poseMatrix(const glm::vec3& p, const glm::quat& q) { return glm::translate(glm::mat4(1.0f), p) * glm::mat4_cast(q); }
float yawOf(const glm::vec3& f) { return glm::degrees(std::atan2(f.x, -f.z)); }
float pitchOf(const glm::vec3& f) { return glm::degrees(std::asin(std::clamp(f.y, -1.0f, 1.0f))); }
void setLocal(Transform& t, const glm::mat4& m) {   // rigid (+ uniform or axis scale) decomposition
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    t.scale = {glm::length(c0), glm::length(c1), glm::length(c2)};
    t.rotation = glm::normalize(glm::quat_cast(glm::mat3(c0 / t.scale.x, c1 / t.scale.y, c2 / t.scale.z)));
    t.position = glm::vec3(m[3]);
}
} // namespace

bool CarController::bind(Scene& scene, SceneNode* car, PhysicsWorld& physics, int lightGroup) {
    if (!car || !physics.ready()) return false;
    m_car = car;
    m_phys = &physics;
    m_lightGroup = lightGroup;
    car->updateWorld(glm::mat4(1.0f));
    const glm::mat4 rootWorld = car->world(), toModel = glm::inverse(rootWorld);

    // wheels and calipers: every node whose name contains "wheel" and owns geometry
    std::vector<SceneNode*> found;
    std::function<void(SceneNode*)> walk = [&](SceneNode* n) {
        const std::string& nm = n->name();
        if (nm.find("wheel") != std::string::npos && !n->draws().empty()) found.push_back(n);
        for (auto& ch : n->children()) walk(ch.get());
    };
    for (auto& ch : car->children()) walk(ch.get());
    VehicleParams p;
    glm::vec3 centres[4];
    int have = 0;
    for (SceneNode* n : found) {
        if (n->name().find("brake") != std::string::npos) continue;
        AABB b = n->worldBounds();
        glm::vec3 c = glm::vec3(toModel * glm::vec4((b.min + b.max) * 0.5f, 1.0f));
        int i = (c.z > 0 ? 0 : 2) + (c.x > 0 ? 0 : 1);   // FL FR RL RR (model +X = left side)
        centres[i] = c;
        have |= 1 << i;
        WheelNode w;
        w.node = n;
        w.rest = n->transform.matrix();
        w.toModel = toModel * (n->parent() ? n->parent()->world() : glm::mat4(1.0f));
        w.centre = c;
        w.wheel = i;
        m_wheels.push_back(w);
    }
    if (have != 15) {
        LOG_ERROR("car: expected 4 wheel nodes, found mask %d - driving disabled", have);
        m_car = nullptr;
        return false;
    }
    for (SceneNode* n : found) {   // calipers steer with their wheel but do not spin
        if (n->name().find("brake") == std::string::npos) continue;
        AABB b = n->worldBounds();
        glm::vec3 c = glm::vec3(toModel * glm::vec4((b.min + b.max) * 0.5f, 1.0f));
        int best = 0;
        for (int i = 1; i < 4; ++i)
            if (glm::length(centres[i] - c) < glm::length(centres[best] - c)) best = i;
        WheelNode w;
        w.node = n;
        w.rest = n->transform.matrix();
        w.toModel = toModel * (n->parent() ? n->parent()->world() : glm::mat4(1.0f));
        w.centre = centres[best];
        w.wheel = best;
        w.spin = false;
        m_wheels.push_back(w);
    }
    for (int i = 0; i < 4; ++i) p.wheelPos[i] = centres[i];
    p.wheelRadius = std::max(0.3f, centres[0].y);

    // lamp materials (copied per car so their glow can be driven)
    std::function<void(SceneNode*)> mats = [&](SceneNode* n) {
        for (MeshDraw& d : n->draws()) {
            const std::string& nm = d.material->name;
            bool tail = nm.find("taillamp") != std::string::npos, head = nm.find("headlamp") != std::string::npos;
            if (!tail && !head) continue;
            auto m = std::make_shared<Material>(*d.material);
            if (tail) { m->emissive = glm::vec3(1.0f, 0.04f, 0.02f); m_tail.push_back({m, 1.0f}); }
            else { m->emissive = glm::vec3(0.9f, 0.95f, 1.0f); m_head.push_back({m, 1.0f}); }
            m->lightGroup = -1;
            m->emissiveIntensity = 0.0f;
            d.material = m;
        }
        for (auto& ch : n->children()) mats(ch.get());
    };
    mats(car);

    for (size_t i = 0; i < scene.lights.size(); ++i) {
        if (scene.lights[i].name == "car headlight L") m_headL = static_cast<int>(i);
        if (scene.lights[i].name == "car headlight R") m_headR = static_cast<int>(i);
    }
    glm::vec3 pos = glm::vec3(rootWorld[3]);
    glm::vec3 fwd = glm::normalize(glm::vec3(rootWorld[2]));
    float yaw = glm::degrees(std::atan2(fwd.x, fwd.z));
    if (!physics.createVehicle(p, pos + glm::vec3(0, 0.05f, 0), yaw)) { m_car = nullptr; return false; }
    m_state = physics.vehicleState();
    LOG_INFO("car: %zu wheel / caliper nodes, %zu tail + %zu head lamp materials, wheels at z %.2f / %.2f, track %.2f m",
             m_wheels.size(), m_tail.size(), m_head.size(), centres[0].z, centres[2].z, centres[0].x - centres[1].x);
    return true;
}

glm::vec3 CarController::position() const { return m_state.position; }
glm::vec3 CarController::forward() const { return m_state.rotation * glm::vec3(0, 0, 1); }
glm::mat4 CarController::bodyMatrix() const { return poseMatrix(m_state.position, m_state.rotation); }
glm::vec3 CarController::exitPoint() const { return m_state.position + m_state.rotation * glm::vec3(1.75f, 0.0f, 0.15f); }

float CarController::doorDistance(const glm::vec3& p) const {
    glm::vec3 door = m_state.position + m_state.rotation * glm::vec3(1.0f, 0.9f, 0.2f);
    return glm::length(glm::vec2(p.x - door.x, p.z - door.z));
}

void CarController::park(const glm::vec3& pos, float yawDeg) {
    if (!m_car) return;
    m_phys->resetVehicle(pos, yawDeg);
    m_state = m_phys->vehicleState();
}

void CarController::control(float dt, const Input& in, bool driving) {
    if (!m_car) return;
    float fwd = 0.0f, right = 0.0f, brake = 0.0f, hand = 0.0f;
    if (driving) {
        if (in.key('w') || in.specialDown[GLUT_KEY_UP]) fwd = 1.0f;
        else if (in.key('s') || in.specialDown[GLUT_KEY_DOWN]) fwd = -1.0f;
        float target = 0.0f;
        if (in.key('a') || in.specialDown[GLUT_KEY_LEFT]) target -= 1.0f;
        if (in.key('d') || in.specialDown[GLUT_KEY_RIGHT]) target += 1.0f;
        if (m_auto) { fwd = m_autoFwd; target = m_autoSteer; }
        // steering speed falls with road speed (no twitchy lane changes at 100 km/h)
        float rate = 2.6f / (1.0f + std::abs(m_state.speed) * 0.06f);
        float limit = 1.0f / (1.0f + std::abs(m_state.speed) * 0.025f);
        target *= limit;
        m_steer += std::clamp(target - m_steer, -rate * dt, rate * dt);
        right = m_steer;
        // W while rolling backwards / S while rolling forwards = brake first (Jolt sample logic)
        if (fwd != 0.0f && m_prevForward * fwd < 0.0f) {
            if ((fwd > 0.0f && m_state.speed < -0.3f) || (fwd < 0.0f && m_state.speed > 0.3f)) { fwd = 0.0f; brake = 1.0f; }
            else m_prevForward = fwd;
        }
        if (in.key(' ')) hand = 1.0f;
        if (m_auto && m_autoHand > 0.0f) { hand = 1.0f; brake = 1.0f; fwd = 0.0f; }   // script: hold = all brakes
        if (fwd < 0.0f) fwd *= 0.6f;   // reverse is gentle
    } else {   // parked: all four wheels braked
        m_steer *= std::exp(-dt * 3.0f);
        hand = 1.0f;
        if (std::abs(m_steer) < 0.01f) { m_steer = 0.0f; brake = 1.0f; }
    }
    m_brake = std::max(brake, hand > 0.0f && driving ? 1.0f : 0.0f);
    m_fwd = fwd;
    m_phys->setVehicleInput(fwd, right, brake, hand);
}

void CarController::pose(Scene& scene, bool driving) {
    if (!m_car) return;
    const float fwd = m_fwd;
    m_state = m_phys->vehicleState();

    // body pose -> scene node, wheels -> their nodes
    m_car->transform.position = m_state.position;
    m_car->transform.rotation = m_state.rotation;
    for (WheelNode& w : m_wheels) {
        glm::mat4 W = m_state.wheelLocal[w.wheel];
        if (!w.spin) {   // caliper: wheel centre + steering only
            glm::vec3 c = glm::vec3(W[3]);
            float steer = w.wheel < 2 ? m_state.steer : 0.0f;
            W = glm::translate(glm::mat4(1.0f), c) * glm::rotate(glm::mat4(1.0f), steer, glm::vec3(0, 1, 0));
        }
        glm::mat4 local = glm::inverse(w.toModel) * W * glm::translate(glm::mat4(1.0f), -w.centre) * w.toModel * w.rest;
        setLocal(w.node->transform, local);
    }

    // lamps: tail lamps glow with the lights and much brighter while braking
    bool lights = m_lightsOn || (m_lightGroup >= 0 && scene.groups[m_lightGroup].on);
    float brakeGlow = (driving && (m_brake > 0.0f || (fwd == 0.0f && std::abs(m_state.speed) < 0.5f))) ? 1.0f : 0.0f;
    for (auto& [m, k] : m_tail) m->emissiveIntensity = k * ((lights ? 6.0f : 0.0f) + brakeGlow * 30.0f);
    for (auto& [m, k] : m_head) m->emissiveIntensity = k * (lights ? 60.0f : 0.0f);
    const glm::mat4 body = poseMatrix(m_state.position, m_state.rotation);
    for (int idx : {m_headL, m_headR}) {
        if (idx < 0) continue;
        LocalLight& l = scene.lights[idx];
        float side = idx == m_headL ? 0.72f : -0.72f;
        l.position = glm::vec3(body * glm::vec4(side, 0.72f, 2.42f, 1.0f));
        l.direction = glm::normalize(glm::vec3(body * glm::vec4(side * 0.03f, -0.09f, 1.0f, 0.0f)));
    }
    if (m_lightGroup >= 0 && m_lightsOn != scene.groups[m_lightGroup].on) scene.setGroup(m_lightGroup, m_lightsOn);

    if (driving) {
        // Phase 6 hotfix: the engine and tyre sound follow the Jolt telemetry
        audio::EngineControl ac;
        ac.on = true;
        ac.rpm = m_state.rpm;
        ac.throttle = std::clamp(std::abs(fwd), 0.0f, 1.0f);
        ac.speed = m_state.speed;
        ac.gear = m_state.gear;
        ac.cockpit = m_cockpit;
        int grounded = 0, paved = 0;
        for (int i = 0; i < 4; ++i) {
            if (!m_state.contact[i]) continue;
            ++grounded;
            paved += m_state.paved[i] ? 1 : 0;
            // combined slip: longitudinal ratio and slip angle (rad), ~0.1 each is the onset of squeal
            ac.slip = std::max(ac.slip, std::hypot(std::clamp(m_state.slip[i], -1.0f, 1.0f), m_state.lateralSlip[i] * 1.2f));
        }
        ac.grounded = grounded / 4.0f;
        ac.paved = grounded > 0 ? paved / static_cast<float>(grounded) : 1.0f;
        audio::setVehicle(ac);
        m_audio = ac;
    }
}

void CarController::updateCamera(float dt, const Input& in, Camera& cam, const Scene& scene) {
    if (!m_car) return;
    const glm::mat4 body = poseMatrix(m_state.position, m_state.rotation);
    glm::vec3 fwd = forward();
    // mouse drag looks around; released, the view eases back behind the car
    bool dragging = in.mouseDown[0] || in.mouseDown[2];
    m_lookYaw += in.mouseDelta.x * 0.15f;
    m_lookPitch = std::clamp(m_lookPitch - in.mouseDelta.y * 0.12f, -35.0f, 30.0f);
    if (!dragging) {
        m_lookYaw *= std::exp(-dt * 1.6f);
        m_lookPitch *= std::exp(-dt * 1.6f);
    }
    m_lookYaw = std::clamp(m_lookYaw, -170.0f, 170.0f);
    if (m_cockpit) {
        // driver's eye: left seat (model +X), behind the windscreen
        glm::vec3 eye = glm::vec3(body * glm::vec4(0.37f, 1.08f, 0.32f, 1.0f));
        cam.setPose(eye, yawOf(fwd) + m_lookYaw, pitchOf(fwd) - 4.0f + m_lookPitch);
        cam.setFov(68.0f);
        m_camInit = false;
        return;
    }
    // chase camera: a damped spring towards a point behind and above the car; it looks
    // at a point ahead of the roof so the road ahead is in view
    float flat = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    glm::vec3 back = flat > 1e-3f ? glm::vec3(fwd.x, 0, fwd.z) / flat : glm::vec3(0, 0, 1);
    float a = glm::radians(m_lookYaw);
    glm::vec3 dir = glm::vec3(back.x * std::cos(a) - back.z * std::sin(a), 0, back.x * std::sin(a) + back.z * std::cos(a));
    float speed = std::abs(m_state.speed);
    float dist = 6.3f + std::min(speed * 0.04f, 1.6f);
    glm::vec3 want = m_state.position - dir * dist + glm::vec3(0, 2.05f + m_lookPitch * 0.04f, 0);
    if (scene.terrainHeight) want.y = std::max(want.y, scene.terrainHeight(want.x, want.z) + 0.6f);
    if (!m_camInit) { m_camPos = want; m_camInit = true; }
    m_camPos += (want - m_camPos) * (1.0f - std::exp(-dt * 6.0f));
    // Phase 6 hotfix: camera collision. A 0.3 m sphere is swept from a pivot just above the
    // roof to the spring position; anything in between (garage door and walls, the house,
    // gates, terrain) stops it short, so the view is never inside or behind geometry. The
    // pull-in is immediate (no frame inside a wall); m_camPos keeps springing towards the
    // free position, so when the obstacle is passed the camera eases back out.
    glm::vec3 pivot = m_state.position + glm::vec3(0.0f, 1.55f, 0.0f);
    if (m_phys) {
        float free = m_phys->sweepSphere(pivot, m_camPos, 0.3f);
        // camera-only volumes (garage bay) the pivot is not inside: segment vs box grown by
        // the sphere radius (slab test), entry fraction
        for (const AABB& b : scene.cameraBlockers) {
            glm::vec3 lo = b.min - glm::vec3(0.3f), hi = b.max + glm::vec3(0.3f);
            if (glm::all(glm::greaterThanEqual(pivot, lo)) && glm::all(glm::lessThanEqual(pivot, hi))) continue;   // car at / in the door
            glm::vec3 d = m_camPos - pivot;
            float t0 = 0.0f, t1 = 1.0f;
            bool hit = true;
            for (int k = 0; k < 3 && hit; ++k) {
                if (std::abs(d[k]) < 1e-6f) { hit = pivot[k] >= lo[k] && pivot[k] <= hi[k]; continue; }
                float ta = (lo[k] - pivot[k]) / d[k], tb = (hi[k] - pivot[k]) / d[k];
                t0 = std::max(t0, std::min(ta, tb));
                t1 = std::min(t1, std::max(ta, tb));
                hit = t0 <= t1;
            }
            if (hit) free = std::min(free, t0);
        }
        if (free < 1.0f) {
            glm::vec3 seg = m_camPos - pivot;
            float len = glm::length(seg);
            float keep = std::max(0.0f, free * len - 0.05f);   // 5 cm in front of the hit
            m_camPos = pivot + seg * (len > 1e-4f ? keep / len : 0.0f);
        }
    }
    glm::vec3 target = m_state.position + glm::vec3(0, 1.15f, 0) + dir * 2.0f;
    glm::vec3 look = glm::normalize(target - m_camPos);
    cam.setPose(m_camPos, yawOf(look), pitchOf(look));
    cam.setFov(58.0f + std::min(speed * 0.18f, 8.0f));   // a touch wider with speed
}

} // namespace sv
