#include "showcase/Car.h"

#include "audio/Audio.h"
#include "audio/EngineSound.h"
#include "core/Log.h"

#include <GL/freeglut.h>

#include <glm/gtc/constants.hpp>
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

bool CarController::bind(Scene& scene, SceneNode* car, PhysicsWorld& physics, int lightGroup, TextureCache* textures) {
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
    m_maxSteerDeg = p.maxSteerDeg;

    // lamp materials (copied per car so their glow can be driven)
    std::function<void(SceneNode*)> mats = [&](SceneNode* n) {
        for (MeshDraw& d : n->draws()) {
            const std::string& nm = d.material->name;
            if (d.material->alphaMode == AlphaMode::Glass && nm.find("glass_tinted") != std::string::npos) {
                // Phase 8: the cabin is seen through the glass now. The model's privacy tint
                // (base 0.1 per surface, two surfaces per pane) let ~1 % through - black at
                // night from the seat. Windscreen and front side windows: light laminated tint
                // (~50 % through the pane); rear windows and the glass roof stay dark.
                AABB b = n->worldBounds();
                glm::vec3 c = glm::vec3(toModel * glm::vec4((b.min + b.max) * 0.5f, 1.0f));
                bool front = c.z > -0.25f && c.y < 1.25f;
                auto m = std::make_shared<Material>(*d.material);
                m->baseColor = front ? glm::vec4(0.78f, 0.82f, 0.80f, 1.0f) : glm::vec4(0.30f, 0.32f, 0.34f, 1.0f);
                d.material = m;
                LOG_INFO("car glass '%s' centre (%.2f, %.2f, %.2f): %s tint", n->name().c_str(), c.x, c.y, c.z, front ? "light" : "privacy");
                continue;
            }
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
    // Phase 8: the cabin (dashboard, steering wheel, instruments, seats) under the car node
    if (!m_cabin.build(car, textures)) LOG_WARN("car: no cockpit interior");
    // interior lights (no shadows, short ranges so they stay in the cabin): the ambient
    // glow of the LED strips and the warm map / dome lamps; positions follow the body in pose()
    m_ambGroup = scene.addGroup("Car interior ambient", false);
    m_domeGroup = scene.addGroup("Car interior lamps", false);
    scene.groups[m_ambGroup].fadeSpeed = scene.groups[m_domeGroup].fadeSpeed = 2.5f;
    auto cabinLight = [&](const char* name, glm::vec3 local, glm::vec3 color, float intensity, float range, int group) {
        LocalLight l;
        l.name = name;
        l.position = glm::vec3(car->world() * glm::vec4(local, 1.0f));
        l.color = color;
        l.intensity = intensity;
        l.range = range;
        l.group = group;
        l.sourceRadius = 0.05f;
        m_cabinLights.push_back({static_cast<int>(scene.lights.size()), local});
        scene.lights.push_back(l);
    };
    const glm::vec3 amb = CarCockpit::ambientColor(), warm = kelvinToRGB(3600.0f);
    cabinLight("car ambient dash", {0.0f, 0.80f, 0.58f}, amb, 0.035f, 1.4f, m_ambGroup);
    cabinLight("car ambient footwell L", {0.42f, 0.45f, 0.70f}, amb, 0.03f, 1.0f, m_ambGroup);
    cabinLight("car ambient footwell R", {-0.42f, 0.45f, 0.70f}, amb, 0.03f, 1.0f, m_ambGroup);
    cabinLight("car ambient door L", {0.74f, 0.88f, 0.25f}, amb, 0.02f, 0.9f, m_ambGroup);
    cabinLight("car ambient door R", {-0.74f, 0.88f, 0.25f}, amb, 0.02f, 0.9f, m_ambGroup);
    cabinLight("car map lamp L", {0.30f, 1.25f, 0.14f}, warm, 0.07f, 1.5f, m_domeGroup);
    cabinLight("car map lamp R", {-0.30f, 1.25f, 0.14f}, warm, 0.07f, 1.5f, m_domeGroup);
    cabinLight("car dome lamp", {0.0f, 1.25f, -0.51f}, warm, 0.15f, 1.5f, m_domeGroup);

    for (size_t i = 0; i < scene.lights.size(); ++i) {
        if (scene.lights[i].name == "car headlight L") m_headL = static_cast<int>(i);
        if (scene.lights[i].name == "car headlight R") m_headR = static_cast<int>(i);
    }
    // Phase 8: low beams for night driving - a headlamp beam profile (pbr.frag): the hot spot
    // just below the horizon lights the road 10-60 m ahead, the near ground gets far less,
    // a wide horizontal spread reaches the kerbs; aimed 1 deg down in pose()
    for (int idx : {m_headL, m_headR}) {
        if (idx < 0) continue;
        LocalLight& l = scene.lights[idx];
        l.intensity = 6000.0f;   // hot spot; the beam profile takes most of it off the near ground
        l.cosInner = std::cos(glm::radians(16.0f));   // the cone shapes the horizontal spread only
        l.cosOuter = std::cos(glm::radians(40.0f));
        l.range = 80.0f;
        l.beamProfile = 1.0f;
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

void CarController::park(const glm::vec3& pos, float yawDeg, float speed) {
    if (!m_car) return;
    m_phys->resetVehicle(pos, yawDeg, speed);
    m_holdBrake = false;
    m_state = m_phys->vehicleState();
}

void CarController::recover(const glm::vec3& pos, const glm::quat& rotation) {
    if (!m_car) return;
    m_phys->resetVehicle(pos, rotation);
    m_phys->takeVehicleImpacts();
    m_state = m_phys->vehicleState();
    m_steer = 0.0f;
    m_prevForward = 1.0f;
    m_holdBrake = true;
    m_roll = m_pitch = m_rollVel = m_pitchVel = 0.0f;
    m_visInit = false;
    clearEffects();
    resetCamera();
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
        // steering speed falls with road speed (no twitchy lane changes at 100 km/h); in a
        // drift the full lock comes back, and quicker, for the counter-steer
        float rate = 3.0f / (1.0f + std::abs(m_state.speed) * 0.06f) * (1.0f + 1.5f * m_state.drift);
        float limit = glm::mix(1.0f / (1.0f + std::abs(m_state.speed) * 0.025f), 1.0f, m_state.drift);
        target *= limit;
        m_steer += std::clamp(target - m_steer, -rate * dt, rate * dt);
        right = m_steer;
        // W while rolling backwards / S while rolling forwards = brake first (Jolt sample logic)
        if (fwd != 0.0f && m_prevForward * fwd < 0.0f) {
            if ((fwd > 0.0f && m_state.speed < -0.3f) || (fwd < 0.0f && m_state.speed > 0.3f)) { fwd = 0.0f; brake = 1.0f; }
            else m_prevForward = fwd;
        }
        if (in.key(' ')) hand = 1.0f;
        m_hand = hand > 0.0f;
        if (m_auto && m_autoHand > 0.0f) { hand = 1.0f; brake = 1.0f; fwd = 0.0f; }   // script: hold = all brakes
        if (m_auto && m_autoBrake > 0.0f) { fwd = 0.0f; brake = m_autoBrake; }
        if (fwd < 0.0f) fwd *= 0.6f;   // reverse is gentle
        if (fwd != 0.0f || hand > 0.0f || brake > 0.0f) m_holdBrake = false;
        else if (m_holdBrake) brake = 1.0f;
    } else {   // parked: all four wheels braked
        m_hand = false;
        m_steer *= std::exp(-dt * 3.0f);
        hand = 1.0f;
        if (std::abs(m_steer) < 0.01f) { m_steer = 0.0f; brake = 1.0f; }
    }
    m_brake = std::max(brake, hand > 0.0f && driving ? 1.0f : 0.0f);
    m_fwd = fwd;
    m_phys->setVehicleInput(fwd, right, brake, hand);

    // Phase 8.4: nitro. Held Shift with the throttle down empties the tank in ~4 s; it refills
    // in ~12 s after a 1.2 s pause. Run dry, it needs 25 % back before it fires again.
    const bool want = driving && fwd > 0.0f && (in.shift || (m_auto && m_autoNitro));
    if (m_nitroLock && m_nitro >= 0.25f) m_nitroLock = false;
    const bool was = m_nitroOn;
    m_nitroOn = want && !m_nitroLock && m_nitro > 0.0f;
    if (m_nitroOn) {
        m_nitro -= dt / 4.0f;
        if (m_nitro <= 0.0f) { m_nitro = 0.0f; m_nitroLock = true; }
        m_nitroCool = 1.2f;
    } else {
        m_nitroCool -= dt;
        if (m_nitroCool <= 0.0f) m_nitro = std::min(1.0f, m_nitro + dt / 12.0f);
    }
    if (m_nitroOn && !was) audio::play(audio::Sfx::Nitro, 0.9f);
    m_phys->setVehicleNitro(m_nitroOn);
}

void CarController::pose(Scene& scene, bool driving, float dt) {
    if (!m_car) return;
    const float fwd = m_fwd;
    m_state = m_phys->vehicleState();

    // body pose -> scene node, wheels -> their nodes
    // Phase 8.4: the body leans on its springs a little more than the stiff anti-roll bars let
    // Jolt's chassis: roll out of a corner, dive under braking, squat under power, a jolt on
    // an impact. A damped spring (~1.8 Hz) on the body-frame acceleration; visual only (the
    // wheels are counter-rotated so they stay on the road), and not in the seat or bonnet
    // views, where the camera rides on the body.
    std::vector<VehicleImpact> impacts = m_phys->takeVehicleImpacts();
    if (dt > 1e-5f) {
        if (!m_visInit) { m_visPrevVel = m_state.velocity; m_visAccel = glm::vec3(0.0f); m_visInit = true; }
        glm::vec3 aW = (m_state.velocity - m_visPrevVel) / dt;
        m_visPrevVel = m_state.velocity;
        float al = glm::length(aW);
        if (al > 25.0f) aW *= 25.0f / al;
        m_visAccel += (aW - m_visAccel) * (1.0f - std::exp(-dt / 0.06f));
        const glm::vec3 aB = glm::conjugate(m_state.rotation) * m_visAccel;   // x left, y up, z forward
        const float rollT = std::clamp(aB.x * 0.0042f, -0.055f, 0.055f), pitchT = std::clamp(-aB.z * 0.0032f, -0.04f, 0.04f);
        for (const VehicleImpact& e : impacts)
            if (!e.scrape && e.speed > 3.0f) {   // a knock: the body rocks away from the hit
                glm::vec3 nB = glm::conjugate(m_state.rotation) * e.normal;
                float k = std::min(e.speed / 12.0f, 1.0f);
                m_rollVel -= nB.x * 0.9f * k;
                m_pitchVel += nB.z * 0.7f * k;
            }
        const float k = 128.0f, c = 2.0f * 0.45f * std::sqrt(k);
        int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));
        float h = dt / steps;
        for (int i = 0; i < steps; ++i) {
            m_rollVel += (k * (rollT - m_roll) - c * m_rollVel) * h;
            m_pitchVel += (k * (pitchT - m_pitch) - c * m_pitchVel) * h;
            m_roll += m_rollVel * h;
            m_pitch += m_pitchVel * h;
        }
        m_roll = std::clamp(m_roll, -0.09f, 0.09f);
        m_pitch = std::clamp(m_pitch, -0.07f, 0.07f);
    }
    const float leanW = driving ? (1.0f - seatWeight()) * (m_hood ? 0.0f : 1.0f) : 0.0f;
    const glm::vec3 pivot(0.0f, 0.45f, 0.0f);
    const glm::quat lean = glm::angleAxis(m_roll * leanW, glm::vec3(0, 0, 1)) * glm::angleAxis(m_pitch * leanW, glm::vec3(1, 0, 0));
    const glm::mat4 leanM = glm::translate(glm::mat4(1.0f), pivot) * glm::mat4_cast(lean) * glm::translate(glm::mat4(1.0f), -pivot);
    const glm::mat4 leanInv = glm::inverse(leanM);
    m_car->transform.position = m_state.position + m_state.rotation * (pivot - lean * pivot);
    m_car->transform.rotation = m_state.rotation * lean;
    for (WheelNode& w : m_wheels) {
        glm::mat4 W = leanInv * m_state.wheelLocal[w.wheel];
        if (!w.spin) {   // caliper: wheel centre + steering only
            glm::vec3 c = glm::vec3(W[3]);
            float steer = w.wheel < 2 ? m_state.steer : 0.0f;
            W = leanInv * glm::translate(glm::mat4(1.0f), c) * glm::rotate(glm::mat4(1.0f), steer, glm::vec3(0, 1, 0));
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
        l.direction = glm::normalize(glm::vec3(body * glm::vec4(side * 0.03f, -0.0175f, 1.0f, 0.0f)));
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

    // Phase 8.4: crash and scrape sounds, backfire pops, then the effects
    m_impactCool -= dt;
    m_scrapeCool -= dt;
    m_popCool -= dt;
    if (driving) {
        float hit = 0.0f, scrape = 0.0f;
        for (const VehicleImpact& e : impacts) (e.scrape ? scrape : hit) = std::max(e.scrape ? scrape : hit, e.speed);
        if (hit > 2.5f && m_impactCool <= 0.0f) {
            audio::play(audio::Sfx::Impact, std::clamp(hit / 14.0f, 0.2f, 1.0f));
            LOG_INFO("car: impact %.1f m/s", hit);
            m_impactCool = 0.18f;
        }
        if (scrape > 0.0f && m_scrapeCool <= 0.0f) {
            audio::play(audio::Sfx::Scrape, std::clamp(scrape / 22.0f, 0.15f, 0.7f));
            m_scrapeCool = 0.2f;
        }
    }
    const float thr = std::max(fwd, 0.0f);
    bool backfire = false;
    if (driving && m_popCool <= 0.0f && m_state.rpm > 4300.0f &&
        ((m_prevThrottle > 0.8f && thr < 0.1f) || (m_state.gear > m_prevGear && m_prevGear > 0 && thr > 0.8f))) {
        backfire = true;
        m_popCool = 0.5f;
        audio::play(audio::Sfx::Pop, 0.75f);
    }
    m_prevThrottle = thr;
    m_prevGear = m_state.gear;
    CarFX::Frame ff;
    ff.dt = dt;
    ff.driving = driving;
    ff.nitro = driving && m_state.nitro && m_nitroOn;
    ff.backfire = backfire;
    ff.body = body;
    ff.wet = m_wetRoad;
    ff.quiet = m_quietTyres;
    m_fx.update(ff, m_state, impacts);

    // Phase 8: the instruments and the steering wheel follow the same (interpolated) state
    CockpitInput ci;
    ci.ignition = driving;
    ci.speedKmh = m_state.speed * 3.6f;
    ci.rpm = m_state.rpm;
    ci.gear = m_state.gear;
    ci.steerDeg = -glm::degrees(m_state.steer);   // Jolt: positive steer angle = to the left
    ci.lights = lights;
    ci.handBrake = m_hand;
    // interior lights: on with the ignition in the chosen mode, carried with the body
    if (m_ambGroup >= 0) {
        scene.setGroup(m_ambGroup, driving && m_cabinMode != CabinLights::Off);
        scene.setGroup(m_domeGroup, driving && m_cabinMode == CabinLights::Full);
        for (auto& [idx, local] : m_cabinLights) scene.lights[idx].position = glm::vec3(body * glm::vec4(local, 1.0f));
        ci.ambient = scene.groups[m_ambGroup].level;
        ci.dome = scene.groups[m_domeGroup].level;
        ci.dark = 1.0f - std::clamp((std::log2(std::max(scene.environment.skyIntensity, 1e-4f)) + 5.0f) / 5.0f, 0.0f, 1.0f);
    }
    m_cabin.update(dt, ci);
    if (!driving) m_cabin.setDriverSeatVisible(true);   // a glide cut short by getting out
}

// ---------------------------------------------------------------------------------
// Cameras (Phase 8: driver's head model and the chase <-> cockpit glide)
// ---------------------------------------------------------------------------------
namespace {
struct CamPose {
    glm::vec3 pos{0.0f};
    glm::quat rot{1, 0, 0, 0};   // camera frame (x right, y up, looking down -z) -> world
    float fov = 60.0f;
};
glm::quat lookRotation(const glm::vec3& fwd) {
    glm::vec3 f = glm::normalize(fwd), r = glm::cross(f, glm::vec3(0, 1, 0));
    r = glm::dot(r, r) > 1e-8f ? glm::normalize(r) : glm::vec3(1, 0, 0);
    return glm::quat_cast(glm::mat3(r, glm::cross(r, f), -f));
}
// yaw / pitch of the view direction and the roll of the up vector about it, as Camera::view() rebuilds it
void applyPose(Camera& cam, const CamPose& p, float rollKeep) {
    glm::vec3 f = p.rot * glm::vec3(0, 0, -1), u = p.rot * glm::vec3(0, 1, 0);
    glm::vec3 right = glm::cross(f, glm::vec3(0, 1, 0));
    float roll = 0.0f;
    if (glm::dot(right, right) > 1e-8f) {
        glm::vec3 level = glm::normalize(glm::cross(glm::normalize(right), f));
        roll = glm::degrees(std::atan2(glm::dot(glm::cross(level, u), f), glm::dot(level, u)));
    }
    cam.setPose(p.pos, yawOf(f), pitchOf(f), roll * rollKeep);
    cam.setFov(p.fov);
}
constexpr float kBlendSeconds = 0.65f;
constexpr float kBasePitch = -5.0f;            // the driver looks a little down the road
const glm::vec3 kEyeLocal(0.0f, 0.085f, -0.085f);   // eyes relative to the neck pivot (camera frame)
const glm::vec3 kHoodEye(0.0f, 1.02f, 1.95f);       // bonnet camera (model space): over the front of the bonnet
constexpr float kHoodPitch = -4.0f;
} // namespace

void CarController::resetCamera() {
    m_camInit = false;
    m_lookYaw = m_lookPitch = m_headYaw = m_headPitch = 0.0f;
    m_headOff = m_headVel = m_accel = glm::vec3(0.0f);
    m_dynInit = false;
    m_blend = 1.0f;
    m_outValid = false;
    m_fromSeat = m_cockpit;
    m_fromHood = m_hood;
}

int CarController::adjustSeat(int dir) {
    m_seatLift = std::clamp(m_seatLift + (dir > 0 ? kSeatStep : -kSeatStep), kSeatMin, kSeatMax + 1e-4f);
    m_seatLift = std::min(m_seatLift, kSeatMax);
    return seatStep();
}

const char* CarController::cycleCabinLights() {
    m_cabinMode = m_cabinMode == CabinLights::Off ? CabinLights::Ambient
                : m_cabinMode == CabinLights::Ambient ? CabinLights::Full : CabinLights::Off;
    return m_cabinMode == CabinLights::Off ? "off" : m_cabinMode == CabinLights::Ambient ? "ambient" : "ambient + roof lamps";
}

void CarController::toggleView() { setView(!m_cockpit, false); }   // C: chase <-> seat (bonnet -> seat)
void CarController::toggleHood() { setView(false, !m_hood); }      // V: chase <-> bonnet (seat -> bonnet)

void CarController::setView(bool seat, bool hood) {
    m_fromSeat = m_cockpit;
    m_fromHood = m_hood;
    m_cockpit = seat;
    m_hood = hood;
    m_camInit = false;   // the chase spring starts from its ideal spot behind the car
    if (m_outValid && m_car) {   // glide from where the camera is now, in the car's frame
        const glm::quat inv = glm::conjugate(m_state.rotation);
        m_fromPos = inv * (m_outPos - m_state.position);
        m_fromRot = inv * m_outRot;
        m_fromFov = m_outFov;
        m_blend = 0.0f;
    }
}

void CarController::updateCamera(float dt, const Input& in, Camera& cam, const Scene& scene) {
    if (!m_car) return;
    const glm::mat4 body = poseMatrix(m_state.position, m_state.rotation);
    const glm::quat bodyRot = m_state.rotation;
    glm::vec3 fwd = forward();
    const float speed = std::abs(m_state.speed);

    // ---- mouse look: drag turns the view; let go and it re-centres ---------------------
    bool dragging = in.mouseDown[0] || in.mouseDown[2];
    bool moved = glm::dot(in.mouseDelta, in.mouseDelta) > 0.0f;
    m_lookIdle = (moved || dragging) ? 0.0f : m_lookIdle + dt;
    m_lookYaw += in.mouseDelta.x * 0.15f;
    m_lookPitch -= in.mouseDelta.y * 0.12f;
    const bool headLook = m_cockpit || m_hood;   // head-look views (seat, bonnet)
    if (!dragging && m_lookIdle > (headLook ? 0.6f : 0.0f)) {   // in the seat the head holds a moment first
        float k = std::exp(-dt * (headLook ? 2.4f : 1.6f));
        m_lookYaw *= k;
        m_lookPitch *= k;
    }
    m_lookYaw = std::clamp(m_lookYaw, headLook ? -140.0f : -170.0f, headLook ? 140.0f : 170.0f);
    m_lookPitch = std::clamp(m_lookPitch, headLook ? -50.0f : -35.0f, headLook ? 35.0f : 30.0f);
    // the head follows the mouse with a little lag (no 1-pixel jitter on the view)
    float follow = dt > 0.0f ? 1.0f - std::exp(-dt * 13.0f) : 1.0f;
    m_headYaw += (m_lookYaw - m_headYaw) * follow;
    m_headPitch += (m_lookPitch - m_headPitch) * follow;

    // ---- inertia: the head lags the body's acceleration (damped spring, body frame) -----
    if (dt > 1e-5f) {
        if (!m_dynInit) { m_prevVel = m_state.velocity; m_accel = glm::vec3(0.0f); m_dynInit = true; }
        glm::vec3 aW = (m_state.velocity - m_prevVel) / dt;
        m_prevVel = m_state.velocity;
        float al = glm::length(aW);
        if (al > 30.0f) aW *= 30.0f / al;                   // a teleport is not a crash
        m_accel += (aW - m_accel) * (1.0f - std::exp(-dt / 0.05f));
        glm::vec3 aB = glm::conjugate(bodyRot) * m_accel;  // x left, y up, z forward
        glm::vec3 target = glm::clamp(-aB * glm::vec3(0.0045f, 0.0030f, 0.0050f), glm::vec3(-0.05f), glm::vec3(0.05f));
        const float k = 95.0f, c = 2.0f * 0.6f * std::sqrt(k);   // ~1.5 Hz, slightly under-damped
        int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));
        float h = dt / steps;
        for (int i = 0; i < steps; ++i) {
            m_headVel += (k * (target - m_headOff) - c * m_headVel) * h;
            m_headOff += m_headVel * h;
        }
        m_vibT += dt;
    }

    // ---- driver's seat ----------------------------------------------------------------
    CamPose seat;
    {
        // road and engine vibration: a few incommensurate sines, stronger with speed and off the paving
        float amp = (0.00012f + 0.0007f * std::min(speed / 30.0f, 1.5f)) * (m_audio.on ? glm::mix(2.8f, 1.0f, m_audio.paved) : 1.0f);
        float t = m_vibT * glm::two_pi<float>();
        float vib = amp * (std::sin(t * 11.3f) + 0.6f * std::sin(t * 17.9f + 1.1f) + 0.35f * std::sin(t * 5.1f + 2.3f)) / 1.95f;
        // head: yaw / pitch from the mouse, pitch and roll from the inertia
        float dynPitch = -m_headOff.z * 45.0f + vib * 30.0f;
        float dynRoll = -m_headOff.x * 35.0f;
        const glm::quat rest = glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));   // camera -z = car +z
        glm::quat look = glm::angleAxis(glm::radians(-m_headYaw), glm::vec3(0, 1, 0)) *
                         glm::angleAxis(glm::radians(m_headPitch), glm::vec3(1, 0, 0));
        glm::quat head = rest * look * glm::angleAxis(glm::radians(kBasePitch + dynPitch), glm::vec3(1, 0, 0)) *
                         glm::angleAxis(glm::radians(dynRoll), glm::vec3(0, 0, -1));
        // eyes swing about the neck; looking aside the driver also leans that way (and a
        // touch forward, to see past the pillars)
        // the seat rises / lowers smoothly (PageUp / PageDown, wheel)
        m_seatLiftNow += (m_seatLift - m_seatLiftNow) * std::min(1.0f, dt * 6.0f);
        m_cabin.setSeatLift(m_seatLiftNow);
        const glm::vec3 eyeRest(CarCockpit::kEyeX, CarCockpit::kEyeY + m_seatLiftNow, CarCockpit::kEyeZ);
        glm::vec3 neck = eyeRest - rest * kEyeLocal;
        float sy = std::sin(glm::radians(m_headYaw));
        glm::vec3 lean(-sy * 0.025f, 0.0f, std::abs(sy) * 0.02f + std::max(0.0f, -m_headPitch) * 0.0006f);
        glm::vec3 eye = neck + rest * look * kEyeLocal + lean + m_headOff + glm::vec3(0.0f, vib, 0.0f);
        seat.pos = glm::vec3(body * glm::vec4(eye, 1.0f));
        seat.rot = bodyRot * head;
        seat.fov = 60.0f + std::min(speed * 0.08f, 5.0f);   // a touch wider with speed
    }

    CamPose out = seat;
    if (m_hood) {
        // bonnet camera: fixed to the body just above the bonnet, head-look with the mouse,
        // a quarter of the seat's inertia sway (it is the car moving, not a head)
        const glm::quat rest = glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
        glm::quat look = glm::angleAxis(glm::radians(-m_headYaw), glm::vec3(0, 1, 0)) *
                         glm::angleAxis(glm::radians(m_headPitch), glm::vec3(1, 0, 0));
        out.pos = glm::vec3(body * glm::vec4(kHoodEye + m_headOff * 0.25f, 1.0f));
        out.rot = bodyRot * rest * look * glm::angleAxis(glm::radians(kHoodPitch), glm::vec3(1, 0, 0));
        out.fov = 62.0f + std::min(speed * 0.10f, 6.0f);
    } else if (!m_cockpit) {
        // chase camera: a damped spring towards a point behind and above the car; it looks
        // at a point ahead of the roof so the road ahead is in view
        float flat = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
        glm::vec3 back = flat > 1e-3f ? glm::vec3(fwd.x, 0, fwd.z) / flat : glm::vec3(0, 0, 1);
        // Phase 8.4: in a drift the camera swings round towards where the car is going, so the
        // slide shows the car side-on
        glm::vec3 vflat(m_state.velocity.x, 0.0f, m_state.velocity.z);
        float vl = glm::length(vflat);
        float swingT = (vl > 4.0f && m_state.speed > 0.0f) ? std::clamp(m_state.drift, 0.0f, 1.0f) * 0.55f : 0.0f;
        m_camSwing += (swingT - m_camSwing) * (1.0f - std::exp(-dt * 3.0f));
        if (vl > 1.0f && m_camSwing > 1e-3f) {
            glm::vec3 b2 = glm::mix(back, vflat / vl, m_camSwing);
            if (glm::dot(b2, b2) > 1e-4f) back = glm::normalize(b2);
        }
        float a = glm::radians(m_lookYaw);
        glm::vec3 dir = glm::vec3(back.x * std::cos(a) - back.z * std::sin(a), 0, back.x * std::sin(a) + back.z * std::cos(a));
        float dist = 6.3f + std::min(speed * 0.04f, 1.6f);
        glm::vec3 want = m_state.position - dir * dist + glm::vec3(0, 2.05f + m_lookPitch * 0.04f, 0);
        if (scene.terrainHeight) want.y = std::max(want.y, scene.terrainHeight(want.x, want.z) + 0.6f);
        if (!m_camInit) { m_camPos = m_camWant = want; m_camInit = true; }
        // Phase 10.1: the spring is solved for a target that moves steadily through the frame.
        // Stepping it to the new target left a gap that changed with each frame's length, and
        // the car twitched to and fro in the picture whenever the frame rate was uneven.
        if (dt > 1e-5f) {
            const glm::vec3 lag = (want - m_camWant) / (dt * 6.0f);   // how far it trails a target at this speed
            m_camPos = want - lag + (m_camPos - m_camWant + lag) * std::exp(-dt * 6.0f);
        }
        m_camWant = want;
        // Phase 6 hotfix: camera collision. A 0.3 m sphere is swept from a pivot just above the
        // roof to the spring position; anything in between (garage door and walls, the house,
        // gates, terrain) stops it short, so the view is never inside or behind geometry. The
        // pull-in is immediate (no frame inside a wall); m_camPos keeps springing towards the
        // free position, so when the obstacle is passed the camera eases back out.
        glm::vec3 pivot = m_state.position + glm::vec3(0.0f, 1.55f, 0.0f);
        glm::vec3 camPos = m_camPos;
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
            camPos = m_camPos;
        }
        glm::vec3 target = m_state.position + glm::vec3(0, 1.15f, 0) + dir * 2.0f;
        out.pos = camPos;
        out.rot = lookRotation(target - camPos);
        out.fov = 58.0f + std::min(speed * 0.18f, 8.0f);   // a touch wider with speed
    }

    // ---- Phase 8.4: nitro widens the view and rumbles it; impacts shake it ------------------
    m_fovKick += ((m_nitroOn && m_state.nitro ? 1.0f : 0.0f) - m_fovKick) * (1.0f - std::exp(-dt * (m_nitroOn ? 3.0f : 1.8f)));
    out.fov += m_fovKick * ((m_cockpit || m_hood) ? 6.0f : 10.0f);
    m_shakeT += dt;
    {
        float sh = m_fx.shake() * 0.2f + m_fovKick * 0.010f * std::min(speed / 20.0f, 1.0f);
        if (m_cockpit || m_hood) sh *= 0.35f;
        float t = m_shakeT;
        out.pos += glm::vec3(std::sin(t * 37.0f) + 0.5f * std::sin(t * 71.0f + 1.0f), std::sin(t * 43.0f + 1.3f) + 0.5f * std::sin(t * 89.0f),
                             std::sin(t * 31.0f + 2.1f)) * (sh / 1.5f);
    }

    // ---- glide between the two views (start pose held in the car's frame) ---------------
    // the seat / bonnet views lean with the car, 30 % levelled (the eyes); the chase camera is level
    const float rollTo = (m_cockpit || m_hood) ? 0.7f : 0.0f, rollFrom = (m_fromSeat || m_fromHood) ? 0.7f : 0.0f;
    float rollKeep = rollTo;
    if (m_blend < 1.0f) {
        m_blend = dt > 0.0f ? std::min(1.0f, m_blend + dt / kBlendSeconds) : m_blend;
        float t = m_blend * m_blend * m_blend * (m_blend * (m_blend * 6.0f - 15.0f) + 10.0f);   // smootherstep
        CamPose from;
        from.pos = m_state.position + bodyRot * m_fromPos;
        from.rot = bodyRot * m_fromRot;
        from.fov = m_fromFov;
        out.pos = glm::mix(from.pos, out.pos, t);
        out.rot = glm::slerp(from.rot, out.rot, t);
        out.fov = glm::mix(from.fov, out.fov, t);
        rollKeep = glm::mix(rollFrom, rollTo, t);
    }
    applyPose(cam, out, rollKeep);
    // the glide passes through the head rest; looking back over the shoulder the driver sees the
    // rear of the car, not their own seat (hidden from 60 deg on, before it could enter the view)
    m_cabin.setDriverSeatVisible(m_blend >= 1.0f && !(m_cockpit && std::abs(m_headYaw) > 60.0f));
    m_outPos = out.pos;
    m_outRot = out.rot;
    m_outFov = out.fov;
    m_outValid = true;
}

} // namespace sv
