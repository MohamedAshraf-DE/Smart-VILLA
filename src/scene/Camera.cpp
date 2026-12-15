#include "scene/Camera.h"

#include <GL/freeglut.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace sv {

static float easeInOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

static float shortestYaw(float from, float to) {
    float d = std::fmod(to - from + 540.0f, 360.0f) - 180.0f;
    return from + d;
}

// Catmull-Rom spline: passes through p1 (t=0) and p2 (t=1) with C1 continuity.
template <typename T>
static T catmullRom(const T& p0, const T& p1, const T& p2, const T& p3, float t) {
    float t2 = t * t, t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

glm::vec3 Camera::forward() const {
    float y = glm::radians(m_yaw), p = glm::radians(m_pitch);
    return glm::vec3(std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p));
}

glm::mat4 Camera::view() const {
    const glm::vec3 f = forward();
    glm::vec3 up(0, 1, 0);
    if (m_roll != 0.0f) {   // level up vector turned about the view direction
        glm::vec3 right = glm::cross(f, up);
        if (glm::dot(right, right) > 1e-8f) {
            glm::vec3 level = glm::normalize(glm::cross(glm::normalize(right), f));
            up = glm::angleAxis(glm::radians(m_roll), f) * level;
        }
    }
    return glm::lookAt(m_position, m_position + f, up);
}

glm::mat4 Camera::projection(float aspect) const {
    return glm::perspective(glm::radians(m_fov), aspect, nearPlane, farPlane);
}

const char* Camera::modeName() const {
    switch (m_mode) {
        case Mode::FirstPerson: return noclip ? "Free fly" : "First person";
        case Mode::Orbit: return "Orbit";
        case Mode::Cinematic: return "Cinematic";
        case Mode::Follow: return "Driving";
    }
    return "";
}

void Camera::setMode(Mode m) {
    if (m == Mode::Orbit && m_mode != Mode::Orbit) {
        // orbit around the point 4 m in front of the current view
        m_distance = 4.0f;
        m_target = m_position + forward() * m_distance;
    }
    if (m == Mode::FirstPerson && m_mode == Mode::Orbit && !noclip)
        m_groundValid = false;   // re-find the floor under the camera
    m_mode = m;
    if (m != Mode::Follow) m_roll = 0.0f;
}

void Camera::setPose(const glm::vec3& pos, float yawDeg, float pitchDeg, float rollDeg) {
    m_position = pos; m_yaw = yawDeg; m_pitch = pitchDeg; m_roll = rollDeg;
    m_transition = false;
    m_groundValid = false;
}

void Camera::flyTo(const CameraBookmark& b, float seconds) {
    if (m_mode == Mode::Cinematic || m_mode == Mode::Orbit) m_mode = Mode::FirstPerson;
    m_transition = true;
    m_tTime = 0.0f; m_tDuration = seconds;
    m_fromPos = m_position; m_toPos = b.position;
    m_fromYaw = m_yaw; m_toYaw = shortestYaw(m_yaw, b.yawDeg);
    m_fromPitch = m_pitch; m_toPitch = b.pitchDeg;
    m_fromFov = m_fov; m_toFov = b.fovDeg;
}

void Camera::startCinematic(const std::vector<CameraBookmark>& path, float secondsPerSegment, bool loop) {
    if (path.size() < 2) return;
    m_path = path;
    // unwrap yaw so interpolation never spins the long way round
    for (size_t i = 1; i < m_path.size(); ++i) m_path[i].yawDeg = shortestYaw(m_path[i - 1].yawDeg, m_path[i].yawDeg);
    m_pathTime = 0.0f;
    m_segmentSeconds = secondsPerSegment;
    m_loop = loop;
    if (m_mode != Mode::Cinematic) m_modeBeforeCinematic = m_mode;
    m_mode = Mode::Cinematic;
    m_transition = false;
}

void Camera::update(const Input& in, float dt, const Scene& scene) {
    if (m_transition) { updateTransition(dt); m_groundValid = false; return; }
    switch (m_mode) {
        case Mode::FirstPerson: updateFirstPerson(in, dt, scene); break;
        case Mode::Orbit: updateOrbit(in, dt); break;
        case Mode::Cinematic: updateCinematic(dt); break;
        case Mode::Follow: break;
    }
}

// 'from' (the current position): a collider that already overlaps it is ignored, so a
// door that swings shut onto the player, or a car parked against them, never traps them.
bool Camera::collides(const glm::vec3& p, float feetY, const std::vector<Collider>& colliders, const glm::vec3* from) const {
    float feet = feetY + 0.30f;             // ignore anything lower than a 30 cm step
    float head = feetY + eyeHeight + 0.10f;
    auto overlaps = [&](const Collider& c, const glm::vec3& q) {
        float cx = std::clamp(q.x, c.box.min.x, c.box.max.x);
        float cz = std::clamp(q.z, c.box.min.z, c.box.max.z);
        float dx = q.x - cx, dz = q.z - cz;
        return dx * dx + dz * dz < radius * radius;
    };
    for (const Collider& c : colliders) {
        if (!c.enabled || c.box.max.y < feet || c.box.min.y > head) continue;
        if (overlaps(c, p) && !(from && overlaps(c, *from))) return true;
    }
    return false;
}

void Camera::updateFirstPerson(const Input& in, float dt, const Scene& scene) {
    const std::vector<Collider>& colliders = scene.colliders;
    if (!noclip) {
        if (!m_groundValid) {   // after a teleport / bookmark: the floor just below the eye
            m_groundY = scene.groundHeight(m_position.x, m_position.z, m_position.y - eyeHeight);
            m_groundValid = true;
            if (placeWalker) placeWalker({m_position.x, m_groundY, m_position.z});
        }
        // Eye height eases towards the floor (stairs feel like steps, not a lift); the
        // collision test always uses the true floor so a lagging eye never blocks a step.
        float target = m_groundY + eyeHeight;
        float k = 1.0f - std::exp(-dt * (target > m_position.y ? 14.0f : 10.0f));
        m_position.y += (target - m_position.y) * k;
    }
    const float sens = 0.12f;
    m_yaw += in.mouseDelta.x * sens;
    m_pitch = std::clamp(m_pitch - in.mouseDelta.y * sens, -85.0f, 85.0f);
    float turn = 90.0f * dt;
    if (in.specialDown[GLUT_KEY_LEFT]) m_yaw -= turn;
    if (in.specialDown[GLUT_KEY_RIGHT]) m_yaw += turn;
    if (in.specialDown[GLUT_KEY_UP]) m_pitch = std::min(85.0f, m_pitch + turn);
    if (in.specialDown[GLUT_KEY_DOWN]) m_pitch = std::max(-85.0f, m_pitch - turn);

    float speed = in.shift ? 4.5f : in.ctrl ? 0.6f : 1.8f;   // m/s
    glm::vec3 fwd = forward();
    glm::vec3 flat = glm::normalize(glm::vec3(fwd.x, 0.0f, fwd.z));
    glm::vec3 right = glm::normalize(glm::cross(flat, glm::vec3(0, 1, 0)));
    glm::vec3 dir(0.0f);
    glm::vec3 ahead = noclip ? fwd : flat;
    if (in.key('w')) dir += ahead;
    if (in.key('s')) dir -= ahead;
    if (in.key('d')) dir += right;
    if (in.key('a')) dir -= right;
    if (noclip) {
        if (in.key(' ')) dir.y += 1.0f;
        if (in.key('c')) dir.y -= 1.0f;
    }
    if (walker && !noclip) {
        // Jolt character: gravity, sliding, stair stepping and doors all happen in physics;
        // the camera takes the capsule's x/z directly and eases its eye towards feet + eye height.
        glm::vec3 v = glm::dot(dir, dir) > 1e-6f ? glm::normalize(dir) * speed : glm::vec3(0.0f);
        glm::vec3 feet = walker(v, dt);
        m_position.x = feet.x;
        m_position.z = feet.z;
        m_groundY = feet.y;
        return;
    }
    if (glm::dot(dir, dir) < 1e-6f) return;
    glm::vec3 step = glm::normalize(dir) * speed * dt;

    if (noclip) { m_position += step; m_groundValid = false; return; }
    // Axis-separated collision response: try X, then Z, so the camera slides along walls.
    // A move is also refused where the floor would rise by more than one step.
    // A move is refused, too, where the floor would DROP by more than 1.5 m: storeys are
    // 3.6 m apart, so a footstep over a joint or a slab edge can never fall through a floor
    // (terrain banks and the terrace edge drop at most ~1 m and stay walkable).
    auto tryMove = [&](glm::vec3 p) {
        float g = scene.groundHeight(p.x, p.z, m_groundY);
        if (g < m_groundY - 1.5f) return false;
        if (collides(p, std::max(g, m_groundY), colliders, &m_position)) return false;
        m_position.x = p.x; m_position.z = p.z;
        m_groundY = g;
        return true;
    };
    tryMove(m_position + glm::vec3(step.x, 0.0f, 0.0f));
    tryMove(m_position + glm::vec3(0.0f, 0.0f, step.z));
}

void Camera::updateOrbit(const Input& in, float dt) {
    if (in.mouseDown[0]) {
        m_yaw += in.mouseDelta.x * 0.25f;
        m_pitch = std::clamp(m_pitch - in.mouseDelta.y * 0.25f, -89.0f, 89.0f);
    }
    glm::vec3 fwd = forward();
    glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 1, 0)));
    glm::vec3 up = glm::cross(right, fwd);
    if (in.mouseDown[2]) {
        float k = m_distance * 0.0015f;
        m_target += (-right * in.mouseDelta.x + up * in.mouseDelta.y) * k;
    }
    m_distance = std::clamp(m_distance * std::pow(0.88f, in.wheel), 0.5f, 60.0f);
    float pan = 2.0f * dt * (in.shift ? 3.0f : 1.0f);
    glm::vec3 flat = glm::normalize(glm::vec3(fwd.x, 0, fwd.z));
    if (in.key('w')) m_target += flat * pan;
    if (in.key('s')) m_target -= flat * pan;
    if (in.key('d')) m_target += right * pan;
    if (in.key('a')) m_target -= right * pan;
    if (in.key(' ')) m_target.y += pan;
    if (in.key('c')) m_target.y -= pan;
    m_position = m_target - forward() * m_distance;
}

void Camera::updateTransition(float dt) {
    m_tTime += dt;
    float t = easeInOutCubic(m_tTime / m_tDuration);
    m_position = glm::mix(m_fromPos, m_toPos, t);
    m_yaw = glm::mix(m_fromYaw, m_toYaw, t);
    m_pitch = glm::mix(m_fromPitch, m_toPitch, t);
    m_fov = glm::mix(m_fromFov, m_toFov, t);
    if (m_tTime >= m_tDuration) m_transition = false;
}

void Camera::updateCinematic(float dt) {
    m_pathTime += dt;
    int segs = static_cast<int>(m_path.size()) - 1;
    float total = segs * m_segmentSeconds;
    if (m_pathTime >= total) {
        if (!m_loop) { m_mode = m_modeBeforeCinematic; return; }
        m_pathTime = std::fmod(m_pathTime, total);
    }
    float s = m_pathTime / m_segmentSeconds;
    int i = std::min(static_cast<int>(s), segs - 1);
    float t = s - i;
    // ease each segment slightly for a dolly-like feel
    t = 0.5f - 0.5f * std::cos(t * 3.14159265f) * 0.6f - 0.2f * (1.0f - 2.0f * t);
    t = std::clamp(t, 0.0f, 1.0f);
    auto at = [&](int k) { return m_path[std::clamp(k, 0, segs)]; };
    CameraBookmark a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
    m_position = catmullRom(a.position, b.position, c.position, d.position, t);
    m_yaw = catmullRom(a.yawDeg, b.yawDeg, c.yawDeg, d.yawDeg, t);
    m_pitch = catmullRom(a.pitchDeg, b.pitchDeg, c.pitchDeg, d.pitchDeg, t);
    m_fov = catmullRom(a.fovDeg, b.fovDeg, c.fovDeg, d.fovDeg, t);
}

} // namespace sv
