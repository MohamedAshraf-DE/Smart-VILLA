// Site: terrain, terrace + pool, entrance court, driveway, landscaping, outdoor
// furniture, exterior lighting. Every planted or placed object has a reason to be where
// it is: framing the entrance, edging the terrace, screening the boundary, shading the
// lawn - nothing stands alone in the open.
#include "showcase/VillaInternal.h"

#include <algorithm>
#include <cmath>

namespace sv::villa {

namespace {

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Ground outside the paved areas: 15 cm below the paving around the house, falling to
// -0.6 m south of the terrace (the garden is lower; steps lead down), with a gentle
// undulation away from the building and a low berm along the boundary hedges.
float terrain(float x, float z) {
    float h = -0.15f - 0.45f * smoothstep(19.2f, 23.0f, z);
    float away = smoothstep(3.0f, 9.0f, std::max({TX0 - x, x - (GX1 + 1.0f), z - TZ1, -14.0f - z, 0.0f}));
    h += away * (0.10f * std::sin(0.23f * x + 0.7f) * std::sin(0.19f * z + 0.3f) + 0.05f * std::sin(0.51f * x - 0.37f * z));
    float edge = std::max({std::abs(x) - 21.0f, z - 33.0f, -26.0f - z});
    h += 0.5f * smoothstep(0.0f, 3.0f, edge);
    return h;
}

bool inPlatform(float x, float z) { return x > TX0 - 1e-3f && x < TX1 + 1e-3f && z > TZ0 - 1e-3f && z < TZ1 + 1e-3f; }

void bollard(Ctx& c, Arch& a, vec2 p) {
    float g = c.scene.terrainHeight(p.x, p.y);
    a.of(c.m.blackMetal).addCylinder({p.x, g - 0.05f, p.y}, 0.05f, 0.75f, 20, true);
    a.of(c.m.ledExterior).addCylinder({p.x, g + 0.56f, p.y}, 0.051f, 0.1f, 20, false);
    c.point("bollard", {p.x, g + 0.6f, p.y}, 2700.0f, 0.18f, 3.5f, c.v.groupExterior);
}

} // namespace

void buildSite(Ctx& c, SceneNode* root) {
    Mats& m = c.m;
    Scene& s = c.scene;
    s.terrainHeight = terrain;
    Arch a(s, &c.v.proceduralTriangles);
    const int gE = c.v.groupExterior, gP = c.v.groupPool;

    // ======================================================= terrain (height field)
    {
        MeshBuilder& g = a.of(m.grass);
        const float step = 1.2f, x0 = -60.0f, z0 = -60.0f;
        for (int iz = 0; iz < 108; ++iz)
            for (int ix = 0; ix < 100; ++ix) {
                float xa = x0 + ix * step, xb = xa + step, za = z0 + iz * step, zb = za + step;
                if (inPlatform(xa + step * 0.5f, za + step * 0.5f)) continue;   // hole under the terrace / pool
                g.addQuad({xa, terrain(xa, zb), zb}, {xb, terrain(xb, zb), zb}, {xb, terrain(xb, za), za}, {xa, terrain(xa, za), za},
                          {xa, -zb}, {xb, -zb}, {xb, -za}, {xa, -za});
            }
    }

    // ======================================================= terrace platform + pool
    // travertine on the 1.2 x 0.6 grid; the pool and every edge fall exactly on joints
    const vec2 ts{1.2f, 0.6f};
    a.tileFloor(m.deck, m.deckGrout, TX0, TX1, Z1, PZ0, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 21);
    a.tileFloor(m.deck, m.deckGrout, TX0, PX0, PZ0, PZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 22);
    a.tileFloor(m.deck, m.deckGrout, PX1, TX1, PZ0, PZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 23);
    a.tileFloor(m.deck, m.deckGrout, TX0, TX1, PZ1, TZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 24);
    // retaining walls (white render) with an overhanging coping and a recessed LED line
    auto retaining = [&](vec3 lo, vec3 hi, vec3 outward) {
        a.box(m.render, lo, {hi.x, -0.05f, hi.z}, arch::Collide);
        vec3 o = outward * 0.04f;
        a.box(m.deck, {std::min(lo.x, lo.x + o.x), -0.05f, std::min(lo.z, lo.z + o.z)},
              {std::max(hi.x, hi.x + o.x), -0.0f, std::max(hi.z, hi.z + o.z)});
        vec3 l0 = lo, l1 = hi;
        if (outward.x > 0) { l0.x = hi.x; l1.x = hi.x + 0.01f; }
        if (outward.x < 0) { l1.x = lo.x; l0.x = lo.x - 0.01f; }
        if (outward.z > 0) { l0.z = hi.z; l1.z = hi.z + 0.01f; }
        if (outward.z < 0) { l1.z = lo.z; l0.z = lo.z - 0.01f; }
        l0.y = -0.085f; l1.y = -0.07f;
        a.box(m.ledExterior, l0, l1);
    };
    retaining({TX0 - 0.25f, -1.2f, TZ0 - 0.25f}, {TX0, 0.0f, TZ1 + 0.25f}, {-1, 0, 0});
    retaining({TX1, -1.2f, TZ0 - 0.25f}, {TX1 + 0.25f, 0.0f, TZ1 + 0.25f}, {1, 0, 0});
    retaining({TX0, -1.2f, TZ1}, {4.8f, 0.0f, TZ1 + 0.25f}, {0, 0, 1});
    retaining({10.8f, -1.2f, TZ1}, {TX1, 0.0f, TZ1 + 0.25f}, {0, 0, 1});
    retaining({TX0, -1.2f, TZ0 - 0.25f}, {X0, 0.0f, TZ0}, {0, 0, -1});
    retaining({X1, -1.2f, TZ0 - 0.25f}, {TX1, 0.0f, TZ0}, {0, 0, -1});
    // floating steps down to the garden (ref. 1): travertine slabs on a set-back plinth,
    // LED under each nosing
    for (int k = 1; k <= 3; ++k) {
        float top = -0.15f * k, za = TZ1 + 0.6f * (k - 1), zb = TZ1 + 0.6f * k;
        a.box(m.deck, {4.8f, top - 0.07f, za}, {10.8f, top, zb}, arch::Walk);
        a.box(m.render, {4.88f, -1.2f, za}, {10.72f, top - 0.07f, zb - 0.1f});
        a.box(m.ledExterior, {4.9f, top - 0.075f, zb - 0.12f}, {10.7f, top - 0.07f, zb - 0.1f});
    }

    // pool: mosaic shell, submerged corner steps, water surface, underwater lights
    a.box(m.poolTile, {PX0, POOL_FLOOR - 0.15f, PZ0}, {PX1, POOL_FLOOR, PZ1}, arch::None, MeshBuilder::PosY);
    a.box(m.poolTile, {PX0 - 0.25f, POOL_FLOOR - 0.15f, PZ0 - 0.25f}, {PX1 + 0.25f, -0.03f, PZ0}, arch::None, MeshBuilder::PosZ);
    a.box(m.poolTile, {PX0 - 0.25f, POOL_FLOOR - 0.15f, PZ1}, {PX1 + 0.25f, -0.03f, PZ1 + 0.25f}, arch::None, MeshBuilder::NegZ);
    a.box(m.poolTile, {PX0 - 0.25f, POOL_FLOOR - 0.15f, PZ0}, {PX0, -0.03f, PZ1}, arch::None, MeshBuilder::PosX);
    a.box(m.poolTile, {PX1, POOL_FLOOR - 0.15f, PZ0}, {PX1 + 0.25f, -0.03f, PZ1}, arch::None, MeshBuilder::NegX);
    for (int k = 0; k < 3; ++k) {
        float top = -0.45f - 0.37f * k, w = 1.2f - 0.4f * k;
        a.box(m.poolTile, {PX1 - w, POOL_FLOOR, PZ0}, {PX1, top, PZ1});
    }
    a.box(m.water, {PX0, WATER - 0.01f, PZ0}, {PX1, WATER, PZ1}, arch::None, MeshBuilder::PosY);
    a.collider("pool", {PX0, -2.0f, PZ0}, {PX1, 0.35f, PZ1});
    for (float x : {-6.0f, -2.4f, 1.2f}) {
        a.box(m.ledPool, {x - 0.1f, -0.66f, PZ0}, {x + 0.1f, -0.54f, PZ0 + 0.01f});
        c.spot("pool light", {x, -0.6f, PZ0 + 0.05f}, {0.0f, -0.35f, 1.0f}, 6000.0f, 3.0f, 30.0f, 70.0f, 7.0f, gP);
    }

    // ======================================================= north: entrance court + driveway
    auto paved = [&](const MaterialPtr& mat, float x0, float x1, float z0, float z1, vec2 tile, vec2 origin, unsigned seed) {
        a.box(m.concrete, {x0, -0.6f, z0}, {x1, -0.05f, z1}, arch::None, MeshBuilder::All & ~MeshBuilder::PosY);
        a.tileFloor(mat, m.deckGrout, x0, x1, z0, z1, 0.0f, tile, 0.006f, origin, 0.03f, true, seed);
    };
    paved(m.deck, -4.2f, 3.0f, -9.6f, Z0, ts, kPaveOrigin, 31);                                 // entrance court
    paved(m.driveway, 3.0f, GX1, -14.4f, Z0, {2.4f, 1.2f}, {3.0f, -6.0f}, 32);                 // forecourt
    paved(m.driveway, 10.6f, GX1, -45.0f, -14.4f, {2.4f, 1.2f}, {3.0f, -6.0f}, 33);            // driveway
    // gravel garden bed north of the living room with boulders and a multi-stem tree
    a.box(m.gravel, {-12.0f, -0.2f, -11.0f}, {-4.2f, -0.06f, Z0}, arch::None, MeshBuilder::PosY);
    a.box(m.render, {-12.0f, -0.6f, -11.2f}, {-4.2f, -0.03f, -11.0f});
    a.box(m.render, {-12.2f, -0.6f, -11.2f}, {-12.0f, -0.03f, Z0});
    for (vec2 p : {vec2(-4.6f, -9.9f), vec2(-0.7f, -10.0f), vec2(2.6f, -10.0f), vec2(9.9f, -14.9f), vec2(16.9f, -14.9f),
                   vec2(4.4f, 19.9f), vec2(11.2f, 19.9f), vec2(-12.6f, 12.0f)})
        bollard(c, a, p);

    // ======================================================= exterior lighting on the house
    // up / down wall lights on the cedar piers (ref. 1)
    auto wallLight = [&](float x, float y, float zFace, float zDir) {
        a.box(m.blackMetal, {x - 0.04f, y - 0.1f, std::min(zFace, zFace + zDir * 0.09f)}, {x + 0.04f, y + 0.1f, std::max(zFace, zFace + zDir * 0.09f)});
        vec3 p{x, y, zFace + zDir * 0.07f};
        c.spot("wall light up", p + vec3(0, 0.1f, 0), {0.0f, 1.0f, zDir * 0.04f}, 2700.0f, 1.2f, 6.0f, 18.0f, 4.0f, gE);
        c.spot("wall light down", p - vec3(0, 0.1f, 0), {0.0f, -1.0f, zDir * 0.04f}, 2700.0f, 1.2f, 6.0f, 18.0f, 4.0f, gE);
    };
    for (float x : {-10.6f, -3.0f, 1.3f, 9.6f}) {
        wallLight(x, 2.1f, Z1 + 0.04f, +1);
        wallLight(x, F1 + 1.8f, Z1 + 0.04f, +1);
    }
    wallLight(6.0f, F1 + 1.8f, Z1 + 0.04f, +1);
    wallLight(-2.6f, 2.1f, Z0, -1);
    wallLight(10.6f, 2.1f, GZ0, -1);
    wallLight(15.9f, 2.1f, GZ0, -1);
    // soffit downlights under the cantilevers
    for (float x = -9.5f; x < 9.6f; x += 2.7f) {
        c.downlight(a, {x, C1 - 0.2f, CANT - 0.9f}, m.downLensExt);
        bool sh = std::abs(x - 4.0f) < 0.5f || std::abs(x + 6.8f) < 0.5f;
        c.spot("soffit", {x, C1 - 0.23f, CANT - 0.9f}, {0, -1, 0}, 2700.0f, 2.2f, 20.0f, 45.0f, 7.0f, gE, sh);
    }
    for (float x = -2.0f; x < 9.6f; x += 2.8f) {
        c.downlight(a, {x, C2 - 0.2f, CANT - 0.9f}, m.downLensExt);
        c.spot("roof soffit", {x, C2 - 0.23f, CANT - 0.9f}, {0, -1, 0}, 2700.0f, 1.4f, 20.0f, 45.0f, 6.0f, gE);
    }
    for (float x : {-1.9f, 0.3f}) {
        c.downlight(a, {x, C1 - 0.2f, -7.2f}, m.downLensExt);
        c.spot("entrance canopy", {x, C1 - 0.23f, -7.2f}, {0, -1, 0}, 2700.0f, 2.0f, 20.0f, 45.0f, 7.0f, gE, x < 0.0f);
    }

    a.flush(root);

    // ======================================================= planting
    const std::vector<float> treeBands{0.0f, 11.0f, 28.0f, 1e9f};   // LOD0 428k tris only up close
    auto tree = [&](const char* id, vec3 p, float yaw, float scale, bool uplight) {
        std::string b = std::string("models/") + id + "_lod/" + id + "_lod";
        p.y = terrain(p.x, p.z) - 0.02f;
        c.placeLod({b + "0.glb", b + "1.glb", b + "2.glb"}, treeBands, p, yaw, scale, "tree");
        s.colliders.push_back({"tree trunk", AABB{{p.x - 0.3f, p.y, p.z - 0.3f}, {p.x + 0.3f, p.y + 3.0f, p.z + 0.3f}}});
        if (uplight) c.spot("tree uplight", {p.x + 0.8f, p.y + 0.15f, p.z + 0.8f}, {-0.25f, 1.0f, -0.25f}, 3000.0f, 2.5f, 20.0f, 40.0f, 9.0f, gE);
    };
    tree("island_tree_01", {-17.5f, 0, 25.0f}, 30.0f, 1.25f, true);      // shade over the lower lawn (west)
    tree("island_tree_02", {18.5f, 0, 23.5f}, 200.0f, 1.3f, true);       // balances it on the east
    tree("island_tree_02", {-17.5f, 0, 6.0f}, 110.0f, 1.15f, false);     // screens the west boundary
    tree("island_tree_01", {19.5f, 0, 8.0f}, 250.0f, 1.1f, false);       // between terrace and garage side
    tree("tree_small_02", {-8.2f, 0, -8.6f}, 60.0f, 1.0f, true);         // multi-stem tree in the entrance gravel bed
    tree("tree_small_02", {19.0f, 0, -12.0f}, 160.0f, 1.0f, false);      // frames the driveway
    tree("tree_small_02", {-19.0f, 0, -14.0f}, 300.0f, 1.1f, false);
    // groves along the boundary: the garden reads as an established, enclosed plot
    struct T { const char* id; float x, z, yaw, s; };
    for (const T& t : {T{"island_tree_01", -20.0f, -24.0f, 10, 1.3f}, T{"island_tree_02", -20.5f, -3.0f, 140, 1.2f},
                       T{"island_tree_01", -20.0f, 15.0f, 230, 1.35f}, T{"tree_small_02", -19.5f, 31.0f, 80, 1.2f},
                       T{"island_tree_02", -9.0f, 31.5f, 300, 1.25f}, T{"island_tree_01", 1.0f, 31.0f, 45, 1.4f},
                       T{"tree_small_02", 9.0f, 31.5f, 170, 1.15f}, T{"island_tree_01", 20.0f, 32.0f, 260, 1.3f},
                       T{"island_tree_02", 20.5f, 13.0f, 20, 1.2f}, T{"tree_small_02", 20.0f, -2.0f, 110, 1.1f},
                       T{"island_tree_01", 21.0f, -30.0f, 330, 1.25f}, T{"island_tree_02", -8.0f, -33.0f, 200, 1.2f},
                       T{"tree_small_02", 2.0f, -32.0f, 20, 1.1f}})
        tree(t.id, {t.x, 0, t.z}, t.yaw, t.s, false);
    for (auto [p, yaw, sc] : {std::tuple{vec2(-6.0f, -7.3f), 40.0f, 1.0f}, std::tuple{vec2(-10.6f, -9.6f), 120.0f, 0.8f},
                              std::tuple{vec2(-5.2f, -10.2f), 200.0f, 0.6f}}) {
        c.place("models/boulder_01_lod/boulder_01_lod0.glb", {p.x, -0.32f * sc, p.y}, yaw, sc, true, -1, "landscape");
    }

    // clipped hedges: along the south edge of the terrace (low, lets the view through),
    // around the entrance gravel bed, and tall on the site boundary
    auto hedge = [&](vec3 p, float yaw, vec3 scale, bool lods) {
        SceneNode* n;
        if (lods) {
            n = c.placeLod({"models/authored/hedge_block.glb", "models/authored/hedge_block_lod1.glb", "models/authored/hedge_block_lod2.glb"},
                           {0.0f, 6.0f, 22.0f, 1e9f}, p, yaw, 1.0f, "hedge");
        } else {
            n = c.place("models/authored/hedge_block.glb", p, yaw, 1.0f, false, -1, "hedge");
        }
        if (n) n->transform.scale = scale;
    };
    for (float x = -11.0f; x < 4.4f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, 20.0f) - 0.05f, 20.05f}, 0.0f, {1.0f, 0.6f, 0.8f}, true);
    for (float x = -11.0f; x < -4.6f; x += 2.0f) hedge({x + 1.0f, -0.12f, -10.6f}, 0.0f, {1.0f, 0.7f, 0.7f}, true);
    for (float z = -36.0f; z < 34.0f; z += 2.0f) {
        hedge({-23.5f, terrain(-23.5f, z + 1.0f) - 0.05f, z + 1.0f}, 90.0f, {1.0f, 1.5f, 1.0f}, true);
        if (z < -16.0f) continue;   // driveway entrance gap on the east boundary handled by the gate posts
        hedge({23.5f, terrain(23.5f, z + 1.0f) - 0.05f, z + 1.0f}, 90.0f, {1.0f, 1.5f, 1.0f}, true);
    }
    for (float x = -22.0f; x < 23.0f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, 35.0f) - 0.05f, 35.0f}, 0.0f, {1.0f, 1.5f, 1.0f}, true);
    for (float x = -22.0f; x < 9.5f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, -37.0f) - 0.05f, -37.0f}, 0.0f, {1.0f, 1.5f, 1.0f}, true);
    // topiary planters flank the entrance door and the balcony; troughs edge the balcony
    for (vec3 p : {vec3(-2.85f, 0.0f, -6.55f), vec3(1.55f, 0.0f, -6.55f), vec3(-2.3f, F1, 7.65f), vec3(0.4f, F1, 7.65f)})
        c.place("models/authored/topiary_ball_planter.glb", p, 0.0f, 1.0f, true, -1, "plant");
    c.place("models/authored/planter_trough.glb", {9.0f, F1, 7.95f}, 0.0f, 1.0f, true, -1, "plant");
    c.place("models/authored/planter_trough.glb", {-10.4f, 0.0f, 7.9f}, 90.0f, 1.0f, true, -1, "plant");
    c.place("models/authored/planter_trough.glb", {11.5f, 0.0f, 9.8f}, 90.0f, 1.0f, true, -1, "plant");

    // ======================================================= outdoor furniture
    // lounge under the canopy outside the living room
    c.place("models/authored/outdoor_sofa.glb", {-6.8f, 0.0f, 6.65f}, 0.0f, 1.0f, true);
    c.place("models/authored/outdoor_coffee_table.glb", {-6.8f, 0.0f, 7.85f}, 0.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {-8.85f, 0.0f, 7.95f}, 65.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {-4.75f, 0.0f, 7.95f}, -65.0f, 1.0f, true);
    c.place("models/wooden_bowl_01/wooden_bowl_01.gltf", {-6.6f, 0.38f, 7.85f}, 0.0f, 1.0f, false, -1, "decor");
    // dining outside the kitchen sliders
    c.place("models/authored/outdoor_dining_table.glb", {5.4f, 0.0f, 9.9f}, 0.0f, 1.0f, true);
    for (float x : {4.6f, 5.4f, 6.2f}) {
        c.place("models/authored/outdoor_dining_chair.glb", {x, 0.0f, 9.15f}, 0.0f, 1.0f, false);
        c.place("models/authored/outdoor_dining_chair.glb", {x, 0.0f, 10.65f}, 180.0f, 1.0f, false);
    }
    c.place("models/GlassVaseFlowers/GlassVaseFlowers.glb", {5.4f, 0.75f, 9.9f}, 0.0f, 1.6f, false, -1, "decor");
    // sun loungers along the pool, facing the water and the west sun
    for (float z : {13.4f, 14.8f, 16.2f}) c.place("models/authored/sun_lounger.glb", {6.0f, 0.0f, z}, -90.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {6.6f, 0.0f, 14.1f}, 0.0f, 0.8f, false);
    c.place("models/authored/side_table.glb", {6.6f, 0.0f, 15.5f}, 0.0f, 0.8f, false);
    // balcony lounge (master bedroom / bedroom 2)
    c.place("models/authored/outdoor_armchair.glb", {6.75f, F1, 7.2f}, 90.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {9.05f, F1, 7.2f}, -90.0f, 1.0f, true);
    c.place("models/authored/outdoor_coffee_table.glb", {7.9f, F1, 7.2f}, 90.0f, 0.8f, true);

    // ======================================================= car on the forecourt
    c.place("models/CarConcept/CarConcept.glb", {13.25f, 0.16f, -10.6f}, 0.0f, 1.0f, true, -1, "vehicle");
}

} // namespace sv::villa
