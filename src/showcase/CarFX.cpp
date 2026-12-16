#include "showcase/CarFX.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace sv {

namespace {
constexpr size_t kMaxParticles = 1600;
constexpr size_t kMaxSkids = 2400;
constexpr float kSkidLife = 25.0f, kSkidFade = 10.0f;
// the four tailpipes (body frame: x left, y up, z forward), quad trapezoid tips under the diffuser
const glm::vec3 kPipes[4] = {{0.56f, 0.33f, -2.50f}, {0.74f, 0.33f, -2.50f}, {-0.56f, 0.33f, -2.50f}, {-0.74f, 0.33f, -2.50f}};
}

glm::vec3 CarFX::rndDir() {
    float z = rnd() * 2.0f - 1.0f, a = rnd() * glm::two_pi<float>(), r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return {r * std::cos(a), z, r * std::sin(a)};
}

CarFX::Particle& CarFX::spawn() {
    if (m_parts.size() < kMaxParticles) { m_parts.emplace_back(); return m_parts.back(); }
    // full: replace the oldest-in-life particle in a small window (round robin)
    Particle& p = m_parts[m_next];
    m_next = (m_next + 1) % m_parts.size();
    p = Particle{};
    return p;
}

void CarFX::clear() {
    m_parts.clear();
    m_skids.clear();
    m_next = m_nextSkid = 0;
    for (bool& b : m_marking) b = false;
    m_shake = 0.0f;
}

void CarFX::update(const Frame& f, const VehicleState& s, const std::vector<VehicleImpact>& impacts) {
    const float dt = f.dt;
    if (dt <= 0.0f) return;
    const glm::vec3 up = glm::normalize(glm::vec3(f.body[1])), fwd = glm::normalize(glm::vec3(f.body[2]));

    // ---- tyres: smoke / dust and skid marks --------------------------------------------
    for (int i = 0; i < 4; ++i) {
        bool contact = f.driving && s.contact[i] && !f.quiet;
        float longSlip = std::min(std::abs(s.slip[i]), 1.5f), lat = std::abs(s.lateralSlip[i]);
        // how hard the tyre slides: wheelspin, a locked wheel or a slip angle well past the grip
        // peak (a launch with traction control or a hard stop with ABS does not smoke)
        float slide = std::max({(longSlip - 0.4f) / 0.5f, (lat - 0.2f) / 0.35f, 0.0f});
        slide = std::min(slide, 1.0f);
        const float groundSpeed = glm::length(s.velocity - up * glm::dot(s.velocity, up));
        const bool burnout = longSlip > 0.5f && groundSpeed < 4.0f;   // spinning on the spot
        if (!contact || (groundSpeed < 2.0f && !burnout)) slide = 0.0f;
        glm::vec3 cp = s.contactPoint[i];
        // Phase 9: the solver reports whichever edge of the wide tyre touches first, so the point jumps
        // from side to side and the marks zigzagged. Along the path it is taken as it is, across it eased.
        if (m_marking[i] && groundSpeed > 2.0f) {
            const glm::vec3 across = glm::normalize(glm::cross(up, s.velocity));
            cp -= across * (0.8f * glm::dot(cp - m_lastMark[i], across));
        }
        // skid marks: on the road surfaces only (the terrain has no rubber to show)
        bool mark = std::max({(longSlip - 0.25f) / 0.5f, (lat - 0.15f) / 0.35f, 0.0f}) > 0.12f && contact && s.paved[i] && groundSpeed > 2.0f;
        if (mark) {
            if (!m_marking[i]) { m_lastMark[i] = cp; m_marking[i] = true; }
            glm::vec3 d = cp - m_lastMark[i];
            float len = glm::length(d);
            if (len > 0.35f) {
                if (len < 3.0f) {   // a teleport or a jump is not a mark
                    Skid k;
                    k.a = m_lastMark[i];
                    k.b = cp;
                    glm::vec3 side = glm::cross(up, d / len);
                    k.side = side * 0.125f;
                    k.alpha = 0.35f + 0.35f * slide;
                    k.seed = rnd();
                    if (m_skids.size() < kMaxSkids) m_skids.push_back(k);
                    else { m_skids[m_nextSkid] = k; m_nextSkid = (m_nextSkid + 1) % kMaxSkids; }
                }
                m_lastMark[i] = cp;
            }
        } else m_marking[i] = false;
        // smoke: light grey on the road, brown dust off it (also from just driving fast on dirt)
        float dust = (contact && !s.paved[i]) ? std::clamp((groundSpeed - 6.0f) / 20.0f, 0.0f, 0.6f) : 0.0f;
        float amount = std::max(slide, dust);
        if (amount <= 0.02f) { m_smokeAcc[i] = 0.0f; continue; }
        m_smokeAcc[i] += dt * (burnout ? 22.0f : 16.0f) * amount;
        while (m_smokeAcc[i] >= 1.0f) {
            m_smokeAcc[i] -= 1.0f;
            Particle& p = spawn();
            p.kind = FxKind::Smoke;
            p.pos = cp + up * (0.18f + 0.1f * rnd()) + rndDir() * 0.12f;
            p.vel = s.velocity * (0.15f + 0.15f * rnd()) + up * (0.5f + 0.6f * rnd()) + rndDir() * 0.7f;
            p.life = 1.6f + 1.8f * rnd() * (s.paved[i] ? 1.0f : 0.6f);
            p.size0 = 0.25f + 0.12f * rnd();
            p.size1 = 1.1f + 0.8f * rnd();
            p.rot = rnd() * 6.28f;
            p.spin = (rnd() - 0.5f) * 1.2f;
            p.alpha = (s.paved[i] ? 0.24f : 0.2f) * (0.4f + 0.6f * amount);
            p.color = s.paved[i] ? glm::vec3(0.86f + 0.06f * rnd()) : glm::vec3(0.50f, 0.42f, 0.32f) * (0.9f + 0.2f * rnd());
            p.drag = 1.6f;
            p.gravity = -0.25f;   // warm smoke rises a little
            p.seed = rnd();
        }
    }

    // ---- Phase 9.1: spray. On a wet road the tread throws a fine mist up behind each tyre, more
    // with speed; small, thin puffs that hang for half a second in the car's wake
    for (int i = 0; i < 4; ++i) {
        const float speed = glm::length(s.velocity);
        const float amount = f.driving && s.contact[i] && s.paved[i] ? std::clamp((f.wet - 0.15f) / 0.6f, 0.0f, 1.0f) * std::clamp((speed - 3.0f) / 16.0f, 0.0f, 1.0f) : 0.0f;
        if (amount <= 0.01f) { m_sprayAcc[i] = 0.0f; continue; }
        m_sprayAcc[i] += dt * 46.0f * (0.35f + 0.65f * amount);
        while (m_sprayAcc[i] >= 1.0f) {
            m_sprayAcc[i] -= 1.0f;
            Particle& p = spawn();
            p.kind = FxKind::Smoke;
            p.pos = s.contactPoint[i] - fwd * (0.16f + 0.14f * rnd()) + up * (0.05f + 0.10f * rnd()) + rndDir() * 0.09f;
            p.vel = s.velocity * (0.45f + 0.25f * rnd()) + up * (0.5f + 1.1f * rnd()) * (0.5f + amount) + rndDir() * 0.35f;
            p.life = 0.40f + 0.45f * rnd();
            p.size0 = 0.06f + 0.05f * rnd();
            p.size1 = 0.28f + 0.35f * rnd() * (0.5f + amount);
            p.rot = rnd() * 6.28f;
            p.spin = (rnd() - 0.5f) * 2.0f;
            p.alpha = 0.055f + 0.11f * amount;
            p.color = glm::vec3(0.92f, 0.96f, 1.0f);
            p.drag = 2.4f;
            p.gravity = 3.2f;   // droplets, not smoke: they fall back
            p.seed = rnd();
        }
    }

    // ---- impacts: sparks and camera shake ----------------------------------------------
    int scrapeSparks = 0;
    for (const VehicleImpact& e : impacts) {
        if (!e.scrape) {
            m_shake = std::max(m_shake, std::min(1.0f, e.speed / 14.0f));
            int n = std::min(110, static_cast<int>(e.speed * 7.0f));
            if (e.speed < 3.5f) n = 0;   // a soft touch: no sparks
            for (int k = 0; k < n; ++k) {
                Particle& p = spawn();
                p.kind = FxKind::Glow;
                p.streak = true;
                glm::vec3 d = rndDir();
                if (glm::dot(d, e.normal) > 0.0f) d -= 2.0f * glm::dot(d, e.normal) * e.normal;   // away from the obstacle
                p.pos = e.point;
                p.vel = s.velocity * 0.6f + d * (2.0f + e.speed * 0.45f * rnd()) + up * 1.5f;
                p.life = 0.35f + 0.55f * rnd();
                p.size0 = p.size1 = 0.022f + 0.016f * rnd();
                p.alpha = 1.0f;
                p.color = glm::mix(glm::vec3(1.0f, 0.55f, 0.18f), glm::vec3(1.0f, 0.85f, 0.55f), rnd()) * 60.0f;
                p.gravity = 9.81f;
                p.drag = 0.4f;
                p.seed = -1.0f;
            }
        } else if (scrapeSparks < 16) {
            m_shake = std::max(m_shake, 0.12f);
            for (int k = 0; k < 4 && scrapeSparks < 16; ++k, ++scrapeSparks) {
                Particle& p = spawn();
                p.kind = FxKind::Glow;
                p.streak = true;
                glm::vec3 d = rndDir();
                if (glm::dot(d, e.normal) > 0.0f) d -= 2.0f * glm::dot(d, e.normal) * e.normal;
                p.pos = e.point;
                p.vel = s.velocity * 0.75f + d * (1.5f + 3.0f * rnd()) + up * 1.0f;
                p.life = 0.25f + 0.4f * rnd();
                p.size0 = p.size1 = 0.018f + 0.012f * rnd();
                p.alpha = 1.0f;
                p.color = glm::vec3(1.0f, 0.62f, 0.25f) * 55.0f;
                p.gravity = 9.81f;
                p.drag = 0.4f;
                p.seed = -1.0f;
            }
        }
    }
    m_shake *= std::exp(-dt * 4.5f);

    // ---- exhaust flames: nitro (blue) and backfire pops (orange) -------------------------
    // nitro: a flickering blue cone out of each pipe, re-drawn every frame (it rides with the
    // car), plus short-lived licks that trail behind; backfire: a burst of orange puffs
    m_nitroCones.clear();
    if (f.nitro) {
        for (const glm::vec3& pipe : kPipes) {
            float len = 0.28f + 0.16f * rnd();
            Cone c;
            c.base = glm::vec3(f.body * glm::vec4(pipe, 1.0f));
            c.axis = -fwd * (0.5f * len);   // half axis: the cone runs from the pipe to base + 2 * axis
            c.width = 0.055f + 0.012f * rnd();
            c.seed = rnd();
            m_nitroCones.push_back(c);
        }
        m_flameAcc += dt * 40.0f;
    }
    if (f.backfire) m_flameAcc += 10.0f;
    while (m_flameAcc >= 1.0f) {
        m_flameAcc -= 1.0f;
        const glm::vec3 pipe = kPipes[static_cast<int>(rnd() * 3.999f)];
        Particle& p = spawn();
        p.kind = FxKind::Glow;
        p.pos = glm::vec3(f.body * glm::vec4(pipe + glm::vec3(0.0f, 0.0f, -0.12f), 1.0f));
        p.vel = s.velocity - fwd * (4.0f + 3.0f * rnd()) + rndDir() * 0.5f;
        p.life = f.nitro ? 0.05f + 0.04f * rnd() : 0.07f + 0.07f * rnd();
        p.size0 = f.nitro ? 0.045f + 0.02f * rnd() : 0.06f + 0.04f * rnd();
        p.size1 = p.size0 * 2.0f;
        p.alpha = f.nitro ? 0.6f : 1.0f;
        p.color = f.nitro ? glm::vec3(0.3f, 0.5f, 1.0f) * 5.0f
                          : glm::mix(glm::vec3(1.0f, 0.38f, 0.08f), glm::vec3(1.0f, 0.62f, 0.25f), rnd()) * 7.0f;
        p.drag = 3.0f;
        p.seed = rnd();
    }
    if (!f.nitro && !f.backfire) m_flameAcc = 0.0f;

    // ---- integrate ---------------------------------------------------------------------
    for (Particle& p : m_parts) {
        if (p.age >= p.life) continue;
        p.age += dt;
        p.vel *= std::exp(-dt * p.drag);
        p.vel.y -= p.gravity * dt;
        p.pos += p.vel * dt;
        p.rot += p.spin * dt;
    }
    m_parts.erase(std::remove_if(m_parts.begin(), m_parts.end(), [](const Particle& p) { return p.age >= p.life; }), m_parts.end());
    if (m_next >= m_parts.size()) m_next = 0;
    for (Skid& k : m_skids) k.age += dt;
}

void CarFX::append(std::vector<FxSprite>& out) const {
    for (const Skid& k : m_skids) {
        float fade = 1.0f - std::clamp((k.age - kSkidLife) / kSkidFade, 0.0f, 1.0f);
        if (fade <= 0.0f) continue;
        FxSprite s;
        glm::vec3 half = (k.b - k.a) * 0.5f;
        half *= 1.0f + 0.06f / std::max(glm::length(half), 0.05f);   // a little overlap: no gaps between segments
        s.posSize = glm::vec4((k.a + k.b) * 0.5f + glm::vec3(0.0f, 0.012f, 0.0f), 0.0f);
        s.color = glm::vec4(0.0f, 0.0f, 0.0f, k.alpha * fade);
        s.axisU = glm::vec4(half, static_cast<float>(FxKind::Decal));
        s.axisV = glm::vec4(k.side, k.seed);
        out.push_back(s);
    }
    for (const Cone& c : m_nitroCones) {   // seed 10..11 = a cone (fx.frag)
        FxSprite s;
        s.posSize = glm::vec4(c.base + c.axis, c.width);
        s.color = glm::vec4(0.45f, 0.62f, 1.0f, 1.0f) * glm::vec4(glm::vec3(7.0f), 1.0f);
        s.axisU = glm::vec4(c.axis, static_cast<float>(FxKind::Glow));
        s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, 10.0f + c.seed);
        out.push_back(s);
        // the hot mouth of the pipe, round: what a camera straight behind the car sees
        s.posSize = glm::vec4(c.base + c.axis * 0.25f, c.width * 1.25f);
        s.color = glm::vec4(glm::vec3(0.55f, 0.7f, 1.0f) * 5.0f, 0.9f);
        s.axisU = glm::vec4(0.0f, 0.0f, 0.0f, static_cast<float>(FxKind::Glow));
        s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, c.seed);
        out.push_back(s);
    }
    for (const Particle& p : m_parts) {
        float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
        FxSprite s;
        if (p.kind == FxKind::Smoke) {
            float size = glm::mix(p.size0, p.size1, 1.0f - (1.0f - t) * (1.0f - t));
            float a = p.alpha * std::min(1.0f, t * 8.0f) * (1.0f - t) * (1.0f - t);
            s.posSize = glm::vec4(p.pos, size);
            s.color = glm::vec4(p.color, a);
            s.axisU = glm::vec4(0.0f, 0.0f, 0.0f, static_cast<float>(FxKind::Smoke));
            s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, p.rot + p.seed * 10.0f);
        } else {
            float size = glm::mix(p.size0, p.size1, t);
            float a = p.alpha * (1.0f - t * t);
            s.posSize = glm::vec4(p.pos, size);
            s.color = glm::vec4(p.color * (p.streak ? 1.0f : 1.0f - 0.5f * t), a);
            // streaks: as long as the distance covered in ~1/40 s (motion blur)
            glm::vec3 axis = p.streak ? p.vel * 0.035f : glm::vec3(0.0f);
            if (p.streak && glm::dot(axis, axis) < 1e-6f) axis = glm::vec3(0.0f, 0.001f, 0.0f);
            s.axisU = glm::vec4(axis, static_cast<float>(FxKind::Glow));
            s.axisV = glm::vec4(0.0f, 0.0f, 0.0f, p.streak ? -1.0f : p.seed);
        }
        out.push_back(s);
    }
}

} // namespace sv
