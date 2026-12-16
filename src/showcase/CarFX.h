#pragma once
// Phase 8.4: the car's effects. CPU particles and skid marks driven by the Jolt telemetry,
// handed to the renderer as FxSprites (render/Effects.h) every frame:
//   tyre smoke   wheels slipping on the road (light grey), dust off the road (brown)
//   skid marks   rubber strips laid where a tyre slides on the road; fade after ~25 s
//   sparks       body impacts (a burst away from the obstacle) and scraping along a rail
//   flames       nitro (blue, from the four tailpipes) and backfire pops on a lift-off
// Particles live in world space; a fixed pool, oldest replaced first.
#include "physics/PhysicsWorld.h"
#include "render/Effects.h"

#include <glm/glm.hpp>
#include <random>
#include <vector>

namespace sv {

class CarFX {
public:
    struct Frame {
        float dt = 0.0f;
        bool driving = false;
        bool nitro = false;           // the boost acted this frame
        bool backfire = false;        // a lift-off pop (flames out of the pipes)
        bool quiet = false;           // no marks or smoke (a script drives)
        float wet = 0.0f;             // Phase 9.1: water on the road 0..1 (spray off the tyres)
        glm::mat4 body{1.0f};         // body frame (x left, y up, z forward) -> world
    };
    void update(const Frame& f, const VehicleState& s, const std::vector<VehicleImpact>& impacts);
    void append(std::vector<FxSprite>& out) const;
    void clear();
    // camera shake from impacts (0..1, decays)
    float shake() const { return m_shake; }

private:
    struct Particle {
        glm::vec3 pos{0.0f}, vel{0.0f};
        float age = 0.0f, life = 1.0f, size0 = 0.1f, size1 = 0.1f, rot = 0.0f, spin = 0.0f, alpha = 1.0f, seed = 0.0f;
        glm::vec3 color{1.0f};
        float drag = 0.0f, gravity = 0.0f;
        FxKind kind = FxKind::Smoke;
        bool streak = false;
    };
    struct Skid { glm::vec3 a{0.0f}, b{0.0f}, side{0.0f}; float age = 0.0f, alpha = 0.0f, seed = 0.0f; };
    std::vector<Particle> m_parts;
    size_t m_next = 0;
    std::vector<Skid> m_skids;
    struct Cone { glm::vec3 base{0.0f}, axis{0.0f}; float width = 0.05f, seed = 0.0f; };
    std::vector<Cone> m_nitroCones;
    size_t m_nextSkid = 0;
    glm::vec3 m_lastMark[4]{};
    bool m_marking[4]{};
    float m_smokeAcc[4]{}, m_sprayAcc[4]{}, m_flameAcc = 0.0f, m_shake = 0.0f;
    std::mt19937 m_rng{1234u};
    float rnd() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(m_rng); }
    glm::vec3 rndDir();
    Particle& spawn();
};

} // namespace sv
