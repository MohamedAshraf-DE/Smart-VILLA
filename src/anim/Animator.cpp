#include "anim/Animator.h"

#include <algorithm>
#include <cmath>

namespace sv {

float Animator::easeInOut(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);   // smoothstep: zero velocity at both ends
}

Interactive& Animator::add(Interactive it) {
    m_items.push_back(std::move(it));
    Interactive& r = m_items.back();
    if (r.node && r.apply) r.apply(*r.node, easeInOut(r.t));
    return r;
}

Interactive* Animator::find(const std::string& key) {
    for (auto& it : m_items)
        if (it.key == key) return &it;
    return nullptr;
}

void Animator::toggle(const std::string& key) {
    if (Interactive* it = find(key)) it->target = it->target > 0.5f ? 0.0f : 1.0f;
}

void Animator::set(const std::string& key, bool open, bool instant) {
    if (Interactive* it = find(key)) {
        it->target = open ? 1.0f : 0.0f;
        if (instant) it->t = it->target;
    }
}

bool Animator::update(float dt, Scene& scene) {
    bool anyMoving = false;
    for (Interactive& it : m_items) {
        bool wasMoving = it.moving();
        if (wasMoving) {
            float step = dt / it.duration;
            it.t = it.target > it.t ? std::min(it.target, it.t + step) : std::max(it.target, it.t - step);
            anyMoving = true;
            if (!it.moving()) scene.probesDirty = true;   // geometry changed -> refresh indirect light
        }
        if (it.node && it.apply) it.apply(*it.node, easeInOut(it.t));
        if (it.colliderIndex >= 0 && it.colliderIndex < static_cast<int>(scene.colliders.size()))
            scene.colliders[it.colliderIndex].enabled = it.t < it.colliderOpenThreshold;
    }
    return anyMoving;
}

// Ray / AABB intersection with the slab method.
static bool rayBox(const glm::vec3& o, const glm::vec3& d, const AABB& b, float& tHit) {
    float t0 = 0.0f, t1 = 1e30f;
    for (int a = 0; a < 3; ++a) {
        float inv = 1.0f / (std::abs(d[a]) > 1e-8f ? d[a] : 1e-8f);
        float tn = (b.min[a] - o[a]) * inv, tf = (b.max[a] - o[a]) * inv;
        if (tn > tf) std::swap(tn, tf);
        t0 = std::max(t0, tn);
        t1 = std::min(t1, tf);
        if (t0 > t1) return false;
    }
    tHit = t0;
    return true;
}

int Animator::pick(const glm::vec3& origin, const glm::vec3& dir, float maxDist) const {
    int best = -1;
    float bestT = maxDist;
    for (size_t i = 0; i < m_items.size(); ++i) {
        float t;
        if (rayBox(origin, dir, m_items[i].pickBox, t) && t < bestT) { bestT = t; best = static_cast<int>(i); }
    }
    return best;
}

} // namespace sv
