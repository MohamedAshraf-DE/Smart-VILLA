#include "showcase/ArchKit.h"

#include "core/Paths.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace sv::arch {

TexturePtr MatFactory::t(const std::string& rel, TexUsage u) { return tc.request(paths::asset(rel), u); }

MaterialPtr MatFactory::polyHaven(const std::string& id, float tileMeters, bool ao) {
    auto m = std::make_shared<Material>();
    m->name = id;
    std::string p = "textures/" + id + "/" + id + "_";
    m->albedoMap = t(p + "diffuse_2k.jpg", TexUsage::Color);
    m->normalMap = t(p + "nor_gl_2k.jpg", TexUsage::Normal);
    m->roughnessMap = t(p + "rough_2k.jpg", TexUsage::Single);
    if (ao) m->occlusionMap = t(p + "ao_2k.jpg", TexUsage::Single);
    m->roughness = 1.0f;
    m->uvScale = vec2(1.0f / tileMeters);
    return m;
}

MaterialPtr MatFactory::ambientCG(const std::string& id, float tileMeters) {
    auto m = std::make_shared<Material>();
    m->name = id;
    std::string p = "textures/" + id + "/" + id + "_2K-JPG_";
    m->albedoMap = t(p + "Color.jpg", TexUsage::Color);
    m->normalMap = t(p + "NormalGL.jpg", TexUsage::Normal);
    m->roughnessMap = t(p + "Roughness.jpg", TexUsage::Single);
    m->roughness = 1.0f;
    m->uvScale = vec2(1.0f / tileMeters);
    return m;
}

MaterialPtr MatFactory::plain(const std::string& name, vec3 color, float roughness, float metallic) {
    auto m = std::make_shared<Material>();
    m->name = name;
    m->baseColor = glm::vec4(color, 1.0f);
    m->roughness = roughness;
    m->metallic = metallic;
    return m;
}

glm::quat yawQuat(float deg) { return glm::angleAxis(glm::radians(deg), vec3(0, 1, 0)); }

float hash01(unsigned a, unsigned b) {
    unsigned h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (h & 0xFFFFFF) / 16777216.0f;
}

// ------------------------------------------------------------------------------------
MeshBuilder& Arch::of(const MaterialPtr& m) {
    auto it = m_parts.find(m.get());
    if (it == m_parts.end()) {
        m_order.push_back(m.get());
        it = m_parts.emplace(m.get(), std::make_pair(m, MeshBuilder())).first;
    }
    return it->second.second;
}

void Arch::collider(const std::string& name, vec3 a, vec3 b) {
    m_scene.colliders.push_back({name, AABB{glm::min(a, b), glm::max(a, b)}});
}

void Arch::walk(vec3 a, vec3 b) { m_scene.walkSurfaces.push_back(AABB{glm::min(a, b), glm::max(a, b)}); }

void Arch::box(const MaterialPtr& m, vec3 a, vec3 b, unsigned flags, unsigned faces) {
    vec3 mn = glm::min(a, b), mx = glm::max(a, b);
    if (mx.x - mn.x < 1e-5f || mx.y - mn.y < 1e-5f || mx.z - mn.z < 1e-5f) return;
    of(m).addBox(mn, mx, faces);
    m_scene.staticBoxes.push_back({mn, mx});
    if (flags & Collide) collider(m->name, mn, mx);
    if (flags & Walk) walk(mn, mx);
}

void Arch::boxUV(const MaterialPtr& m, vec3 a, vec3 b, vec2 uvOffset, bool rotate90, unsigned faces) {
    MeshBuilder& mb = of(m);
    size_t first = mb.vertexCount();
    mb.addBox(glm::min(a, b), glm::max(a, b), faces);
    mb.offsetUVsSince(first, uvOffset, rotate90);
    m_scene.staticBoxes.push_back({glm::min(a, b), glm::max(a, b)});
}

void Arch::wall(const MaterialPtr& m, int axis, float a0, float a1, float t0, float t1, float y0, float y1,
                const std::vector<Opening>& openings, unsigned flags) {
    auto put = [&](float u0, float u1, float v0, float v1) {
        if (u1 - u0 < 1e-4f || v1 - v0 < 1e-4f) return;
        if (axis == 0) box(m, {u0, v0, t0}, {u1, v1, t1}, flags);
        else box(m, {t0, v0, u0}, {t1, v1, u1}, flags);
    };
    // Split the wall into vertical strips at every opening edge; in each strip the
    // openings that cover it are stacked vertically (e.g. a door below a first-floor
    // window) and the wall fills the gaps between them. Adjacent strips with the same
    // vertical profile are merged so plain walls stay single boxes.
    std::vector<float> cuts{a0, a1};
    for (const Opening& o : openings) {
        if (o.a0 > a0 && o.a0 < a1) cuts.push_back(o.a0);
        if (o.a1 > a0 && o.a1 < a1) cuts.push_back(o.a1);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](float x, float y) { return std::abs(x - y) < 1e-5f; }), cuts.end());
    auto profile = [&](float mid) {
        std::vector<std::pair<float, float>> holes;
        for (const Opening& o : openings)
            if (mid > o.a0 && mid < o.a1) holes.push_back({std::max(o.y0, y0), std::min(o.y1, y1)});
        std::sort(holes.begin(), holes.end());
        std::vector<std::pair<float, float>> solid;
        float cursor = y0;
        for (auto& h : holes) {
            if (h.first > cursor) solid.push_back({cursor, h.first});
            cursor = std::max(cursor, h.second);
        }
        if (cursor < y1) solid.push_back({cursor, y1});
        return solid;
    };
    size_t i = 0;
    while (i + 1 < cuts.size()) {
        auto prof = profile(0.5f * (cuts[i] + cuts[i + 1]));
        size_t j = i + 1;
        while (j + 1 < cuts.size() && profile(0.5f * (cuts[j] + cuts[j + 1])) == prof) ++j;
        for (auto& sp : prof) put(cuts[i], cuts[j], sp.first, sp.second);
        i = j;
    }
}

void Arch::tileFloor(const MaterialPtr& tile, const MaterialPtr& grout, float x0, float x1, float z0, float z1,
                     float y, vec2 ts, float joint, vec2 origin, float thick, bool walkable, unsigned seed, bool staggered) {
    // grout / bedding under the joints
    box(grout, {x0, y - thick - 0.02f, z0}, {x1, y - 0.004f, z1}, None, MeshBuilder::PosY);
    const int iz0 = static_cast<int>(std::floor((z0 - origin.y) / ts.y)), iz1 = static_cast<int>(std::ceil((z1 - origin.y) / ts.y));
    for (int iz = iz0; iz < iz1; ++iz) {
        float shift = (staggered && (iz & 1)) ? ts.x * 0.5f : 0.0f;
        const int ix0 = static_cast<int>(std::floor((x0 - origin.x - shift) / ts.x)), ix1 = static_cast<int>(std::ceil((x1 - origin.x - shift) / ts.x));
        for (int ix = ix0; ix < ix1; ++ix) {
            float tx0 = origin.x + shift + ix * ts.x, tz0 = origin.y + iz * ts.y;
            float tx1 = tx0 + ts.x, tz1 = tz0 + ts.y;
            // the joint is shared: half on each side; at a clipped edge the tile runs to the wall
            float ax0 = std::max(x0, tx0 + joint * 0.5f), ax1 = std::min(x1, tx1 - joint * 0.5f);
            float az0 = std::max(z0, tz0 + joint * 0.5f), az1 = std::min(z1, tz1 - joint * 0.5f);
            if (tx0 < x0) ax0 = x0;
            if (tx1 > x1) ax1 = x1;
            if (tz0 < z0) az0 = z0;
            if (tz1 > z1) az1 = z1;
            if (ax1 - ax0 < 0.01f || az1 - az0 < 0.01f) continue;
            unsigned key = static_cast<unsigned>(ix * 7919 + iz * 104729) + seed * 31337u;
            vec2 off(hash01(key, 1) * 7.0f, hash01(key, 2) * 7.0f);
            boxUV(tile, {ax0, y - thick, az0}, {ax1, y, az1}, off, hash01(key, 3) > 0.5f,
                  MeshBuilder::All & ~MeshBuilder::NegY);
        }
    }
    if (walkable) walk({x0, y - thick, z0}, {x1, y, z1});
}

void Arch::glazing(const MaterialPtr& glass, const MaterialPtr& frame, int axis, float a0, float a1, float c,
                   float y0, float y1, float maxPane, const std::vector<float>& transoms, bool collide) {
    const float fw = 0.05f, fd = 0.07f;   // 50 mm sightline, 70 mm deep profile
    auto bar = [&](float u0, float u1, float v0, float v1) {
        if (axis == 0) box(frame, {u0, v0, c - fd * 0.5f}, {u1, v1, c + fd * 0.5f});
        else box(frame, {c - fd * 0.5f, v0, u0}, {c + fd * 0.5f, v1, u1});
    };
    auto pane = [&](float u0, float u1, float v0, float v1) {
        if (axis == 0) box(glass, {u0, v0, c - 0.006f}, {u1, v1, c + 0.006f});
        else box(glass, {c - 0.006f, v0, u0}, {c + 0.006f, v1, u1});
    };
    int n = std::max(1, static_cast<int>(std::ceil((a1 - a0) / maxPane)));
    float w = (a1 - a0) / n;
    bar(a0, a1, y0, y0 + 0.04f);                      // sill profile (mostly recessed in the floor)
    bar(a0, a1, y1 - fw, y1);                         // head
    std::vector<float> ys{y0 + 0.04f};
    for (float t : transoms) ys.push_back(t);
    ys.push_back(y1 - fw);
    for (size_t k = 1; k + 1 < ys.size(); ++k) bar(a0, a1, ys[k] - fw * 0.5f, ys[k] + fw * 0.5f);
    for (int i = 0; i <= n; ++i) {
        float u = a0 + i * w;
        float u0 = i == 0 ? a0 : u - fw * 0.5f, u1 = i == n ? a1 : u + fw * 0.5f;
        if (i == 0) u1 = a0 + fw;
        if (i == n) u0 = a1 - fw;
        bar(u0, u1, y0, y1);
    }
    for (int i = 0; i < n; ++i) {
        float u0 = a0 + i * w + (i == 0 ? fw : fw * 0.5f), u1 = a0 + (i + 1) * w - (i == n - 1 ? fw : fw * 0.5f);
        for (size_t k = 0; k + 1 < ys.size(); ++k) {
            float v0 = ys[k] + (k == 0 ? 0.0f : fw * 0.5f), v1 = ys[k + 1] - (k + 2 == ys.size() ? 0.0f : fw * 0.5f);
            pane(u0, u1, v0, v1);
        }
    }
    if (collide) {
        if (axis == 0) collider("glazing", {a0, y0, c - 0.05f}, {a1, y1, c + 0.05f});
        else collider("glazing", {c - 0.05f, y0, a0}, {c + 0.05f, y1, a1});
    }
}

void Arch::glassRail(const MaterialPtr& glass, const MaterialPtr& metal, int axis, float a0, float a1, float c, float y) {
    const float h = 1.05f;
    if (axis == 0) {
        box(metal, {a0, y, c - 0.03f}, {a1, y + 0.08f, c + 0.03f});              // base shoe
        box(glass, {a0, y + 0.08f, c - 0.008f}, {a1, y + h - 0.03f, c + 0.008f});
        box(metal, {a0, y + h - 0.03f, c - 0.015f}, {a1, y + h, c + 0.015f});    // top channel
        collider("balustrade", {a0, y, c - 0.06f}, {a1, y + h, c + 0.06f});
    } else {
        box(metal, {c - 0.03f, y, a0}, {c + 0.03f, y + 0.08f, a1});
        box(glass, {c - 0.008f, y + 0.08f, a0}, {c + 0.008f, y + h - 0.03f, a1});
        box(metal, {c - 0.015f, y + h - 0.03f, a0}, {c + 0.015f, y + h, a1});
        collider("balustrade", {c - 0.06f, y, a0}, {c + 0.06f, y + h, a1});
    }
}

void Arch::straightStair(const MaterialPtr& treadMat, const MaterialPtr& led, float x0, float x1, float zStart, int dir,
                         float y0, int risers, float rise, float tread, float thickness) {
    for (int i = 0; i < risers - 1; ++i) {   // the last riser lands on the upper floor
        float top = y0 + (i + 1) * rise;
        float za = zStart + dir * i * tread, zb = zStart + dir * (i + 1) * tread;
        vec3 a{x0, top - thickness, std::min(za, zb)}, b{x1, top, std::max(za, zb)};
        box(treadMat, a, b);
        walk(a, b);
        collider("stair tread", a, b);
        if (led) {   // hidden LED under the nosing, washes the tread below
            float zn = dir > 0 ? b.z : a.z;
            float zi = zn - dir * 0.05f;
            box(led, {x0 + 0.04f, top - thickness - 0.004f, std::min(zn, zi)}, {x1 - 0.04f, top - thickness, std::max(zn, zi)});
        }
    }
}

void Arch::flush(SceneNode* node) {
    for (const Material* key : m_order) {
        auto& p = m_parts[key];
        if (p.second.empty()) continue;
        *m_tris += p.second.indices().size() / 3;
        node->addMesh(p.second.build(), p.first);
    }
    m_parts.clear();
    m_order.clear();
}

} // namespace sv::arch
