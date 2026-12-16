// Phase 9.1: the arrival at the town sign (see SilentHill.h).
#include "showcase/SilentHill.h"

#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace sv {

using glm::vec2;
using glm::vec3;

namespace {
constexpr float kSign = 454.0f;          // station of the sign (MountainWorld.cpp)
constexpr float kRegion = 334.0f;        // the fog starts 120 m before it
constexpr float kArrive = 8.2f;          // the car passes the sign this long after the start
constexpr float kLength = 48.0f;         // control returns: the sentence ended at 47.6 s
constexpr float kLane = 1.75f;           // left lane
constexpr float kRainStart = 29.5f;

float smooth01(float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * x * (x * (6.0f * x - 15.0f) + 10.0f); }
float ramp(float x, float a, float b) { return smooth01((x - a) / (b - a)); }

// Cubic Hermite through (time, value) keys with finite-difference tangents: C1 everywhere, so
// the camera accelerates and slows down without steps. The end keys keep their own slope.
float curve(std::initializer_list<vec2> keys, float t) {
    const vec2* k = keys.begin();
    const int n = static_cast<int>(keys.size());
    if (t <= k[0].x) return k[0].y;
    if (t >= k[n - 1].x) return k[n - 1].y;
    int i = 0;
    while (i + 2 < n && t >= k[i + 1].x) ++i;
    auto slope = [&](int a, int b) { return (k[b].y - k[a].y) / (k[b].x - k[a].x); };
    const float h = k[i + 1].x - k[i].x, d = slope(i, i + 1);
    const float m0 = i > 0 ? slope(i - 1, i + 1) : d, m1 = i + 2 < n ? slope(i, i + 2) : d;
    const float u = (t - k[i].x) / h, u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * k[i].y + (u3 - 2 * u2 + u) * h * m0 + (-2 * u3 + 3 * u2) * k[i + 1].y + (u3 - u2) * h * m1;
}

glm::quat lookRotation(const vec3& fwd) {
    const vec3 f = glm::normalize(fwd), r = glm::normalize(glm::cross(f, vec3(0, 1, 0)));
    return glm::quat_cast(glm::mat3(r, glm::cross(r, f), -f));
}
} // namespace

void SilentHillEvent::bind(const std::vector<vec3>* route, std::function<float(float, float)> ground, const vec3& sign) {
    if (!route || route->size() < 1400) return;
    m_route = route;
    m_ground = std::move(ground);
    m_sign = sign;
}

vec3 SilentHillEvent::centre(float s) const {
    const auto& r = *m_route;
    vec3 sum(0.0f);
    for (int k = -2; k <= 2; ++k) {   // 5 m average: no kinks from the 1 m samples
        const float x = std::clamp(s + static_cast<float>(k), 0.0f, static_cast<float>(r.size() - 2));
        const size_t i = static_cast<size_t>(x);
        sum += glm::mix(r[i], r[i + 1], x - static_cast<float>(i));
    }
    return sum / 5.0f;
}

vec2 SilentHillEvent::tangent(float s) const {
    const vec3 d = centre(s + 2.0f) - centre(s - 2.0f);
    return glm::normalize(vec2(d.x, d.z));
}

vec3 SilentHillEvent::road(float s, float lateral, float height) const {
    const vec2 t = tangent(s);
    return centre(s) + vec3(t.y * lateral, height, -t.x * lateral);
}

SilentHillEvent::Place SilentHillEvent::locate(const vec3& p, float hint) const {
    const auto& r = *m_route;
    auto search = [&](int a, int b, int stepBy) {
        int best = a;
        float d2 = 1e18f;
        for (int i = std::max(a, 0); i <= std::min(b, static_cast<int>(r.size()) - 2); i += stepBy) {
            const float x = r[i].x - p.x, z = r[i].z - p.z, y = (r[i].y - p.y) * 2.0f;   // the hairpins lie above each other
            if (x * x + z * z + y * y < d2) { d2 = x * x + z * z + y * y; best = i; }
        }
        return best;
    };
    int i = hint >= 0.0f ? search(static_cast<int>(hint) - 30, static_cast<int>(hint) + 30, 1) : -1;
    if (i < 0 || glm::distance(r[i], p) > 25.0f) { i = search(0, static_cast<int>(r.size()), 16); i = search(i - 16, i + 16, 1); }
    Place out;
    const vec2 q(p.x, p.z), a(r[i].x, r[i].z), t = tangent(static_cast<float>(i));
    out.s = static_cast<float>(i) + glm::dot(q - a, t);
    out.lateral = glm::dot(q - a, vec2(t.y, -t.x));
    out.distance = glm::distance(r[i], p);
    return out;
}

// how thick the fog wants to be at a station: full around the sign, gone well away from it
float SilentHillEvent::regionFog(float s) const {
    if (s < kSign) return m_done || m_phase == Phase::Running ? ramp(s, 190.0f, 330.0f) : 0.12f * ramp(s, 260.0f, kRegion) + 0.68f * ramp(s, kRegion, kSign - 30.0f);
    return 1.0f - ramp(s, 930.0f, 1260.0f);
}

void SilentHillEvent::replay(vec3& position, float& yawDeg, float station, float speed) {
    position = road(station, kLane, 0.10f);
    const vec2 t = tangent(station + 1.0f);
    yawDeg = glm::degrees(std::atan2(t.x, t.y));
    m_phase = Phase::PreRoll;
    m_runUp = speed;
    m_done = m_skipping = m_inRegion = m_wet = false;
    m_t = m_fog = m_rain = m_rainT = m_integral = 0.0f;
    m_laneRef = kLane;
    m_s = m_lastS = -1.0f;
    m_black = 1.0f;
}

// Pure pursuit along the centreline with a speed controller that also keeps the timetable: the
// car reaches the sign kArrive seconds after the start whatever speed the player came with.
void SilentHillEvent::drive(float dt, const Car& car) {
    const float v = std::max(car.speed, 0.0f);
    m_laneRef += std::clamp(kLane - m_laneRef, -0.9f * dt, 0.9f * dt);   // drifts back into its lane
    const float look = std::clamp(5.5f + 0.5f * v, 7.0f, 15.0f);
    const vec3 aim = road(m_s + look, m_laneRef, 0.0f);
    const vec2 f = glm::normalize(vec2(car.forward.x, car.forward.z)), to = vec2(aim.x, aim.z) - vec2(car.position.x, car.position.z);
    const float L = std::max(glm::length(to), 2.0f);
    const float ang = std::atan2(f.x * to.y - f.y * to.x, glm::dot(f, to));
    const float wheel = std::atan(2.0f * 2.95f * std::sin(ang) / L);                 // bicycle model, 2.95 m wheelbase
    m_pedals.steer = std::clamp(wheel / glm::radians(32.0f) * (1.0f + v * 0.025f), -1.0f, 1.0f);   // undoes the speed limit of CarController

    const float base = m_phase == Phase::PreRoll ? m_runUp : cruise();
    float want = base;
    if (m_phase == Phase::Running) want += std::clamp((kSign + cruise() * (m_t - kArrive) - m_s) * 0.35f, -2.0f, 2.5f);
    want = std::max(want, v - 1.4f);                                                  // ease off a fast arrival: no emergency stop
    const float err = want - v;
    m_integral = std::clamp(m_integral + err * dt * 0.12f, -0.1f, 0.45f);
    float u = 0.12f + 0.30f * err + m_integral;
    if (v > base + 2.0f) u = -std::clamp(0.10f + (v - base) * 0.022f, 0.0f, 0.42f);
    m_throttle += std::clamp(std::clamp(u, 0.0f, 0.6f) - m_throttle, -2.5f * dt, 0.8f * dt);   // a calm right foot
    m_pedals.forward = u < 0.0f ? 0.0f : m_throttle;
    m_pedals.brake = std::clamp(-u, 0.0f, 0.5f);
}

SilentHillEvent::Events SilentHillEvent::step(float dt, const Car& car, bool driving, const vec3& eye, double narration, bool input) {
    Events ev;
    if (!m_route) return ev;
    const vec3 where = driving ? car.position : eye;
    const bool jumped = m_s >= 0.0f && m_lastS >= 0.0f && std::abs(m_s - m_lastS) > 60.0f;
    m_lastS = m_s;
    const Place at = locate(where, m_s);
    m_s = at.s;
    m_lat = at.lateral;
    const bool near = at.distance < 90.0f;

    // ---- the region: entered by driving uphill past the first wisps of fog
    const vec2 t = tangent(m_s);
    const float along = glm::dot(vec2(car.forward.x, car.forward.z), t);
    const bool uphill = driving && car.speed > 2.0f && along > 0.6f && std::abs(m_lat) < 6.0f;
    if (!m_inRegion && uphill && m_s > kRegion && m_s < kSign - 20.0f) { m_inRegion = ev.entered = true; }
    float fogWant = m_inRegion && near ? regionFog(m_s) : 0.0f;
    if (m_phase == Phase::Running) fogWant = std::max(fogWant, 0.62f + 0.38f * ramp(m_t, 1.0f, 12.0f));
    m_fog += std::clamp(fogWant - m_fog, -dt / 9.0f, dt / 6.5f);

    // ---- the trigger: one clean approach, predicted to reach the sign in kArrive seconds
    if (driving && uphill && !m_done && (m_phase == Phase::Idle || m_phase == Phase::PreRoll)) {
        const float v = car.speed, dv = v - cruise();
        const float ahead = cruise() * kArrive + (dv > 0.0f ? dv * dv / (2.0f * 2.6f) : -dv * dv / (2.0f * 1.6f));
        const float left = kSign - m_s;
        if (left > 42.0f && left <= std::clamp(ahead, 58.0f, 118.0f) && v < 42.0f) {
            m_phase = Phase::Running;
            m_t = 0.0f;
            m_shot = -1;
            m_integral = 0.1f;
            m_laneRef = std::clamp(m_lat, -2.2f, 2.4f);
            m_done = ev.started = true;
            LOG_INFO("silent hill: sequence starts %.0f m before the sign at %.1f km/h (station %.1f, lateral %.2f)", left, v * 3.6f, m_s, m_lat);
        }
    }

    // ---- the clock follows the narration (it never jumps: at most half speed faster or slower)
    if (m_phase == Phase::Running) {
        m_t += dt;
        if (narration > 0.0) m_t += std::clamp((static_cast<float>(narration) - m_t) * 2.0f * dt, -0.5f * dt, 0.5f * dt);
    }
    if (m_skipping) {
        m_black += dt / 0.35f;
        if (m_black >= 1.0f) {
            m_black = 1.0f;
            m_skipping = false;
            m_done = true;
            m_inRegion = true;
            m_wet = true;
            m_phase = Phase::HandOver;
            m_handT = 0.0f;
            ev.finished = ev.skipped = true;
        }
    } else m_black = std::max(0.0f, m_black - dt / 0.8f);
    if (m_phase == Phase::Running && m_t >= kLength) {
        m_phase = Phase::HandOver;
        m_handT = 0.0f;
        ev.finished = true;
    }
    if (m_phase == Phase::HandOver) {   // the wheel is the player's at the first touch, or after a moment
        m_handT += dt;
        if (input || m_handT > 3.0f || !driving) m_phase = Phase::Idle;
    }
    if (!driving && m_phase != Phase::Idle) m_phase = Phase::Idle;
    if (steering()) drive(dt, car);

    // ---- rain: first drops as the camera leaves the forest, steady by the end, then for as long
    // as the car stays in the region
    if (m_phase == Phase::Running && m_t > kRainStart) m_wet = true;
    if (m_wet) m_rainT += dt;
    float rainWant = 0.0f;
    if (m_wet && near && m_inRegion)
        rainWant = curve({{0.0f, 0.0f}, {3.0f, 0.10f}, {6.5f, 0.42f}, {10.5f, 0.80f}, {16.0f, 0.92f}}, m_rainT) * std::min(1.0f, regionFog(m_s) * 1.3f);
    m_rain += std::clamp(rainWant - m_rain, -dt / 14.0f, dt / 5.0f);

    if (jumped && m_phase == Phase::Idle) { m_fog = fogWant; m_rain = rainWant; }   // a teleport (viewpoints): no fog carried along
    if (m_inRegion && m_phase == Phase::Idle && fogWant <= 0.0f && m_fog <= 0.0f && m_rain <= 0.0f) {
        m_inRegion = m_wet = false;
        m_rainT = 0.0f;
        ev.left = true;
    }
    return ev;
}

float SilentHillEvent::viewWeight() const {
    if (m_phase != Phase::Running) return 0.0f;
    return ramp(m_t, 0.5f, 4.6f) * (1.0f - ramp(m_t, 43.4f, 47.4f));
}

float SilentHillEvent::letterbox() const {
    if (m_phase != Phase::Running) return 0.0f;
    return ramp(m_t, 0.3f, 2.8f) * (1.0f - ramp(m_t, 45.6f, 47.9f));
}

SilentHillEvent::Pose SilentHillEvent::view(const Pose& game, bool& cut) {
    cut = false;
    m_blur = 0.0f;
    const float w = viewWeight();
    if (w <= 0.0f) { m_shot = -1; return game; }
    const float t = m_t;
    const int shot = t < 12.6f ? 0 : t < 23.0f ? 1 : t < 33.4f ? 2 : 3;
    cut = shot != m_shot && m_shot >= 0;
    m_shot = shot;

    vec3 eye(0.0f), dir(0.0f, 0.0f, 1.0f);
    float fov = 50.0f;
    const vec3 carAt = road(m_s, m_lat, 0.7f);
    if (shot == 0) {
        // The drone: up behind the car, then down to the sign, where it stays while the tail
        // lamps go on into the fog.
        const float ds = curve({{0.0f, -7.5f}, {3.5f, -12.5f}, {6.0f, -14.0f}, {8.2f, -17.0f}, {10.2f, -27.0f}, {12.6f, -45.0f}}, t);
        const float lat = curve({{0.0f, 1.75f}, {3.5f, 2.5f}, {6.0f, 1.5f}, {8.2f, 0.3f}, {12.6f, -0.9f}}, t);
        const float h = curve({{0.0f, 2.4f}, {3.5f, 5.2f}, {6.0f, 6.2f}, {8.2f, 4.4f}, {10.2f, 3.1f}, {12.6f, 2.6f}}, t);
        eye = road(m_s + ds, lat, h);
        const vec3 toCar = glm::normalize(road(m_s + 8.0f, 0.8f, 0.8f) - eye), toSign = glm::normalize(m_sign - eye);
        const float k = curve({{0.0f, 0.0f}, {3.5f, 0.04f}, {6.0f, 0.30f}, {8.2f, 0.56f}, {10.2f, 0.74f}, {12.6f, 0.80f}}, t);
        dir = glm::mix(toCar, toSign, k);
        fov = curve({{0.0f, 58.0f}, {4.0f, 54.0f}, {8.2f, 46.0f}, {12.6f, 38.0f}}, t);
        m_focus = glm::mix(glm::distance(eye, carAt), glm::distance(eye, m_sign), ramp(t, 6.0f, 9.0f));
        m_blur = 2.2f * ramp(t, 5.0f, 9.0f);
    } else if (shot == 1) {
        // High above the bends, drawing back and up until the car is a light in the trees.
        const float ds = curve({{12.6f, -13.0f}, {17.5f, -17.0f}, {23.0f, -24.0f}}, t);
        const float lat = curve({{12.6f, -1.5f}, {17.5f, 0.5f}, {23.0f, 2.0f}}, t);
        const float h = curve({{12.6f, 9.0f}, {17.5f, 12.0f}, {23.0f, 16.5f}}, t);
        eye = road(m_s + ds, lat, h);
        dir = road(m_s + curve({{12.6f, 6.0f}, {23.0f, 9.0f}}, t), 0.5f, 0.5f) - eye;
        fov = curve({{12.6f, 50.0f}, {23.0f, 56.0f}}, t);
        m_focus = glm::distance(eye, carAt);
    } else if (shot == 2) {
        // The forest. The car's lights pass behind the trunks and are gone; the camera turns away
        // from the road, drifts between the trees and looks up into the crowns.
        const vec3 a(95.0f, 0.0f, -511.0f), b(98.6f, 0.0f, -513.4f);
        const float u = curve({{23.0f, 0.0f}, {33.4f, 1.0f}}, t);
        vec3 p = glm::mix(a, b, u);
        const float g0 = m_ground ? m_ground(a.x, a.z) : 40.0f, g1 = m_ground ? m_ground(b.x, b.z) : 40.0f;
        p.y = glm::mix(g0, g1, u) + curve({{23.0f, 1.5f}, {33.4f, 2.3f}}, t);
        eye = p;
        const float yaw = glm::radians(curve({{23.0f, 76.0f}, {25.5f, 68.0f}, {29.5f, 40.0f}, {33.4f, 26.0f}}, t)), pitch = glm::radians(curve({{23.0f, 1.0f}, {27.0f, 5.0f}, {33.4f, 17.0f}}, t));
        dir = vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
        fov = 46.0f;
        m_focus = 10.0f;
        m_blur = 4.0f;
    } else {
        // Low beside the rear wheel while the rain starts, then round and back behind the car.
        const float ds = curve({{33.4f, -6.4f}, {39.0f, -4.6f}, {43.4f, -4.2f}, {47.4f, -7.0f}}, t);
        const float lat = curve({{33.4f, -2.3f}, {39.0f, -2.7f}, {43.4f, -2.2f}, {47.4f, 0.8f}}, t);
        const float h = curve({{33.4f, 0.55f}, {39.0f, 0.70f}, {43.4f, 1.05f}, {47.4f, 2.2f}}, t);
        eye = road(m_s + ds, lat, h);
        dir = road(m_s + curve({{33.4f, 0.2f}, {39.0f, 0.5f}, {43.4f, 1.4f}, {47.4f, 5.0f}}, t), 1.6f, curve({{33.4f, 0.75f}, {43.4f, 0.80f}, {47.4f, 1.1f}}, t)) - eye;
        fov = curve({{33.4f, 38.0f}, {43.4f, 42.0f}, {47.4f, 56.0f}}, t);
        m_focus = glm::distance(eye, carAt);
        m_blur = 4.5f * (1.0f - ramp(t, 42.5f, 45.5f));
    }
    // a trace of life in the mount (a few millimetres, slow)
    eye += vec3(std::sin(t * 1.31f) + 0.5f * std::sin(t * 2.17f + 1.0f), std::sin(t * 1.73f + 2.0f) + 0.4f * std::sin(t * 2.9f), std::sin(t * 1.11f + 4.0f)) * 0.008f;
    if (m_ground) eye.y = std::max(eye.y, m_ground(eye.x, eye.z) + 0.40f);

    Pose out{eye, lookRotation(dir), fov};
    if (w < 1.0f) {
        out.position = glm::mix(game.position, out.position, w);
        out.rotation = glm::slerp(game.rotation, glm::dot(game.rotation, out.rotation) < 0.0f ? -out.rotation : out.rotation, w);
        out.fov = glm::mix(game.fov, out.fov, w);
        m_blur *= w;
    }
    return out;
}

void SilentHillEvent::appendFogLights(std::vector<FxSprite>& out, const glm::mat4& body, const vec3& eye, bool lights, float brake) const {
    const float k = m_fog;
    if (k <= 0.01f) return;
    auto halo = [&](const vec3& p, const vec3& color, float size, float level, float kind = 30.0f) {
        const vec3 to = eye - p;
        const float d = glm::length(to);
        if (d < 0.6f || d > 110.0f) return;
        FxSprite s;
        s.posSize = glm::vec4(p + to / d * std::min(0.6f, d * 0.2f), size * (1.0f + d * 0.012f));
        s.color = glm::vec4(color * level * k, 1.0f);
        s.axisU = glm::vec4(0.0f, 0.0f, 0.0f, static_cast<float>(FxKind::Glow));
        s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, kind);   // fx.frag: 30 a lamp's halo, 31 a glow without a core
        out.push_back(s);
    };
    const vec3 fwd = glm::normalize(vec3(body[2]));
    if (lights) {
        const vec3 toEye = glm::normalize(eye - vec3(body * glm::vec4(0.0f, 0.7f, 0.0f, 1.0f)));
        for (float side : {0.72f, -0.72f}) {
            const vec3 lamp = vec3(body * glm::vec4(side, 0.70f, 2.46f, 1.0f));
            const vec3 axis = glm::normalize(vec3(body * glm::vec4(side * 0.04f, -0.030f, 1.0f, 0.0f)));
            const float length = 20.0f;
            FxSprite s;
            s.posSize = glm::vec4(lamp + axis * (0.5f * length), 3.4f);      // half width at the far end
            s.color = glm::vec4(vec3(0.92f, 0.96f, 1.0f) * 0.85f * k, 1.0f);
            s.axisU = glm::vec4(axis * (0.5f * length), static_cast<float>(FxKind::Glow));
            s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, 20.0f);                    // fx.frag: a beam in the fog
            out.push_back(s);
            halo(lamp, vec3(0.92f, 0.96f, 1.0f), 1.7f, 4.5f * std::pow(std::max(glm::dot(toEye, fwd) + 0.25f, 0.0f), 1.5f));
            halo(vec3(body * glm::vec4(side * 1.02f, 0.86f, -2.42f, 1.0f)), vec3(1.0f, 0.06f, 0.035f), 1.15f,
                 (1.1f + 1.6f * brake) * std::max(glm::dot(toEye, -fwd), 0.0f) * std::clamp(0.75f + 1.3f * glm::dot(toEye, vec3(body[0])) * glm::sign(side), 0.0f, 1.0f));
        }
        halo(vec3(body * glm::vec4(0.0f, 1.3f, 9.0f, 1.0f)), vec3(0.92f, 0.96f, 1.0f), 5.5f, 1.2f, 31.0f);
        if (!out.empty() && out.back().axisV.w == 31.0f) out.back().axisV = glm::vec4(glm::normalize(vec3(body[1])) * 1.3f, 31.0f);   // the fog lit ahead of the car
    }
    const vec2 t = tangent(kSign);
    for (float x : {-0.72f, 0.72f}) halo(m_sign + vec3(-t.y * x, 0.95f, t.x * x), vec3(1.0f, 0.70f, 0.38f), 1.5f, 1.3f);
}

} // namespace sv
