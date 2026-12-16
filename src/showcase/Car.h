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
#include "showcase/CarCockpit.h"
#include "showcase/CarFX.h"

#include <cmath>
#include <glm/glm.hpp>

namespace sv {

// Phase 8: interior lights (I while driving cycles them)
enum class CabinLights { Off, Ambient, Full };   // Full = ambient + map / dome lamps

class CarController {
public:
    // car = the placed car node (model faces +Z); lightGroup = head / tail lamp circuit.
    bool bind(Scene& scene, SceneNode* car, PhysicsWorld& physics, int lightGroup, TextureCache* textures = nullptr);
    bool bound() const { return m_car != nullptr; }

    // driving: player input goes to the car, otherwise it is parked (hand brake).
    // Per frame: control() before the physics step (driver input -> Jolt), pose() after it
    // (interpolated body and wheel pose -> model nodes, lamps, engine sound).
    void control(float dt, const Input& in, bool driving);
    void pose(Scene& scene, bool driving, float dt = 1.0f / 60.0f);
    void update(float dt, const Input& in, bool driving, Scene& scene) { control(dt, in, driving); pose(scene, driving, dt); }
    // chase (default) or driver's-seat camera; mouse drag looks around (in the driver's seat:
    // turns the head, which re-centres shortly after the mouse is let go)
    void updateCamera(float dt, const Input& in, Camera& cam, const Scene& scene);
    // Phase 8: chase <-> driver's seat. The camera glides between the two (0.65 s, in the
    // car's frame so the move is smooth at any speed) instead of cutting.
    void toggleView();
    // Phase 6 hotfix: the next chase-camera frame starts from the car's current transform
    void resetCamera();
    bool cockpit() const { return m_cockpit; }
    float viewBlend() const { return m_blend; }
    // Phase 8: bonnet camera (V): low on the bonnet, the road in full view
    bool hood() const { return m_hood; }
    void toggleHood();
    // how much of the view is the driver's seat (0..1, follows the glide): HUD, exposure
    float seatWeight() const { return m_blend >= 1.0f ? (m_cockpit ? 1.0f : 0.0f) : glm::mix(m_fromSeat ? 1.0f : 0.0f, m_cockpit ? 1.0f : 0.0f, m_blend); }                 // 0 just toggled .. 1 settled
    const CarCockpit& cabin() const { return m_cabin; }
    glm::vec3 headOffset() const { return m_headOff; }         // inertial head offset (body frame, m)
    glm::vec2 headLook() const { return {m_headYaw, m_headPitch}; }   // smoothed head yaw / pitch (deg)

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
    void park(const glm::vec3& pos, float yawDeg, float speed = 0.0f);
    // Phase 10.2: after a crash - at rest on its wheels with nothing left of the crash, the brakes
    // held until the driver touches the pedals
    void recover(const glm::vec3& pos, const glm::quat& rotation);
    void setLights(bool on) { m_lightsOn = on; }
    bool lightsOn() const { return m_lightsOn; }
    CabinLights cabinLights() const { return m_cabinMode; }
    // off > ambient > full > off; returns a label for the toast
    const char* cycleCabinLights();
    // Phase 8: seat height (driver's eye lift above the design position, m): PageUp / PageDown
    // or the mouse wheel in the seat view; returns the new step for the toast
    static constexpr float kSeatMin = -0.03f, kSeatMax = 0.15f, kSeatStep = 0.03f, kSeatDefault = 0.09f;
    int adjustSeat(int dir);
    int seatStep() const { return static_cast<int>(std::lround((m_seatLift - kSeatMin) / kSeatStep)) + 1; }
    static int seatSteps() { return static_cast<int>(std::lround((kSeatMax - kSeatMin) / kSeatStep)) + 1; }
    float seatLift() const { return m_seatLiftNow; }
    // benchmark / demo: throttle (-1..1) and steering (-1..1) replace the keys while on
    void setAutopilot(bool on, float fwd = 0.0f, float steer = 0.0f, float hand = 0.0f) { m_auto = on; m_autoFwd = fwd; m_autoSteer = steer; m_autoHand = hand; m_autoBrake = 0.0f; }
    void setAutopilotBrake(float brake) { m_autoBrake = brake; }   // Phase 9.1: a light pedal, 0..1 (after setAutopilot)
    float speed() const { return m_state.speed; }
    float bodyPitch() const { return m_pitch; }   // the visual squat / dive (rad, + = nose down)
    const VehicleState& vehicle() const { return m_state; }
    // Phase 8.4: nitro (Shift while driving): a tank that empties in ~4 s and refills in ~12 s
    float nitroTank() const { return m_nitro; }
    bool nitroOn() const { return m_nitroOn; }
    bool nitroLocked() const { return m_nitroLock; }   // emptied: refilling to 25 % before it works again
    void setAutopilotNitro(bool on) { m_autoNitro = on; }
    float brake() const { return m_brake; }
    void setQuietTyres(bool on) { m_quietTyres = on; }   // Phase 9.1: no skid marks or tyre smoke
    void setWetRoad(float wet) { m_wetRoad = wet; }   // Phase 9.1: the tyres throw up spray
    float driftDeg() const { return glm::degrees(m_state.bodySlip) * (m_state.drift > 0.2f ? 1.0f : 0.0f); }
    // tyre smoke, skid marks, sparks and exhaust flames of this frame
    void appendEffects(std::vector<FxSprite>& out) const { m_fx.append(out); }
    void clearEffects() { m_fx.clear(); }

private:
    struct WheelNode { SceneNode* node = nullptr; glm::mat4 rest{1.0f}, toModel{1.0f}; glm::vec3 centre{0.0f}; int wheel = 0; bool spin = true; };
    SceneNode* m_car = nullptr;
    PhysicsWorld* m_phys = nullptr;
    std::vector<WheelNode> m_wheels;
    std::vector<std::pair<MaterialPtr, float>> m_tail, m_head;   // material + its emission at full
    int m_headL = -1, m_headR = -1, m_lightGroup = -1;
    // Phase 8: interior lights - ambient LED glow and map / dome lamps, each its own group
    CabinLights m_cabinMode = CabinLights::Ambient;
    float m_seatLift = kSeatDefault, m_seatLiftNow = kSeatDefault;   // target / eased
    int m_ambGroup = -1, m_domeGroup = -1;
    std::vector<std::pair<int, glm::vec3>> m_cabinLights;   // scene light index + model-space position
    VehicleState m_state;
    float m_steer = 0.0f, m_prevForward = 1.0f;
    float m_brake = 0.0f, m_fwd = 0.0f;
    bool m_holdBrake = false;   // set down by recover(): no rolling away on a slope
    bool m_cockpit = false, m_lightsOn = false, m_hand = false;
    bool m_hood = false, m_fromSeat = false, m_fromHood = false;
    void setView(bool seat, bool hood);
    float m_maxSteerDeg = 32.0f;
    audio::EngineControl m_audio;
    glm::vec3 m_camPos{0.0f}, m_camWant{0.0f};   // chase camera and its target in the last frame
    float m_lookYaw = 0.0f, m_lookPitch = 0.0f;
    bool m_camInit = false;
    // Phase 8: the cabin and the driver's head
    CarCockpit m_cabin;
    float m_headYaw = 0.0f, m_headPitch = 0.0f, m_lookIdle = 0.0f;
    glm::vec3 m_prevVel{0.0f}, m_accel{0.0f}, m_headOff{0.0f}, m_headVel{0.0f};
    bool m_dynInit = false;
    float m_vibT = 0.0f;
    // view blend (chase <-> cockpit): the start pose in the car's frame
    float m_blend = 1.0f, m_fromFov = 60.0f;
    glm::vec3 m_fromPos{0.0f};
    glm::quat m_fromRot{1, 0, 0, 0};
    glm::vec3 m_outPos{0.0f};
    glm::quat m_outRot{1, 0, 0, 0};
    float m_outFov = 60.0f;
    bool m_outValid = false;
    bool m_auto = false;
    float m_autoFwd = 0.0f, m_autoSteer = 0.0f, m_autoHand = 0.0f, m_autoBrake = 0.0f;
    // Phase 8.4: nitro, effects and the body's visual lean
    CarFX m_fx;
    float m_nitro = 1.0f, m_nitroCool = 0.0f;
    bool m_nitroOn = false, m_nitroLock = false, m_autoNitro = false;
    float m_roll = 0.0f, m_pitch = 0.0f, m_rollVel = 0.0f, m_pitchVel = 0.0f;
    glm::vec3 m_visPrevVel{0.0f}, m_visAccel{0.0f};
    bool m_visInit = false;
    float m_prevThrottle = 0.0f, m_popCool = 0.0f, m_impactCool = 0.0f, m_scrapeCool = 0.0f;
    int m_prevGear = 0;
    float m_wetRoad = 0.0f;
    bool m_quietTyres = false;
    float m_camSwing = 0.0f, m_fovKick = 0.0f, m_shakeT = 0.0f;
};

} // namespace sv
