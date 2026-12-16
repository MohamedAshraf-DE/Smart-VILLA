#pragma once
// Phase 5: rigid-body physics with Jolt Physics (MIT, Jorrit Rouwe; vcpkg "joltphysics").
//
// The renderer and the procedural villa stay as they were; Jolt receives a collision copy
// of the world and simulates the three things that need real physics:
//
//   static world   every wall / furniture collider and walkable surface of the villa
//                  becomes a static box; the terrain becomes two height fields (0.5 m
//                  samples around the property, 4 m for the coastal landscape, with a
//                  no-collision hole where the fine one is)
//   kinematic      doors, sliders, gates and the garage door are kinematic boxes that
//                  follow their animated scene nodes (MoveKinematic: they push, they block
//                  exactly where the leaf is - an oriented box, not an AABB)
//   the walker     CharacterVirtual (capsule): slides along walls, walks up stair treads
//                  (stair-step-up 0.25 m), sticks to slopes, falls under gravity
//   the car        VehicleConstraint + WheeledVehicleController: four ray/cylinder-cast
//                  wheels with spring-damper suspension, engine torque curve, automatic
//                  gearbox, front/rear differentials (AWD 40:60), tyre friction, brakes
//
// The header is Jolt-free (pimpl), so only PhysicsWorld.cpp includes Jolt.
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace sv {

class Animator;

struct VehicleParams {
    float mass = 2045.0f;                 // Mercedes-AMG GT 63 4MATIC+ (kg)
    glm::vec3 halfExtents{0.93f, 0.38f, 2.42f};   // body collision box (model space)
    glm::vec3 boxCenter{0.0f, 0.78f, 0.0f};
    glm::vec3 cabinHalf{0.70f, 0.14f, 1.10f};      // glasshouse: waistline to roof (1.14-1.42 m)
    glm::vec3 cabinCenter{0.0f, 1.28f, -0.30f};
    float comHeight = 0.52f;              // centre of mass above the ground
    float wheelRadius = 0.37f, wheelWidth = 0.28f;
    glm::vec3 wheelPos[4];                // wheel centres at rest (model space): FL FR RL RR
    float maxTorque = 900.0f, maxRPM = 7000.0f, minRPM = 900.0f;
    float maxSteerDeg = 32.0f;
};

struct VehicleState {
    glm::vec3 position{0.0f};
    glm::quat rotation{1, 0, 0, 0};
    glm::mat4 wheelLocal[4];              // wheel frame (axle = +X) in body space: steer + spin + suspension
    float speed = 0.0f;                   // m/s along the forward axis (negative = reversing)
    float rpm = 0.0f;
    int gear = 0;
    float steer = 0.0f;                   // radians, front wheels
    // Phase 6 hotfix: wheel contact (tyre noise, kerb test) and body velocity
    bool contact[4]{};
    float suspension[4]{};                // suspension length (m), 0.04 .. 0.34
    glm::vec3 contactPoint[4]{};
    glm::vec3 velocity{0.0f};             // body linear velocity (world)
    float slip[4]{};                      // longitudinal slip ratio per wheel
    float lateralSlip[4]{};               // slip angle per wheel (rad)
    bool paved[4]{};                      // contact on the paving / floors (static boxes), not the terrain
    // Phase 8.4: driving dynamics
    float bodySlip = 0.0f;                // angle between the nose and the direction of travel (rad, + = sliding to the left)
    float yawRate = 0.0f;                 // rad/s about the body's up axis (+ = turning left)
    float drift = 0.0f;                   // 0..1: how far the car is in a (sustained) slide
    bool nitro = false;                   // the nitrous boost acted in the last step
};

// Phase 8.4: the car body hitting something (barrier, tree, wall, the ground on a landing)
struct VehicleImpact {
    glm::vec3 point{0.0f}, normal{0.0f};  // world contact point; normal from the car into the obstacle
    float speed = 0.0f;                   // closing speed (impact) or sliding speed (scrape), m/s
    bool scrape = false;                  // a persisting contact sliding along (metal grinding)
};

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();
    bool init();
    void shutdown();
    bool ready() const;

    // Static collision: the scene's colliders (minus the ones animated objects own) and
    // walk surfaces, plus the terrain height function sampled into height fields.
    void buildStatic(const Scene& scene, const Animator& animator, const std::function<float(float, float)>& terrain);
    // Kinematic boxes for animated objects that carry a collision box (doors, gates).
    void buildKinematic(Animator& animator);
    // Moves the kinematic boxes to their animated poses. Returns the items that could not
    // move because their new pose would hit the car (the caller stops or reverses them).
    std::vector<int> syncKinematic(Animator& animator, float dt);
    void step(float dt);

    // ---- walker (first-person camera) ---------------------------------------------
    void placeCharacter(const glm::vec3& feet);
    // Moves with the desired horizontal velocity (m/s); returns the new feet position.
    glm::vec3 moveCharacter(const glm::vec3& horizontalVelocity, float dt);
    void setCharacterEnabled(bool on);

    // ---- car -----------------------------------------------------------------------
    bool createVehicle(const VehicleParams& p, const glm::vec3& pos, float yawDeg);
    void setVehicleInput(float forward, float right, float brake, float handBrake);
    // Phase 8.4: nitrous oxide boost while on (more engine torque and a push along the nose,
    // only with the tyres on the ground)
    void setVehicleNitro(bool on);
    // contacts of the car body since the last call (impacts and scrapes), oldest first
    std::vector<VehicleImpact> takeVehicleImpacts();
    VehicleState vehicleState() const;            // interpolated between the last two fixed steps
    void setInterpolation(bool on);
    void resetVehicle(const glm::vec3& pos, float yawDeg, float speed = 0.0f);   // speed: already rolling (m/s)
    void resetVehicle(const glm::vec3& pos, const glm::quat& rotation, float speed = 0.0f);
    bool vehicleUpsideDown() const;
    // Phase 6 hotfix: sweeps a sphere from 'from' to 'to' against the world (walls, doors,
    // gates, terrain; not the car) and returns the free fraction of the path, 0..1.
    float sweepSphere(const glm::vec3& from, const glm::vec3& to, float radius) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace sv
