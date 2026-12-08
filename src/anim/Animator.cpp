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

Interactive* Animator::toggle(const std::string& key) {
    Interactive* it = find(key);
    if (!it) return nullptr;
    float target = it->target > 0.5f ? 0.0f : 1.0f;
    for (Interactive& o : m_items)
        if (&o == it || (!it->pair.empty() && o.pair == it->pair)) {
            o.target = target;
            if (o.onSwitch) o.onSwitch(o, target > 0.5f);
        }
    return it;
}

void Animator::set(const std::string& key, bool open, bool instant) {
    if (Interactive* it = find(key)) {
        float target = open ? 1.0f : 0.0f;
        bool changed = it->target != target;
        it->target = target;
        if (instant) it->t = it->target;
        if (changed && it->onSwitch) it->onSwitch(*it, open);
    }
}

bool Animator::update(float dt, Scene& scene) {
    bool anyMoving = false;
    for (Interactive& it : m_items) {
        bool wasMoving = it.moving();
        it.prevT = it.t;
        if (wasMoving) {
            float step = dt / it.duration;
            it.t = it.target > it.t ? std::min(it.target, it.t + step) : std::max(it.target, it.t - step);
            anyMoving = true;
            if (!it.moving()) scene.probesDirty = true;   // geometry changed -> refresh indirect light
        }
        if (it.node && it.apply) it.apply(*it.node, easeInOut(it.t));
        if (it.colliderIndex >= 0 && it.colliderIndex < static_cast<int>(scene.colliders.size())) {
            Collider& c = scene.colliders[it.colliderIndex];
            if (it.colliderFollowsNode && it.node) {
                if (wasMoving || !it.colliderPlaced) {   // world AABB of the leaf where it is now
                    it.node->updateWorld(it.node->parent() ? it.node->parent()->world() : glm::mat4(1.0f));
                    AABB b = it.node->worldBounds();
                    c.box = AABB{b.min + glm::vec3(0.01f, 0.0f, 0.01f), b.max - glm::vec3(0.01f, 0.0f, 0.01f)};
                    it.colliderPlaced = true;
                }
                c.enabled = true;
            } else {
                c.enabled = it.t < it.colliderOpenThreshold;
            }
        }
    }
    return anyMoving;
}

bool Animator::obstructed(int index) {
    if (index < 0 || index >= static_cast<int>(m_items.size())) return false;
    Interactive& it = m_items[index];
    bool closing = it.t < it.prevT;
    it.t = it.prevT;
    it.target = closing ? 1.0f : it.t;
    it.colliderPlaced = false;
    if (it.node && it.apply) it.apply(*it.node, easeInOut(it.t));
    return closing;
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

int Animator::pick(const glm::vec3& origin, const glm::vec3& dir, float maxDist, const std::vector<Collider>* occluders) const {
    int best = -1;
    float bestT = maxDist;
    for (size_t i = 0; i < m_items.size(); ++i) {
        float t;
        if (m_items[i].pickable && rayBox(origin, dir, m_items[i].pickBox, t) && t < bestT) { bestT = t; best = static_cast<int>(i); }
    }
    // Phase 5: nothing is used through a wall - a solid collider hit clearly before the
    // object (15 cm tolerance: switch plates sit on their wall) hides it.
    if (best >= 0 && occluders) {
        for (size_t c = 0; c < occluders->size(); ++c) {
            const Collider& col = (*occluders)[c];
            if (!col.enabled || static_cast<int>(c) == m_items[best].colliderIndex) continue;
            float t;
            if (rayBox(origin, dir, col.box, t) && t > 0.0f && t < bestT - 0.15f) return -1;
        }
    }
    return best;
}

} // namespace sv
