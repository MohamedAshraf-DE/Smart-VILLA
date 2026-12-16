#pragma once
// Phase 9.1: the arrival at the town sign on the mountain road.
//
// Driving uphill towards the sign, the fog thickens over the last 120 m; when the car will reach
// the sign in about eight seconds, a 48 s sequence takes over: an autopilot keeps the car on the
// road at 38 km/h, the camera follows splines laid out along the road, the user's local narration
// plays from 1:42 and rain sets in. The shots are cut to the voice:
//
//     0.0   chase camera rises behind the car        "..." from 1.2 s
//     4-12  drone down to the sign; it is named at 6.2 s, the car passes it at 8.2 s
//    12-23  high over the bends
//    23-33  the forest, without the car               (music only, 25-39 s)
//    33-43  low beside the rear wheel, the rain starts; second voice from 39 s
//    43-48  back behind the car; the sentence ends at 47.6 s
//
// Everything is simulated and rendered live. The class holds no GL, audio or input: the
// application passes the state in and applies the pedals, the view and the weather it returns.
#include "render/Effects.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <vector>

namespace sv {

class SilentHillEvent {
public:
    enum class Phase { Idle, PreRoll, Running, HandOver };   // PreRoll: the replay's run-up to the trigger

    struct Car { glm::vec3 position{0.0f}, forward{0.0f, 0.0f, 1.0f}; float speed = 0.0f; };
    struct Pose { glm::vec3 position{0.0f}; glm::quat rotation{1, 0, 0, 0}; float fov = 60.0f; };
    struct Pedals { float forward = 0.0f, steer = 0.0f, brake = 0.0f; };
    // what happened in this step (each is true once)
    struct Events { bool entered = false, started = false, finished = false, skipped = false, left = false; };

    void bind(const std::vector<glm::vec3>* route, std::function<float(float, float)> ground, const glm::vec3& sign);
    bool ready() const { return m_route != nullptr; }

    // driving: the player is at the wheel; eye: where the listener is when nobody drives;
    // narration: seconds of the recording played (< 0: none); input: the player touched the controls
    Events step(float dt, const Car& car, bool driving, const glm::vec3& eye, double narration, bool input);
    void skip() { if (m_phase == Phase::PreRoll || m_phase == Phase::Running) m_skipping = true; }
    // replay: where the car starts (rolling at cruise()) and the state cleared for a fresh run
    void replay(glm::vec3& position, float& yawDeg, float station = 304.0f, float speed = cruise());
    void follow(float dt, const Car& car) { drive(dt, car); }   // demonstrations: the autopilot without the sequence
    bool done() const { return m_done; }                        // played (or skipped) in this session

    Phase phase() const { return m_phase; }
    bool cinematic() const { return m_phase == Phase::Running; }
    bool steering() const { return m_phase != Phase::Idle; }    // the autopilot has the wheel
    const Pedals& pedals() const { return m_pedals; }
    float time() const { return m_t; }
    float station() const { return m_s; }
    float lateral() const { return m_lat; }
    static constexpr float cruise() { return 10.5f; }   // 38 km/h: second gear holds, the bends stay gentle

    // the view: 0 = the player's driving camera, 1 = the sequence's own
    float viewWeight() const;
    Pose view(const Pose& gameplay, bool& cut);                  // blended; cut: a new shot starts here
    float focusDistance() const { return m_focus; }
    float blur() const { return m_blur; }                        // depth of field radius at 1080p (px)
    float letterbox() const;                                     // 0..1
    float black() const { return m_black; }

    // the weather of the region, 0..1
    float fog() const { return m_fog; }
    float rain() const { return m_rain; }

    // light scattered by the fog: the headlights' beams, halos of the lamps and the sign's lights
    void appendFogLights(std::vector<FxSprite>& out, const glm::mat4& body, const glm::vec3& eye, bool lights, float brake) const;

private:
    struct Place { float s = 0.0f, lateral = 0.0f, distance = 1e9f; };
    Place locate(const glm::vec3& p, float hint) const;
    glm::vec3 centre(float s) const;                             // smoothed centreline
    glm::vec2 tangent(float s) const;
    glm::vec3 road(float s, float lateral, float height) const;  // lateral + = left
    void drive(float dt, const Car& car);
    float regionFog(float s) const;

    const std::vector<glm::vec3>* m_route = nullptr;
    std::function<float(float, float)> m_ground;
    glm::vec3 m_sign{0.0f};
    Phase m_phase = Phase::Idle;
    float m_t = 0.0f, m_s = -1.0f, m_lat = 0.0f, m_lastS = -1.0f, m_handT = 0.0f;
    bool m_done = false, m_inRegion = false, m_skipping = false, m_wet = false;
    int m_shot = -1;
    Pedals m_pedals;
    float m_runUp = cruise();   // speed of the replay's run-up
    float m_throttle = 0.0f;
    float m_integral = 0.0f, m_laneRef = 1.75f;
    float m_fog = 0.0f, m_rain = 0.0f, m_rainT = 0.0f, m_black = 0.0f, m_focus = 20.0f, m_blur = 0.0f;
};

} // namespace sv
