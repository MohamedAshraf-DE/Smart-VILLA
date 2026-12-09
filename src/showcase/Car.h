#pragma once
// Phase 5: the drivable Mercedes-AMG GT 63.
//
// The imported model keeps its look; physics drives it. A Jolt VehicleConstraint
// (PhysicsWorld) simulates the body, suspension, engine, gearbox and tyres; every frame
// this controller copies the body pose onto the car's scene node and each wheel's
// steer + spin + suspension travel onto the wheel nodes (brake calipers follow the
// steering but do not spin). Head lamps are two spot lights moved with the body; the
// tail-lamp material glows brighter while braking.
//
// Wheel node transform (GRAPHICS_MATH.md section 20):
//   local = P^-1 * W_i * T(-c_i) * P * M0
// W_i = Jolt's wheel transform in body space, c_i = wheel centre in the model at rest,
// P = parent-of-wheel -> model space, M0 = the node's original local matrix.
#include "audio/EngineSound.h"
#include "core/Input.h"
#include "physics/PhysicsWorld.h"
#include "render/Material.h"
#include "scene/Camera.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>

namespace sv {

class CarController {
public:
    // car = the placed car node (model faces +Z); lightGroup = head / tail lamp circuit.
    bool bind(Scene& scene, SceneNode* car, PhysicsWorld& physics, int lightGroup);
    bool bound() const { return m_car != nullptr; }

    // driving: player input goes to the car, otherwise it is parked (hand brake).
    // Per frame: control() before the physics step (driver input -> Jolt), pose() after it
    // (interpolated body and wheel pose -> model nodes, lamps, engine sound).
    void control(float dt, const Input& in, bool driving);
    void pose(Scene& scene, bool driving);
    void update(float dt, const Input& in, bool driving, Scene& scene) { control(dt, in, driving); pose(scene, driving); }
    // chase (default) or driver's-seat camera; mouse drag looks around briefly
    void updateCamera(float dt, const Input& in, Camera& cam, const Scene& scene);
    void toggleView() { m_cockpit = !m_cockpit; m_camInit = false; }
    // Phase 6 hotfix: the next chase-camera frame starts from the car's current transform
    void resetCamera() { m_camInit = false; m_lookYaw = m_lookPitch = 0.0f; }
    bool cockpit() const { return m_cockpit; }

    glm::vec3 position() const;
    glm::vec3 forward() const;          // world nose direction
    glm::mat4 bodyMatrix() const;       // Phase 7: body frame (x left, y up from the road, z forward)
    float speedKmh() const { return m_state.speed * 3.6f; }
    int gear() const { return m_state.gear; }
    float rpm() const { return m_state.rpm; }
    const audio::EngineControl& audioControl() const { return m_audio; }   // last telemetry sent to the audio
    float throttle() const { return m_fwd < 0.0f ? -m_fwd : m_fwd; }   // pedal 0..1 (forward or reverse)
    // where the driver stands when getting out (beside the driver's door, model +X side)
    glm::vec3 exitPoint() const;
    // distance from p to the car's driver door (for the "[E] Get in" prompt)
    float doorDistance(const glm::vec3& p) const;
    bool canExit() const { return std::abs(m_state.speed) < 1.0f; }
    void park(const glm::vec3& pos, float yawDeg);
    void setLights(bool on) { m_lightsOn = on; }
    bool lightsOn() const { return m_lightsOn; }
    // benchmark / demo: throttle (-1..1) and steering (-1..1) replace the keys while on
    void setAutopilot(bool on, float fwd = 0.0f, float steer = 0.0f, float hand = 0.0f) { m_auto = on; m_autoFwd = fwd; m_autoSteer = steer; m_autoHand = hand; }
    float speed() const { return m_state.speed; }
    const VehicleState& vehicle() const { return m_state; }

private:
    struct WheelNode { SceneNode* node = nullptr; glm::mat4 rest{1.0f}, toModel{1.0f}; glm::vec3 centre{0.0f}; int wheel = 0; bool spin = true; };
    SceneNode* m_car = nullptr;
    PhysicsWorld* m_phys = nullptr;
    std::vector<WheelNode> m_wheels;
    std::vector<std::pair<MaterialPtr, float>> m_tail, m_head;   // material + its emission at full
    int m_headL = -1, m_headR = -1, m_lightGroup = -1;
    VehicleState m_state;
    float m_steer = 0.0f, m_prevForward = 1.0f;
    float m_brake = 0.0f, m_fwd = 0.0f;
    bool m_cockpit = false, m_lightsOn = false;
    audio::EngineControl m_audio;
    glm::vec3 m_camPos{0.0f};
    float m_lookYaw = 0.0f, m_lookPitch = 0.0f;
    bool m_camInit = false;
    bool m_auto = false;
    float m_autoFwd = 0.0f, m_autoSteer = 0.0f, m_autoHand = 0.0f;
};

} // namespace sv
