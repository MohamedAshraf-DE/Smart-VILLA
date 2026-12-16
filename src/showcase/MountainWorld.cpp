// Phase 8: the mountain road north of the estate.
//
// The road and its landform are authored outside the engine (world/scripts, Blender + MRoadGen)
// and exported as engine-independent data in world/export:
//
//   terrain_near.f32 (+ _w)  final heights on a 0.5 m grid around the road, cut and fill
//                            included, with a blend weight that is 1 inside and fades to 0 at
//                            the grid's edges (and towards the estate)
//   terrain_far.f32          relief added to the base landscape north of the estate (8 m
//                            grid): the forested hills and the mountain ranges behind them
//   centerline.json          the designed centre line (1 m stations)
//   road.glb                 the road surface, markings, ditches, walls and guardrails
//   road_collision.bin       the same surfaces as a triangle list for physics
//
// Height of the ground (extends VillaWorld's worldHeight):
//   h += far(x, z)                     Catmull-Rom (C1: no slope steps under the wheels)
//   h  = mix(h, near(x, z), wNear)     bilinear on 0.5 m
#include "showcase/VillaInternal.h"

#include "core/Log.h"
#include "core/Paths.h"
#include "core/Timer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>

#include <glm/gtc/quaternion.hpp>
#include <sstream>

namespace sv::villa {

namespace {

float sstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Grid {
    float x0 = 0.0f, z0 = 0.0f, step = 1.0f;
    int nx = 0, nz = 0;
    std::vector<float> v;
    bool ok() const { return !v.empty(); }
    float x1() const { return x0 + (nx - 1) * step; }
    float z1() const { return z0 + (nz - 1) * step; }
    float at(int i, int j) const { return v[static_cast<size_t>(std::clamp(j, 0, nz - 1)) * nx + std::clamp(i, 0, nx - 1)]; }
    float bilinear(float x, float z) const {
        float fx = (x - x0) / step, fz = (z - z0) / step;
        int i = static_cast<int>(std::floor(fx)), j = static_cast<int>(std::floor(fz));
        float tx = fx - i, tz = fz - j;
        float a = at(i, j) + (at(i + 1, j) - at(i, j)) * tx;
        float b = at(i, j + 1) + (at(i + 1, j + 1) - at(i, j + 1)) * tx;
        return a + (b - a) * tz;
    }
    float cubic(float x, float z) const {
        float fx = (x - x0) / step, fz = (z - z0) / step;
        int i = static_cast<int>(std::floor(fx)), j = static_cast<int>(std::floor(fz));
        float tx = fx - i, tz = fz - j;
        auto cr = [](float p0, float p1, float p2, float p3, float t) {
            return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
        };
        float r[4];
        for (int k = 0; k < 4; ++k) r[k] = cr(at(i - 1, j - 1 + k), at(i, j - 1 + k), at(i + 1, j - 1 + k), at(i + 2, j - 1 + k), tx);
        return cr(r[0], r[1], r[2], r[3], tz);
    }
};

std::string readText(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
float jsonNumber(const std::string& s, const char* key) {
    size_t p = s.find(std::string("\"") + key + "\"");
    if (p == std::string::npos) return 0.0f;
    p = s.find(':', p);
    return p == std::string::npos ? 0.0f : std::strtof(s.c_str() + p + 1, nullptr);
}
bool loadGrid(Grid& g, const std::string& f32, const std::string& header) {
    std::string h = readText(header);
    if (h.empty()) return false;
    g.x0 = jsonNumber(h, "x0");
    g.z0 = jsonNumber(h, "z0");
    g.step = jsonNumber(h, "step");
    g.nx = static_cast<int>(jsonNumber(h, "nx"));
    g.nz = static_cast<int>(jsonNumber(h, "nz"));
    g.v.assign(static_cast<size_t>(g.nx) * g.nz, 0.0f);
    FILE* f = std::fopen(f32.c_str(), "rb");
    if (!f) { g.v.clear(); return false; }
    size_t n = std::fread(g.v.data(), sizeof(float), g.v.size(), f);
    std::fclose(f);
    if (n != g.v.size()) { g.v.clear(); return false; }
    return true;
}

Grid g_near, g_nearW, g_far;
std::vector<vec3> g_route;   // centre line, 1 m stations
int g_state = 0;             // 0 not loaded, 1 loaded, -1 missing
bool g_enabled = true;

std::string exportDir() { return paths::asset("../world/export/"); }

// Phase 8.4: region of the mountain terrain mesh: 24 m cells from world/export/region.json
// (design_world.py), aligned to the grids of the terrain rings, which skip these cells
struct Region {
    float cell = 24.0f, x0 = 0.0f, z0 = 0.0f;
    int nx = 0, nz = 0;
    std::vector<uint8_t> m;
    bool at(int ix, int iz) const { return ix >= 0 && iz >= 0 && ix < nx && iz < nz && m[static_cast<size_t>(iz) * nx + ix]; }
    bool contains(float x, float z) const {
        float fx = (x - x0) / cell, fz = (z - z0) / cell;
        return fx > 0.0f && fz > 0.0f && at(static_cast<int>(fx), static_cast<int>(fz));
    }
} g_region;

float segDistance(vec2 p, size_t i) {
    vec2 a{g_route[i].x, g_route[i].z}, b{g_route[i + 1].x, g_route[i + 1].z};
    vec2 ab = b - a;
    float t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
    return glm::length(p - (a + ab * t));
}

// distance (xz) from p to the centre line (1 m stations). Phase 8.4: two passes for the 4+ km
// route: every 16th station first; any station lies within 8 m of one of those, so the nearest
// segment is next to a coarse station no further than the coarse minimum + 16 m.
float routeDistance(vec2 p) {
    const size_t n = g_route.size();
    if (n < 2) return 1e9f;
    constexpr size_t K = 16;
    float coarse = 1e9f;
    for (size_t i = 0; i < n; i += K) coarse = std::min(coarse, glm::length(p - vec2(g_route[i].x, g_route[i].z)));
    float best = 1e9f;
    for (size_t i = 0; i < n; i += K) {
        if (glm::length(p - vec2(g_route[i].x, g_route[i].z)) > coarse + 16.0f) continue;
        size_t a = i > K ? i - K : 0, b = std::min(n - 1, i + K);
        for (size_t j = a; j < b; ++j) best = std::min(best, segDistance(p, j));
    }
    return best;
}

void tintMaterials(SceneNode* n, const std::function<void(Material&)>& f, std::vector<Material*>& done) {
    if (!n) return;
    for (MeshDraw& d : n->draws())
        if (d.material && std::find(done.begin(), done.end(), d.material.get()) == done.end()) {
            f(*d.material);
            done.push_back(d.material.get());
        }
    for (auto& ch : n->children()) tintMaterials(ch.get(), f, done);
}

// Transform the highest-detail mesh once after seating it on the slope.
void collectObstacle(Scene& scene, const SceneNode& node) {
    for (const MeshDraw& draw : node.draws()) {
        if (draw.mesh->collisionPoints.empty()) continue;
        auto& points = scene.roadsideHulls.emplace_back();
        for (const auto& p : draw.mesh->collisionPoints)
            points.emplace_back(node.world() * glm::vec4(p, 1.0f));
    }
    for (const auto& child : node.children()) collectObstacle(scene, *child);
}

// Forest and roadside planting from world/export/forest.json.
// Trees use three mesh LODs and a crossed billboard, cross-faded by distance.
// Phase 9: the old town sign, 454 m up the road on its right-hand side, on the outside of the
// left-hand bend (world/scripts/p9/build_sign.py, sign_textures.py). compose_forest.py keeps the
// same spot and the line of sight to it free of trees.
void placeSign(Ctx& c) {
    Scene& s = c.scene;
    constexpr size_t kStation = 454;
    if (g_route.size() < kStation + 2) return;
    const std::string t = "textures/p9_sign/front_";
    auto face = c.mf.plain("SV9 sign face", vec3(0.75f), 1.0f);
    face->albedoMap = c.mf.t(t + "d.png", TexUsage::Color);
    face->normalMap = c.mf.t(t + "n.png", TexUsage::Normal);
    face->occlusionMap = face->roughnessMap = face->metallicMap = c.mf.t(t + "arm.png", TexUsage::Linear);
    face->roughnessChannel = 1;
    face->metallicChannel = 2;
    auto wood = c.mf.polyHaven("japanese_cedar_planks", 1.4f);
    wood->name = "SV9 sign posts";
    wood->baseColor = glm::vec4(0.085f, 0.105f, 0.115f, 1.0f);   // weathered, tarred
    auto metal = c.mf.plain("SV9 sign lamps", vec3(0.022f, 0.021f, 0.019f), 0.42f, 0.0f);
    metal->macroVariation = 0.4f;
    auto bulb = c.mf.plain("SV9 sign bulb", vec3(0.9f, 0.85f, 0.7f), 0.3f);
    bulb->emissive = vec3(1.0f, 0.66f, 0.34f) * 9.0f;
    for (auto& [k, m] : std::initializer_list<std::pair<const char*, MaterialPtr>>{
             {"SV9_SignFace", face}, {"SV9_SignBack", metal}, {"SV9_SignWood", wood}, {"SV9_SignMetal", metal}, {"SV9_SignBulb", bulb}})
        c.library[k] = m;
    auto model = c.load("models/p9_sign/sign.glb", -1);
    if (!model) return;

    const vec3 p = g_route[kStation], q = g_route[kStation + 1], from = g_route[kStation - 34];
    const vec2 dir = glm::normalize(vec2(q.x - p.x, q.z - p.z));
    const vec2 at = vec2(p.x, p.z) + vec2(-dir.y, dir.x) * 7.4f;             // to the right of the driving direction
    const vec2 look = glm::normalize(vec2(from.x, from.z) - at);             // towards a car coming round the bend
    const float yaw = std::atan2(look.x, look.y);
    const vec2 side(look.y, -look.x);                                        // the model's +X
    const float y = std::min(worldHeight(at.x + side.x * 1.15f, at.y + side.y * 1.15f), worldHeight(at.x - side.x * 1.15f, at.y - side.y * 1.15f));
    const vec3 origin(at.x, y, at.y);
    SceneNode* n = s.root.addChild("town sign");
    n->transform.position = origin;
    n->transform.rotation = glm::angleAxis(yaw, vec3(0, 1, 0));
    n->addChild(std::move(model));
    auto world = [&](vec3 l) { return origin + vec3(side.x, 0, side.y) * l.x + vec3(0, l.y, 0) + vec3(look.x, 0, look.y) * l.z; };

    const int lamps = s.addGroup("Town sign", true);
    for (float sx : {-0.72f, 0.72f}) {   // the two gooseneck lamps: warm pools on the board, lit day and night
        const vec3 head = world({sx, 3.26f, 0.48f}), aim = world({sx, 2.26f, 0.14f}) - world({sx, 3.26f, 0.48f});
        LocalLight& l = c.spot("sign lamp", head, aim, 2900.0f, 2.6f, 20.0f, 47.0f, 6.0f, lamps);
        l.sourceRadius = 0.05f;
    }
    // a solid slab for the car and the walker
    vec3 b[8];
    for (int i = 0; i < 8; ++i) b[i] = world({(i & 1) ? 1.8f : -1.8f, (i & 2) ? 3.0f : -0.4f, (i & 4) ? 0.06f : -0.20f});
    for (auto f : {std::array<int, 4>{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4}, {1, 5, 7, 3}, {2, 3, 7, 6}, {0, 4, 5, 1}})
        for (int i : {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}) s.barrierTriangles.push_back(b[f[static_cast<size_t>(i)]]);
    s.mist = {world({0.0f, 1.6f, 0.0f}), 26.0f, 104.0f, 0.021f, 0.85f};
    LOG_INFO("town sign at (%.1f, %.1f, %.1f)", origin.x, origin.y, origin.z);
}

// Phase 10: the bay at the top of the road (world/scripts/design_world.py: BAY_C, BAY_Y), for the mist
constexpr glm::vec4 kBay(-420.0f, -1640.0f, 330.0f, 211.0f);

// Phase 10: old timber houses, road signs, fences and stone lanterns (models: world/scripts/p10/build_village.py,
// places: world/scripts/p10/place_village.py -> world/export/village.txt), and the lamps of the long bridge.
// Windows, lanterns and lamps burn with the estate's street lights.
void placeVillage(Ctx& c) {
    Scene& s = c.scene;
    const int group = c.v.groupStreet;
    s.bay = kBay;
    auto timber = c.mf.polyHaven("japanese_cedar_planks", 1.6f);
    timber->name = "SV10 old timber";
    timber->baseColor = glm::vec4(0.070f, 0.078f, 0.085f, 1.0f);
    timber->macroVariation = 0.6f;
    auto plaster = c.mf.polyHaven("plaster_grey_04", 2.2f);
    plaster->name = "SV10 clay plaster";
    plaster->baseColor = glm::vec4(0.86f, 0.80f, 0.68f, 1.0f);
    plaster->macroVariation = 0.9f;
    plaster->doubleSided = true;
    auto tile = c.mf.plain("SV10 roof tiles", vec3(0.060f, 0.066f, 0.074f), 0.46f);
    tile->macroVariation = 0.8f;
    auto stone = c.mf.polyHaven("concrete_moss", 1.8f);
    stone->name = "SV10 old stone";
    stone->baseColor = glm::vec4(0.55f, 0.56f, 0.50f, 1.0f);
    auto glowing = [&](const char* name, vec3 albedo, vec3 glow, float power) {
        auto m = c.mf.plain(name, albedo, 0.85f);
        m->emissive = glow;
        m->emissiveIntensity = power;
        m->lightGroup = group;
        return m;
    };
    auto paper = glowing("SV10 lit paper", vec3(0.62f, 0.56f, 0.44f), vec3(1.0f, 0.56f, 0.22f), 1.7f);
    auto flame = glowing("SV10 lantern light", vec3(0.6f, 0.5f, 0.35f), vec3(1.0f, 0.55f, 0.20f), 4.5f);
    auto atlas = c.mf.t("textures/p10/signs_d.png", TexUsage::Color);
    auto lantern = glowing("SV10 paper lantern", vec3(1.0f), vec3(1.0f, 0.60f, 0.27f), 3.2f);
    lantern->albedoMap = lantern->emissiveMap = atlas;
    auto face = c.mf.plain("SV10 sign face", vec3(0.80f), 0.42f);
    face->albedoMap = atlas;
    auto cloth = c.mf.plain("SV10 shop curtain", vec3(0.9f), 0.95f);
    cloth->albedoMap = atlas;
    auto steel = c.mf.plain("SV10 sign steel", vec3(0.24f, 0.25f, 0.25f), 0.5f);
    steel->macroVariation = 0.5f;
    auto mirror = c.mf.plain("SV10 curve mirror", vec3(0.82f), 0.06f, 1.0f);
    auto orange = c.mf.plain("SV10 mirror post", vec3(0.46f, 0.13f, 0.02f), 0.5f);
    orange->macroVariation = 0.6f;
    for (auto& [k, m] : std::initializer_list<std::pair<const char*, MaterialPtr>>{
             {"SV10_Timber", timber}, {"SV10_Plaster", plaster}, {"SV10_Tile", tile}, {"SV10_Stone", stone}, {"SV10_Paper", paper},
             {"SV10_Glow", flame}, {"SV10_Lantern", lantern}, {"SV10_Sign", face}, {"SV10_Cloth", cloth}, {"SV10_SignMetal", steel},
             {"SV10_Mirror", mirror}, {"SV10_Orange", orange}})
        c.library[k] = m;

    std::stringstream in(readText(exportDir() + "village.txt"));
    std::string model;
    float x, y, z, yaw, scale, hx, hy, hz, keep;
    int placed = 0;
    while (in >> model >> x >> y >> z >> yaw >> scale >> hx >> hy >> hz >> keep) {
        if (y < -900.0f) y = worldHeight(x, z);
        SceneNode* n = c.place("models/p10/" + model + ".glb", {x, y, z}, yaw, scale, false, group, "landmark");
        if (!n) continue;
        ++placed;
        n->frozen = true;
        const float a = glm::radians(yaw);
        const vec3 f(std::sin(a), 0.0f, std::cos(a)), r(f.z, 0.0f, -f.x), o(x, y, z);
        const bool house = model.rfind("house", 0) == 0;
        if (hx > 0.0f) {   // a solid box for the car and the walker (its top closed, its underside open)
            vec3 b[8];
            for (int i = 0; i < 8; ++i) b[i] = o + r * ((i & 1) ? hx : -hx) + f * ((i & 4) ? hz : -hz) + vec3(0.0f, (i & 2) ? hy : -0.6f, 0.0f);
            for (auto q : {std::array<int, 4>{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4}, {1, 5, 7, 3}, {2, 3, 7, 6}})
                for (int i : {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}) s.barrierTriangles.push_back(b[q[static_cast<size_t>(i)]]);
        }
        if (house) {       // light falling out of the windows onto the yard, the lanterns under the eaves
            for (float side : {-2.2f, 2.2f}) c.point("house light", o + f * (hz + 0.9f) + r * side + vec3(0, 1.75f, 0), 2600.0f, 1.5f, 11.0f, group).sourceRadius = 0.25f;
        } else if (model == "stone_lantern") {
            c.point("stone lantern", o + f * 0.45f + vec3(0, 1.22f, 0), 2300.0f, 0.35f, 5.0f, group).sourceRadius = 0.08f;
        }
    }
    // the bridge's lamps: "lamps": [[x, y, z], ...] in road_report.json
    const std::string rep = readText(exportDir() + "road_report.json");
    int lamps = 0;
    size_t q = rep.find("\"lamps\"");
    if (q != std::string::npos) {
        const char* t = rep.c_str() + rep.find('[', q) + 1;
        for (; *t && *t != ']'; ++t) {
            vec3 v;
            if (*t != '[') continue;
            if (std::sscanf(t + 1, "%f, %f, %f", &v.x, &v.y, &v.z) == 3) {
                c.spot("bridge lamp", v, {0.0f, -1.0f, 0.0f}, 3100.0f, 46.0f, 38.0f, 72.0f, 24.0f, group).sourceRadius = 0.12f;
                ++lamps;
            }
            while (*t && *t != ']') ++t;
            if (!*t) break;
        }
    }
    LOG_INFO("village: %d houses, signs, fences and lanterns, %d bridge lamps", placed, lamps);
}

void plantForest(Ctx& c) {
    if (std::getenv("SV8_PROFILE_NO_FOREST")) return;   // profiling switch (development only)
    std::string js = readText(exportDir() + "forest.json");
    if (js.empty()) { LOG_WARN("mountain: forest.json missing (world/scripts/scatter_forest.py)"); return; }
    std::vector<std::string> species, setup;   // setup: Phase 9 settings per species ("-": the Phase 8 defaults below)
    std::vector<float> trunk, inst, footprint, embed, tilt;
    {
        auto strings = [&](const char* key, std::vector<std::string>& outv) {
            size_t p = js.find(key);
            if (p == std::string::npos) return;
            p += std::strlen(key);
            size_t e = js.find(']', p);
            for (size_t q = js.find('"', p); q != std::string::npos && q < e; q = js.find('"', q + 1)) {
                size_t r = js.find('"', q + 1);
                outv.push_back(js.substr(q + 1, r - q - 1));
                q = r;
            }
        };
        strings("\"species\": [", species);
        strings("\"kinds\": [", setup);
        auto numbers = [&](const char* key, std::vector<float>& outv) {
            size_t a = js.find(key);
            if (a == std::string::npos) return;
            const char* ptr = js.c_str() + js.find('[', a) + 1;
            while (*ptr && *ptr != ']') {
                char* end = nullptr;
                float v = std::strtof(ptr, &end);
                if (end == ptr) { ++ptr; continue; }
                outv.push_back(v);
                ptr = end;
                while (*ptr == ',' || *ptr == ' ') ++ptr;
            }
        };
        numbers("\"trunk_radius\"", trunk);
        numbers("\"footprint\"", footprint);
        numbers("\"embed\"", embed);
        numbers("\"tilt\"", tilt);
        numbers("\"instances\"", inst);
    }
    Timer t;
    struct Kind { std::vector<std::string> files; std::vector<float> bands; const char* category; };
    std::vector<Kind> kinds;
    for (size_t si = 0; si < species.size(); ++si) {
        const std::string& sp = species[si];
        if (si < setup.size() && setup[si].size() > 4) {   // Phase 9 plants (world/unreal/compose_forest.py)
            char dir[16] = {}, cat[16] = {};
            float H = 1.0f, b0, b1, b2, b3;
            glm::vec4 w(0.0f), w2(0.0f);
            vec3 tint(1.0f), bb(1.0f);
            if (std::sscanf(setup[si].c_str(), "%15s %15s %f %f %f %f %f wind %f %f %f %f %f %f tint %f %f %f bb %f %f %f", dir, cat, &H, &b0, &b1, &b2, &b3,
                            &w.x, &w.y, &w2.x, &w2.y, &w2.z, &w2.w, &tint.x, &tint.y, &tint.z, &bb.x, &bb.y, &bb.z) != 19)
                LOG_WARN("forest: cannot read the settings of %s", sp.c_str());
            const bool isTree = std::strcmp(cat, "tree") == 0;
            const std::string b = std::string("models/") + dir + "/" + sp;
            Kind k{{b + "_lod0.glb", b + "_lod1.glb", b + "_lod2.glb"}, {b0, b1, b2, b3}, isTree ? "tree" : "plant"};
            if (isTree) { k.files.push_back(b + "_bb.glb"); k.bands.push_back(1e9f); }
            w.z = H;
            w.w = 1.0f;
            std::vector<Material*> done;
            for (const std::string& f : k.files) {
                auto m = c.load(f, -1);
                if (!m) continue;
                tintMaterials(m.get(), [&](Material& mat) {
                    const bool leaf = mat.name.find("_leaf") != std::string::npos, billboard = mat.name.find("_billboard_leaf") != std::string::npos;
                    if (billboard) mat.doubleSided = false;   // both windings are in the mesh
                    if (leaf) mat.baseColor *= glm::vec4(billboard ? bb : tint, 1.0f);
                    mat.wind = w;
                    mat.wind2 = billboard ? glm::vec4(0.0f, 0.0f, 1.0f, 0.0f) : w2;   // impostors bend with the trunk
                    if (isTree) mat.forestTree = {H, billboard ? 1.0f : 0.0f};
                    else {
                        mat.castShadow = false;
                        mat.metallic = 0.0f;         // some of the source maps mark leaves as metal
                        mat.metallicMap = nullptr;
                        mat.roughness = std::max(mat.roughness, 0.8f);
                    }
                }, done);
            }
            kinds.push_back(std::move(k));
            continue;
        }
        std::string b = "models/p8/" + sp + "/" + sp;
        bool tree = sp.rfind("sugi", 0) == 0 || sp.rfind("maple", 0) == 0 || sp == "conifer_young";
        bool hard = sp.rfind("rock", 0) == 0 || sp == "stump" || sp == "deadwood" || sp == "roots";
        bool maple = sp.rfind("maple", 0) == 0;   // Maxtree: heavy full-detail level, only right at the roadside
        if (tree) kinds.push_back({{b + "_lod0.glb", b + "_lod1.glb", b + "_lod2.glb", b + "_bb.glb"}, {0.0f, maple ? 9.0f : 14.0f, maple ? 32.0f : 38.0f, 85.0f, 1e9f}, "tree"});
        else if (hard) kinds.push_back({{b + "_lod0.glb", b + "_lod1.glb"}, {0.0f, 14.0f, 65.0f}, "landscape"});
        else kinds.push_back({{b + "_lod0.glb", b + "_lod1.glb", b + "_lod2.glb"}, {0.0f, 6.0f, 14.0f, 28.0f}, "plant"});
        // material look-development (shared by every instance: the model cache shares materials)
        bool conifer = sp.rfind("sugi", 0) == 0 || sp == "conifer_young";
        std::vector<Material*> done;
        for (const std::string& f : kinds.back().files) {
            auto m = c.load(f, -1);
            if (!m) continue;
            tintMaterials(m.get(), [&](Material& mat) {
                std::string n = mat.name;
                std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                bool leaf = n.find("leaf") != std::string::npos;
                // Each impostor plane already has a reverse-wound copy with its own
                // normals. Rendering both copies two-sided causes depth fighting
                // as they sway. Keep ordinary leaf cards two-sided as authored.
                const bool billboard = n.find("_billboard_leaf") != std::string::npos;
                if (billboard) mat.doubleSided = false;
                // The baked cards receive considerably more skylight than
                // overlapping needles. Match them in linear colour space.
                // Phase 8.3: the cards were tinted towards blue and kept at half the
                // brightness of the mesh needles; with the distance haze added on top,
                // the far forest read as a pale grey-mint. Both now share the deep,
                // slightly yellow cedar green; the cards stay ~20 % darker (no
                // self-occlusion between needles on a flat card).
                if (conifer && leaf) mat.baseColor *= billboard ? glm::vec4(0.098f, 0.112f, 0.066f, 1.0f)
                                                                : glm::vec4(0.255f, 0.262f, 0.205f, 1.0f);
                else if (conifer) mat.baseColor *= glm::vec4(0.78f, 0.56f, 0.44f, 1.0f);          // reddish-brown cedar bark
                else if (billboard) mat.baseColor *= glm::vec4(0.62f, 0.60f, 0.50f, 1.0f);
                if (tree) {
                    const float height = sp == "sugi_a" ? 27.0f : sp == "sugi_b" ? 29.0f : sp == "sugi_c" ? 25.0f :
                                         conifer ? 11.0f : 13.0f;
                    mat.forestTree = {height, billboard ? 1.0f : 0.0f};
                    mat.wind = glm::vec4(height * (conifer ? 0.017f : 0.022f),
                                         leaf && !billboard ? 0.012f : 0.0f, height, 1.0f);
                } else if (!hard) {
                    const bool grass = sp.rfind("grass", 0) == 0;
                    mat.wind = grass ? glm::vec4(0.085f, 0.007f, 0.8f, 2.0f) : glm::vec4(0.032f, 0.005f, 0.8f, 1.2f);
                }
                if (sp.rfind("rock", 0) == 0) mat.baseColor *= glm::vec4(0.60f, 0.74f, 0.84f, 1.0f);   // Phase 9: grey, not brick red
                if (!tree && !hard) mat.castShadow = false;   // ground cover: contact shading comes from SSAO
            }, done);
        }
    }
    int unseated = 0;
    // Ground contact against the terrain as it is rendered (worldHeight builds the terrain mesh):
    // the base goes to the lowest point under the object's footprint, minus its embedding, so no
    // side of it hangs over a slope; rocks and logs lean into the slope, trees grow upright.
    int placed = 0, colliders = 0, moved = 0;
    float maxMove = 0.0f;
    auto at = [](const std::vector<float>& v, int k, float d) { return k < static_cast<int>(v.size()) ? v[k] : d; };
    for (size_t i = 0; i + 6 <= inst.size(); i += 6) {
        int k = static_cast<int>(inst[i]);
        if (k < 0 || k >= static_cast<int>(kinds.size())) continue;
        static const char* only = std::getenv("SV8_PROFILE_ONLY");   // profiling switch: one category only
        if (only && std::strcmp(only, kinds[k].category) != 0) continue;
        vec3 p{inst[i + 1], inst[i + 2], inst[i + 3]};
        const float sc = inst[i + 5];
        const float rf = std::max(0.15f, at(footprint, k, 0.3f) * sc);
        float hmin = worldHeight(p.x, p.z), sx = 0.0f, sz = 0.0f, hsum = 0.0f;
        float ring[8];
        for (int a = 0; a < 8; ++a) {
            float ang = a * 0.7853982f, cx = std::cos(ang), cz = std::sin(ang);
            float h = worldHeight(p.x + cx * rf, p.z + cz * rf);
            ring[a] = h;
            hmin = std::min(hmin, h);
            hsum += h;
            sx += h * cx; sz += h * cz;       // least-squares slope of the ring
        }
        const vec2 grad{sx / (4.0f * rf), sz / (4.0f * rf)};
        vec3 n = glm::normalize(vec3(-grad.x, 1.0f, -grad.y));
        float y = hmin - at(embed, k, 0.05f) * sc;
        float yaw = inst[i + 4];
        // Phase 9: patches of low plants lean with the slope, so they sit on its plane (seated at
        // the lowest point under them they were half buried on the cut slopes)
        if (static_cast<size_t>(k) < setup.size() && setup[k].size() > 4 && std::strcmp(kinds[k].category, "plant") == 0)
            y = std::max(hsum / 8.0f, worldHeight(p.x, p.z)) - at(embed, k, 0.03f) * sc;   // Phase 10: not pulled down by a ditch beside them
        // Phase 8.3: fallen logs and root plates lie ON the slope. Seated at the lowest point of
        // a 1.3-1.4 m footprint and then tilted, one end dug into the hill while the other stood
        // out of it like a plank. Now they rest on the fitted plane of the ground (its height at
        // the centre is the ring's mean), a log lies along the contour (as logs come to rest),
        // and none is placed where the ground is too steep to hold it or too uneven to lie on.
        if (species[k] == "deadwood" || species[k] == "roots") {
            const float hplane = hsum / 8.0f;
            float resid = 0.0f;
            for (int a = 0; a < 8; ++a) {
                float ang = a * 0.7853982f;
                resid = std::max(resid, std::abs(ring[a] - (hplane + (grad.x * std::cos(ang) + grad.y * std::sin(ang)) * rf)));
            }
            bool ok = glm::length(grad) < 0.62f && resid < 0.12f + 0.05f * rf;
            if (ok && species[k] == "deadwood") {
                vec2 along = glm::length(grad) > 1e-3f ? vec2(-grad.y, grad.x) / glm::length(grad) : vec2(1.0f, 0.0f);
                yaw = glm::degrees(std::atan2(-along.y, along.x)) + (std::fmod(std::abs(inst[i + 4]), 36.0f) - 18.0f);
                const float half = 1.5f * sc;
                float bow = 0.5f * (worldHeight(p.x + along.x * half, p.z + along.y * half) + worldHeight(p.x - along.x * half, p.z - along.y * half)) -
                            worldHeight(p.x, p.z);
                ok = std::abs(bow) < 0.12f;   // a hump would lift its ends, a hollow bury them
            }
            if (!ok) { ++unseated; continue; }
            y = hplane - at(embed, k, 0.05f) * sc * 0.6f;
        }
        float dy = std::abs(y - p.y);
        maxMove = std::max(maxMove, dy);
        if (dy > 0.25f) ++moved;
        p.y = y;
        SceneNode* node = c.placeLod(kinds[k].files, kinds[k].bands, p, yaw, sc, kinds[k].category);
        if (node) {
            ++placed;
            node->frozen = true;   // static from here on: the renderer caches its draw items
            float tl = at(tilt, k, 0.0f);
            if (tl > 0.0f) {
                vec3 up = glm::normalize(glm::mix(vec3(0, 1, 0), n, tl));
                vec3 axis = glm::cross(vec3(0, 1, 0), up);
                float sa = glm::length(axis);
                if (sa > 1e-4f)
                    node->transform.rotation = glm::angleAxis(std::asin(std::min(sa, 1.0f)), axis / sa) * node->transform.rotation;
                node->updateWorld(glm::mat4(1.0f));
            }
        }
        if (node && species[k].rfind("maple", 0) == 0) c.scene.leafTrees.push_back(glm::vec4(p, 6.5f * sc));
        float r = k < static_cast<int>(trunk.size()) ? trunk[k] * inst[i + 5] : 0.0f;
        if (node && !node->children().empty() && (species[k].rfind("rock_", 0) == 0 ||
                                                  species[k] == "stump" || species[k] == "deadwood"))
            collectObstacle(c.scene, *node->children().front());
        if (node && r > 0.0f && routeDistance({p.x, p.z}) < 60.0f) {   // trunks the car or the walker can reach
            c.scene.colliders.push_back({"tree trunk", AABB{{p.x - r, p.y - 0.5f, p.z - r}, {p.x + r, p.y + 5.0f, p.z + r}}, true, r});
            ++colliders;
        }
    }
    LOG_INFO("mountain forest: %d plants (%zu species), %d trunk colliders, %.1f s; seated on the rendered terrain: %d moved > 0.25 m (max %.2f m); "
             "%d logs / root plates left out on steep or uneven ground",
             placed, species.size(), colliders, t.elapsed(), moved, maxMove, unseated);
}

} // namespace

// Region of the mountain terrain mesh (aligned to the 1.2 / 4 / 24 m grids of the terrain rings,
// whose cells inside it are skipped) and of the fine physics height field.
bool inMountainRegion(float x, float z) {
    return g_state > 0 && g_region.contains(x, z);
}

void setMountainEnabled(bool on) { g_enabled = on; }

const std::vector<vec3>& mountainRoute() { return g_route; }

bool initMountain() {
    if (g_state != 0) return g_state > 0;
    Timer t;
    const std::string d = exportDir();
    bool ok = loadGrid(g_near, d + "terrain_near.f32", d + "terrain_near.f32.json") &&
              loadGrid(g_nearW, d + "terrain_near_w.f32", d + "terrain_near.f32.json") &&
              loadGrid(g_far, d + "terrain_far.f32", d + "terrain_far.f32.json");
    if (ok) {
        std::string cl = readText(d + "centerline.json");
        for (size_t p = cl.find("\"p\": ["); p != std::string::npos; p = cl.find("\"p\": [", p + 6)) {
            vec3 q;
            if (std::sscanf(cl.c_str() + p + 6, "%f, %f, %f", &q.x, &q.y, &q.z) == 3) g_route.push_back(q);
        }
        ok = g_route.size() > 10;
    }
    if (ok) {
        // the region mask; older exports (no region.json) keep the first section's rectangle
        std::string rj = readText(d + "region.json");
        Region& r = g_region;
        if (!rj.empty()) {
            r.cell = jsonNumber(rj, "cell");
            r.x0 = jsonNumber(rj, "x0");
            r.z0 = jsonNumber(rj, "z0");
            r.nx = static_cast<int>(jsonNumber(rj, "nx"));
            r.nz = static_cast<int>(jsonNumber(rj, "nz"));
            r.m.assign(static_cast<size_t>(std::max(r.nx, 0)) * std::max(r.nz, 0), 0);
            size_t q = rj.find("\"rows\"");
            if (q != std::string::npos) q = rj.find('[', q);
            for (int iz = 0; iz < r.nz && q != std::string::npos; ++iz) {
                q = rj.find('"', q + 1);                       // opening quote of row iz
                if (q == std::string::npos) break;
                size_t e = rj.find('"', q + 1);
                if (e == std::string::npos) break;
                for (int ix = 0; ix < r.nx && q + 1 + ix < e; ++ix) r.m[static_cast<size_t>(iz) * r.nx + ix] = rj[q + 1 + ix] == '1';
                q = e;
            }
        }
        if (r.m.empty() || r.cell <= 0.0f) {
            r.cell = 24.0f; r.x0 = MOUNTAIN_X0; r.z0 = MOUNTAIN_Z0;
            r.nx = static_cast<int>((MOUNTAIN_X1 - MOUNTAIN_X0) / 24.0f); r.nz = static_cast<int>((MOUNTAIN_Z1 - MOUNTAIN_Z0) / 24.0f);
            r.m.assign(static_cast<size_t>(r.nx) * r.nz, 1);
        }
    }
    g_state = ok ? 1 : -1;
    if (ok)
        LOG_INFO("mountain: terrain %dx%d at %.1f m, relief %dx%d at %.0f m, route %zu m (%.0f ms)", g_near.nx, g_near.nz, g_near.step,
                 g_far.nx, g_far.nz, g_far.step, g_route.size(), t.elapsed() * 1000.0);
    else
        LOG_WARN("mountain: world/export data missing - run world/scripts (design_world.py, build_world_blender.py); the estate loads without it");
    return ok;
}

float mountainHeight(float x, float z, float h) {
    if (g_state <= 0 || !g_enabled) return h;
    if (z < -100.0f && g_far.ok() && z > g_far.z0 && std::abs(x) < g_far.x1()) {
        float fade = sstep(g_far.x1(), g_far.x1() - 800.0f, std::abs(x)) * sstep(g_far.z0, g_far.z0 + 500.0f, z);
        h += g_far.cubic(x, z) * fade;
    }
    if (x > g_near.x0 && x < g_near.x1() && z > g_near.z0 && z < g_near.z1()) {
        float w = g_nearW.bilinear(x, z);
        if (w > 0.0f) h += (g_near.bilinear(x, z) - h) * std::min(w, 1.0f);
    }
    return h;
}

void buildMountain(Ctx& c, SceneNode* root, const MaterialPtr& terrainMat) {
    if (!initMountain()) return;
    Scene& s = c.scene;
    Timer timer;

    // ---------------------------------------------------------------- terrain mesh
    // 24 m chunks; 0.5 m cells near the road (cut and fill creases, ditch edges), 1 m on the
    // hillsides, 2 m further away. Every chunk has skirts on all four sides (its neighbours may
    // have another resolution). Fine chunks switch to a 2 m version beyond 140 m (dithered).
    SceneNode* tn = root->addChild("mountain terrain");
    size_t tris = 0;
    int chunks = 0;
    // edges: sides (west, east, north, south) where the 24 m landscape ring goes on. Phase 10: the border
    // follows that ring's straight edge there; on steep ground the two used to part and let the sky through.
    auto chunkMesh = [&](float cx0, float cz0, float size, float step, unsigned edges) {
        const int n = static_cast<int>(std::lround(size / step));
        const vec3 centre{cx0 + size * 0.5f, 0.0f, cz0 + size * 0.5f};
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        v.reserve(static_cast<size_t>(n + 1) * (n + 1) + 8 * n);
        const float e = std::max(step * 0.5f, 0.25f);
        for (int iz = 0; iz <= n; ++iz)
            for (int ix = 0; ix <= n; ++ix) {
                float x = cx0 + ix * step, z = cz0 + iz * step;
                Vertex q;
                q.position = vec3(x, worldHeight(x, z), z) - centre;
                q.normal = glm::normalize(vec3(worldHeight(x - e, z) - worldHeight(x + e, z), 2.0f * e, worldHeight(x, z - e) - worldHeight(x, z + e)));
                q.uv = {x, -z};
                q.tangent = {1, 0, 0, 1};
                v.push_back(q);
            }
        auto at = [&](int ix, int iz) { return static_cast<uint32_t>(iz * (n + 1) + ix); };
        for (unsigned side = 0; side < 4; ++side) {
            if (!(edges & (1u << side))) continue;
            auto id = [&](int i) { return side == 0 ? at(0, i) : side == 1 ? at(n, i) : side == 2 ? at(i, 0) : at(i, n); };
            const float h0 = v[id(0)].position.y, h1 = v[id(n)].position.y;
            for (int i = 1; i < n; ++i) v[id(i)].position.y = h0 + (h1 - h0) * static_cast<float>(i) / n;
        }
        for (int iz = 0; iz < n; ++iz)
            for (int ix = 0; ix < n; ++ix) {
                uint32_t a = at(ix, iz), b = at(ix + 1, iz), cc = at(ix + 1, iz + 1), d = at(ix, iz + 1);
                // split along the diagonal that follows the surface better (sharper creases)
                float h0 = v[a].position.y, h1 = v[b].position.y, h2 = v[cc].position.y, h3 = v[d].position.y;
                if (std::abs(h0 - h2) <= std::abs(h1 - h3)) idx.insert(idx.end(), {a, d, cc, a, cc, b});
                else idx.insert(idx.end(), {a, d, b, b, d, cc});
            }
        auto skirt = [&](int ax, int az, int bx, int bz) {
            Vertex A = v[at(ax, az)], B = v[at(bx, bz)];
            Vertex A2 = A, B2 = B;
            A2.position.y -= 2.0f;
            B2.position.y -= 2.0f;
            uint32_t base = static_cast<uint32_t>(v.size());
            v.insert(v.end(), {A, B, B2, A2});
            idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3, base, base + 2, base + 1, base, base + 3, base + 2});
        };
        for (int i = 0; i < n; ++i) {
            skirt(i, 0, i + 1, 0);
            skirt(i, n, i + 1, n);
            skirt(0, i, 0, i + 1);
            skirt(n, i, n, i + 1);
        }
        tris += idx.size() / 3;
        auto m = std::make_shared<Mesh>();
        m->upload(v, idx);
        return m;
    };
    const float CH = g_region.cell;
    float bx0 = 1e9f, bz0 = 1e9f, bx1 = -1e9f, bz1 = -1e9f;   // bounds of the region (the physics field)
    for (int iz = 0; iz < g_region.nz; ++iz)
        for (int ix = 0; ix < g_region.nx; ++ix) {
            if (!g_region.at(ix, iz)) continue;
            const float cx0 = g_region.x0 + ix * CH, cz0 = g_region.z0 + iz * CH;
            bx0 = std::min(bx0, cx0); bz0 = std::min(bz0, cz0); bx1 = std::max(bx1, cx0 + CH); bz1 = std::max(bz1, cz0 + CH);
            float d = routeDistance({cx0 + CH * 0.5f, cz0 + CH * 0.5f}) - CH * 0.71f;   // to the nearest point of the chunk (approx.)
            float step = d < 14.0f ? 0.5f : d < 70.0f ? 1.0f : 2.0f;
            unsigned edges = 0;
            const int ddx[4] = {-1, 1, 0, 0}, ddz[4] = {0, 0, -1, 1};
            for (unsigned k = 0; k < 4; ++k)
                if (!g_region.at(ix + ddx[k], iz + ddz[k]) &&
                    std::max(std::abs(cx0 + CH * (0.5f + ddx[k])), std::abs(cz0 + CH * (0.5f + ddz[k]))) > 408.0f) edges |= 1u << k;
            SceneNode* node = tn->addChild("chunk");
            node->transform.position = {cx0 + CH * 0.5f, 0.0f, cz0 + CH * 0.5f};
            if (step < 2.0f) {
                SceneNode* fine = node->addChild("lod0");
                fine->lodMin = 0.0f;
                fine->lodMax = step < 1.0f ? 140.0f : 220.0f;
                fine->addMesh(chunkMesh(cx0, cz0, CH, step, edges), terrainMat);
                SceneNode* coarse = node->addChild("lod1");
                coarse->lodMin = fine->lodMax;
                coarse->lodMax = 1e9f;
                coarse->addMesh(chunkMesh(cx0, cz0, CH, 2.0f, edges), terrainMat);
            } else {
                node->addMesh(chunkMesh(cx0, cz0, CH, step, edges), terrainMat);
            }
            ++chunks;
        }
    LOG_INFO("mountain terrain: %d chunks, %.0fk triangles (all levels)", chunks, tris / 1000.0);

    // ---------------------------------------------------------------- road materials
    const std::string as = "textures/asphalt_01/asphalt_01_";
    auto asphalt = std::make_shared<Material>();
    asphalt->name = "SV8 asphalt";
    asphalt->albedoMap = c.mf.t(as + "diffuse_4k.jpg", TexUsage::Color);
    asphalt->normalMap = c.mf.t(as + "nor_gl_4k.jpg", TexUsage::Normal);
    asphalt->roughnessMap = c.mf.t(as + "rough_4k.jpg", TexUsage::Single);
    asphalt->baseColor = glm::vec4(0.69f, 0.76f, 0.83f, 1.0f);
    asphalt->roughness = 0.96f;
    asphalt->normalScale = 0.8f;
    asphalt->uvScale = vec2(1.0f / 2.6f);
    asphalt->shading = ShadingModel::Road;
    auto paint = [&](const char* name, vec3 col, float layer) {
        auto m = std::make_shared<Material>(*asphalt);
        m->name = name;
        m->albedoMap = nullptr;
        m->baseColor = glm::vec4(col, 1.0f);
        m->roughness = 0.62f;
        m->normalScale = 0.45f;
        m->layer = layer;
        return m;
    };
    auto lineWhite = paint("SV8 road paint (white)", vec3(0.80f, 0.80f, 0.77f), 1.0f);
    auto lineYellow = paint("SV8 road paint (yellow)", vec3(0.78f, 0.50f, 0.07f), 2.0f);
    auto concrete = c.mf.polyHaven("concrete_wall_008", 2.0f);
    concrete->name = "SV8 concrete";
    concrete->baseColor = glm::vec4(0.44f, 0.44f, 0.41f, 1.0f);   // Phase 9: old, damp concrete
    concrete->macroVariation = 0.9f;
    auto wall = c.mf.polyHaven("concrete_wall_008", 3.0f);
    wall->name = "SV8 retaining wall";
    wall->baseColor = glm::vec4(0.50f, 0.50f, 0.465f, 1.0f);
    wall->macroVariation = 0.8f;
    wall->layer = 3.0f;   // weathering streaks and moss towards the ground (pbr.frag)
    // Phase 8.3: weathered white paint, not a fresh gloss white: the beams and posts glowed
    // in the sun (albedo 0.66 plus a clear coat) and read as flat white strips
    auto rail = c.mf.plain("SV8 guardrail (white paint)", vec3(0.40f, 0.41f, 0.40f), 0.50f);   // Phase 10: greyed by the weather (rust and algae: pbr.frag)
    rail->layer = 4.0f;
    rail->clearcoat = 0.12f;
    rail->doubleSided = true;   // the rounded end pieces show their back
    rail->clearcoatRoughness = 0.3f;
    auto post = c.mf.plain("SV8 guardrail post", vec3(0.36f, 0.37f, 0.36f), 0.55f);
    post->layer = 4.0f;
    // Phase 10: the bridge over the bay: grey steel lamps that burn with the estate's street lights, and the water
    auto lampPost = c.mf.plain("SV10 bridge steel", vec3(0.17f, 0.185f, 0.19f), 0.48f);
    lampPost->macroVariation = 0.4f;
    auto lampLens = c.mf.plain("SV10 bridge lamp lens", vec3(0.85f), 0.3f);
    lampLens->emissive = vec3(1.0f, 0.80f, 0.55f);
    lampLens->emissiveIntensity = 34.0f;
    lampLens->lightGroup = c.v.groupStreet;
    auto joint = c.mf.plain("SV10 expansion joint", vec3(0.03f), 0.45f);
    auto bay = std::make_shared<Material>(*c.m.water);
    bay->name = "SV10 bay";
    bay->shading = ShadingModel::Sea;
    bay->waterLevel = kBay.w;
    bay->caustics = 0.0f;
    bay->waterAbsorption = vec3(0.55f, 0.24f, 0.21f);   // peaty, cold water: green-grey
    bay->waterScatter = vec3(0.012f, 0.030f, 0.032f);
    bay->waterGlowGroup = -1;
    bay->waterGlow = vec3(0.0f);
    auto reflector = c.mf.plain("SV8 reflector", vec3(0.95f, 0.45f, 0.04f), 0.25f);
    for (auto& [k, m] : std::initializer_list<std::pair<const char*, MaterialPtr>>{
             {"SV8_Asphalt", asphalt}, {"SV8_LineWhite", lineWhite}, {"SV8_LineYellow", lineYellow}, {"SV8_Concrete", concrete},
             {"SV8_RetainingWall", wall}, {"SV8_Guardrail", rail}, {"SV8_GuardrailPost", post}, {"SV8_Reflector", reflector},
             {"SV10_LampPost", lampPost}, {"SV10_LampLens", lampLens}, {"SV10_Joint", joint}, {"SV10_Bay", bay}})
        c.library[k] = m;

    // texture sets the terrain and road shading sample besides their material's maps (pbr.frag)
    s.globalTextures = {{25, c.mf.t(as + "displacement_4k.jpg", TexUsage::Single)},
                        {30, asphalt->albedoMap},
                        {31, c.mf.t("../world/export/ground_site.png", TexUsage::Color)},      // world/scripts/p9/build_ground.py
                        {23, c.mf.t("textures/aerial_asphalt_01/aerial_asphalt_01_diffuse_4k.jpg", TexUsage::Color)}};   // road macro layer

    {   // Phase 9: the ground's scans as two arrays (shaders/common/ground.glsl)
        std::vector<TexturePtr> ah, n;
        for (int i = 0; i < 6; ++i) {
            ah.push_back(c.mf.t("textures/p9_ground/" + std::to_string(i) + "_ah.png", TexUsage::Color));
            n.push_back(c.mf.t("textures/p9_ground/" + std::to_string(i) + "_n.jpg", TexUsage::Normal));
        }
        s.textureArrays = {{26, std::move(ah)}, {27, std::move(n)}};
    }

    // ---------------------------------------------------------------- road model
    if (auto model = c.load("../world/export/road.glb", c.v.groupStreet)) {
        SceneNode* rn = root->addChild("mountain road (MRoadGen)");
        rn->addChild(std::move(model));
    } else {
        LOG_WARN("mountain: road.glb did not load");
    }

    // ---------------------------------------------------------------- collision
    auto readSoup = [&](const char* file, std::vector<vec3>& out) {
        FILE* f = std::fopen((exportDir() + file).c_str(), "rb");
        if (!f) return;
        uint32_t n = 0;
        if (std::fread(&n, 4, 1, f) == 1 && n > 0 && n < 4000000) {
            out.resize(static_cast<size_t>(n) * 3);
            if (std::fread(out.data(), sizeof(vec3), out.size(), f) != out.size()) out.clear();
        }
        std::fclose(f);
    };
    readSoup("road_collision.bin", s.collisionTriangles);
    readSoup("road_barriers.bin", s.barrierTriangles);   // Phase 8.3 (older exports keep them in the surface soup)
    // 0.5 m physics height field over the region's bounds (a square: Jolt's height fields are;
    // 2 samples a little past the south edge, half a cell into the holes of the estate and
    // landscape fields; an even count for Jolt's 2 x 2 blocks)
    if (bx1 > bx0) {
        float n = std::ceil(std::max(bx1 - bx0, bz1 - bz0) / 0.5f) + 2.0f;
        n += std::fmod(n, 2.0f);
        s.fineTerrain = glm::vec4(bx0, bz0, 0.5f, n);
    }
    LOG_INFO("mountain road: %zu surface + %zu barrier collision triangles; built in %.2f s", s.collisionTriangles.size() / 3,
             s.barrierTriangles.size() / 3, timer.elapsed());
    placeSign(c);
    placeVillage(c);
    plantForest(c);
}

} // namespace sv::villa
