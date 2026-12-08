#include "scene/Scene.h"

#include <algorithm>

namespace sv {

int Scene::addGroup(const std::string& name, bool on) {
    groups.push_back({name, on, on ? 1.0f : 0.0f});
    return static_cast<int>(groups.size()) - 1;
}

int Scene::findGroup(const std::string& name) const {
    for (size_t i = 0; i < groups.size(); ++i)
        if (groups[i].name == name) return static_cast<int>(i);
    return -1;
}

void Scene::setGroup(int g, bool on) {
    if (g < 0 || g >= static_cast<int>(groups.size())) return;
    groups[g].on = on;
}

bool Scene::update(float dt) {
    bool changing = false;
    for (LightGroup& g : groups) {
        float target = g.on ? 1.0f : 0.0f;
        if (g.level != target) {
            float step = g.fadeSpeed * dt;
            g.level = target > g.level ? std::min(target, g.level + step) : std::max(target, g.level - step);
            changing = true;
            if (g.level == target) probesDirty = true;   // re-capture indirect light once the fade ends
        }
    }
    return changing;
}

float Scene::groundHeight(float x, float z, float feetY, float maxStep) const {
    float best = terrainHeight ? terrainHeight(x, z) : 0.0f;
    if (best > feetY + maxStep) best = -1e9f;
    for (const AABB& s : walkSurfaces) {
        if (x < s.min.x || x > s.max.x || z < s.min.z || z > s.max.z) continue;
        if (s.max.y <= feetY + maxStep && s.max.y > best) best = s.max.y;
    }
    return best < -1e8f ? feetY : best;
}

} // namespace sv
