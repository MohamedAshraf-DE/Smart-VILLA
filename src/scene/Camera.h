#pragma once
// Camera with two navigation modes:
//   * FirstPerson - walk with WASD at eye height above the floor below (floors, stair treads,
//                   terraces, terrain), mouse look, collides with walls/furniture
//                   (N toggles free-fly "noclip" for inspection)
//   * Orbit       - architectural inspection around a target point (drag to orbit, wheel to zoom)
// plus smooth transitions to bookmarks and a Catmull-Rom cinematic fly-through.
//
// All motion is multiplied by the frame delta time, so speed is independent of FPS.
#include "core/Input.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <functional>
#include <vector>

namespace sv {

class Camera {
public:
    // Follow: the pose is set from outside every frame (driving cameras).
    enum class Mode { FirstPerson, Orbit, Cinematic, Follow };

    void update(const Input& in, float dt, const Scene& scene);

    glm::mat4 view() const;
    glm::mat4 projection(float aspect) const;
    glm::vec3 position() const { return m_position; }
    glm::vec3 forward() const;
    float     fovDeg() const { return m_fov; }
    Mode      mode() const { return m_mode; }
    const char* modeName() const;

    void setMode(Mode m);
    // rollDeg (Phase 8): the driving camera leans with the car and the driver's head; every
    // other pose is level (roll 0)
    void setPose(const glm::vec3& pos, float yawDeg, float pitchDeg, float rollDeg = 0.0f);
    void flyTo(const CameraBookmark& b, float seconds = 1.6f);   // eased transition
    void startCinematic(const std::vector<CameraBookmark>& path, float secondsPerSegment, bool loop);
    bool cinematicActive() const { return m_mode == Mode::Cinematic; }

    bool  noclip = false;
    float eyeHeight = 1.62f;
    float radius = 0.22f;
    float nearPlane = 0.05f, farPlane = 9000.0f;   // Phase 5: the sea runs to the horizon
    void setFov(float deg) { m_fov = deg; }
    float yawDeg() const { return m_yaw; }
    float pitchDeg() const { return m_pitch; }
    float rollDeg() const { return m_roll; }

    // Phase 5: physics walker (Jolt CharacterVirtual). When set, first-person movement asks
    // it to move the capsule with the desired horizontal velocity and returns the feet
    // position; 'placeWalker' re-seats the capsule after a teleport (bookmark, tour end).
    std::function<glm::vec3(const glm::vec3& velocity, float dt)> walker;
    std::function<void(const glm::vec3& feet)> placeWalker;

private:
    void updateFirstPerson(const Input& in, float dt, const Scene& scene);
    void updateOrbit(const Input& in, float dt);
    void updateTransition(float dt);
    void updateCinematic(float dt);
    bool collides(const glm::vec3& p, float feetY, const std::vector<Collider>& colliders, const glm::vec3* from = nullptr) const;

    Mode  m_mode = Mode::FirstPerson;
    glm::vec3 m_position{0.0f, 1.62f, 0.0f};
    float m_yaw = 0.0f, m_pitch = 0.0f;     // degrees; yaw 0 looks down -Z
    float m_roll = 0.0f;                    // degrees about the view direction (driving camera only)
    float m_fov = 60.0f;
    float m_groundY = 0.0f;                 // floor under the feet (stairs: the current tread)
    bool  m_groundValid = false;

    // orbit
    glm::vec3 m_target{0.0f, 1.0f, 0.0f};
    float m_distance = 6.0f;

    // transition
    bool  m_transition = false;
    float m_tTime = 0.0f, m_tDuration = 1.0f;
    glm::vec3 m_fromPos{0.0f}, m_toPos{0.0f};
    float m_fromYaw = 0, m_toYaw = 0, m_fromPitch = 0, m_toPitch = 0, m_fromFov = 60, m_toFov = 60;

    // cinematic
    std::vector<CameraBookmark> m_path;
    float m_pathTime = 0.0f, m_segmentSeconds = 6.0f;
    bool  m_loop = true;
    Mode  m_modeBeforeCinematic = Mode::FirstPerson;
};

} // namespace sv
