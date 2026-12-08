// Site: terrain, terrace + pool, entrance court, driveway, landscaping, outdoor
// furniture, exterior lighting. Every planted or placed object has a reason to be where
// it is: framing the entrance, edging the terrace, screening the boundary, shading the
// lawn - nothing stands alone in the open.
#include "showcase/VillaInternal.h"

#include "core/Log.h"

#include <functional>

#include <algorithm>
#include <cmath>

namespace sv::villa {

namespace {

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Ground outside the paved areas: 15 cm below the paving around the house, falling to
// -1.0 m south of the terrace (the garden is lower; steps lead down, and the drop lets the
// pool's vanishing edge meet the sky and the far trees instead of the lawn), with a gentle
// undulation away from the building and a low berm along the boundary hedges.
float terrainEstate(float x, float z) {
    float h = -0.15f - 0.85f * smoothstep(19.2f, 24.0f, z);
    float away = smoothstep(3.0f, 9.0f, std::max({TX0 - x, x - (GX1 + 1.0f), z - TZ1, -14.0f - z, 0.0f}));
    h += away * (0.10f * std::sin(0.23f * x + 0.7f) * std::sin(0.19f * z + 0.3f) + 0.05f * std::sin(0.51f * x - 0.37f * z));
    float edge = std::max({std::abs(x) - 21.0f, z - 33.0f, -26.0f - z});
    h += 0.5f * smoothstep(0.0f, 3.0f, edge);
    return h;
}

// Phase 5: the estate is part of one world height function (VillaWorld.cpp)
float terrain(float x, float z) { return worldHeight(x, z); }

float hash2(float x, float z) {   // deterministic 0..1 (layout jitter, reproducible)
    float h = std::sin(x * 127.1f + z * 311.7f) * 43758.5453f;
    return h - std::floor(h);
}

bool inPlatform(float x, float z) { return x > TX0 - 1e-3f && x < TX1 + 1e-3f && z > TZ0 - 1e-3f && z < TZ1 + 1e-3f; }

void bollard(Ctx& c, Arch& a, vec2 p) {
    float g = c.scene.terrainHeight(p.x, p.y);
    a.of(c.m.blackMetal).addCylinder({p.x, g - 0.05f, p.y}, 0.05f, 0.75f, 20, true);
    a.of(c.m.ledExterior).addCylinder({p.x, g + 0.56f, p.y}, 0.051f, 0.1f, 20, false);
    c.point("bollard", {p.x, g + 0.6f, p.y}, 2700.0f, 0.18f, 3.5f, c.v.groupExterior);
}

} // namespace

float estateTerrain(float x, float z) { return terrainEstate(x, z); }

void buildSite(Ctx& c, SceneNode* root) {
    initLandscape();
    Mats& m = c.m;
    Scene& s = c.scene;
    s.terrainHeight = terrain;
    Arch a(s, &c.v.proceduralTriangles);
    const int gE = c.v.groupExterior, gP = c.v.groupPool;

    // (terrain meshes: VillaWorld.cpp - one smooth landscape from the lawn to the horizon)

    // ======================================================= terrace platform + pool
    // travertine on the 1.2 x 0.6 grid; the pool and every edge fall exactly on joints
    const vec2 ts{1.2f, 0.6f};
    a.tileFloor(m.deck, m.deckGrout, TX0, TX1, Z1, PZ0, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 21);
    a.tileFloor(m.deck, m.deckGrout, TX0, PX0, PZ0, PZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 22);
    a.tileFloor(m.deck, m.deckGrout, PX1, TX1, PZ0, PZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 23);
    a.tileFloor(m.deck, m.deckGrout, TX0, PX0, PZ1, TZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 24);
    a.tileFloor(m.deck, m.deckGrout, PX1, TX1, PZ1, TZ1, 0.0f, ts, 0.006f, kPaveOrigin, 0.03f, true, 25);
    // retaining walls (white render) with an overhanging coping and a recessed LED line
    auto retaining = [&](vec3 lo, vec3 hi, vec3 outward) {
        const float top = hi.y;
        a.box(m.render, lo, {hi.x, top - 0.05f, hi.z}, arch::Collide);
        vec3 o = outward * 0.04f;
        a.box(m.deck, {std::min(lo.x, lo.x + o.x), top - 0.05f, std::min(lo.z, lo.z + o.z)},
              {std::max(hi.x, hi.x + o.x), top, std::max(hi.z, hi.z + o.z)});
        vec3 l0 = lo, l1 = hi;
        if (outward.x > 0) { l0.x = hi.x; l1.x = hi.x + 0.01f; }
        if (outward.x < 0) { l1.x = lo.x; l0.x = lo.x - 0.01f; }
        if (outward.z > 0) { l0.z = hi.z; l1.z = hi.z + 0.01f; }
        if (outward.z < 0) { l1.z = lo.z; l0.z = lo.z - 0.01f; }
        l0.y = top - 0.085f; l1.y = top - 0.07f;
        a.box(m.ledExterior, l0, l1);
    };
    retaining({TX0 - 0.25f, -1.2f, TZ0 - 0.25f}, {TX0, 0.0f, TZ1 + 0.25f}, {-1, 0, 0});
    retaining({TX1, -1.2f, TZ0 - 0.25f}, {TX1 + 0.25f, 0.0f, TZ1 + 0.25f}, {1, 0, 0});
    retaining({TX0, -1.2f, TZ1}, {PX0, 0.0f, TZ1 + 0.25f}, {0, 0, 1});
    // behind the catch channel the wall stops 25 cm below the deck: from the terrace the
    // sight line over the vanishing edge passes above it
    retaining({PX0, -1.2f, TZ1}, {PX1, -0.25f, TZ1 + 0.25f}, {0, 0, 1});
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

    // pool (Phase 4): 15.6 x 6.0 m, 1.47 m deep, mosaic shell, a full-width bench stair
    // at the east end, and a VANISHING EDGE on the south side: the south wall stops at the
    // water line, a thin sheet spills over its outer face into a catch channel 26 cm lower
    // (re-circulated in a real pool), and the channel's outer wall is below the sight line.
    a.box(m.poolTile, {PX0, POOL_FLOOR - 0.15f, PZ0}, {PX1, POOL_FLOOR, PZ1}, arch::None, MeshBuilder::PosY);
    a.box(m.poolTile, {PX0 - 0.25f, POOL_FLOOR - 0.15f, PZ0 - 0.25f}, {PX1 + 0.25f, -0.03f, PZ0}, arch::None, MeshBuilder::PosZ);
    a.box(m.poolTile, {PX0 - 0.25f, POOL_FLOOR - 0.15f, PZ0}, {PX0, -0.03f, PZ1}, arch::None, MeshBuilder::PosX);
    a.box(m.poolTile, {PX1, POOL_FLOOR - 0.15f, PZ0}, {PX1 + 0.25f, -0.03f, PZ1}, arch::None, MeshBuilder::NegX);
    // vanishing-edge wall: inner face, knife-edge top just under the water film, outer face
    a.box(m.poolTile, {PX0, POOL_FLOOR - 0.15f, PZ1}, {PX1, WATER - 0.004f, SPILL},
          arch::None, MeshBuilder::NegZ | MeshBuilder::PosY | MeshBuilder::PosZ);
    // catch channel between the edge wall and the retaining wall
    a.box(m.poolTile, {PX0, CATCH_WATER - 0.3f, SPILL}, {PX1, CATCH_WATER - 0.22f, TZ1}, arch::None, MeshBuilder::PosY);
    a.box(m.poolTile, {PX0 - 0.25f, CATCH_WATER - 0.3f, PZ1}, {PX0, -0.03f, TZ1}, arch::None, MeshBuilder::PosX);
    a.box(m.poolTile, {PX1, CATCH_WATER - 0.3f, PZ1}, {PX1 + 0.25f, -0.03f, TZ1}, arch::None, MeshBuilder::NegX);
    a.box(m.poolTile, {PX0, CATCH_WATER - 0.3f, TZ1}, {PX1, -0.27f, TZ1 + 0.02f}, arch::None, MeshBuilder::NegZ);
    for (int k = 0; k < 3; ++k) {
        float top = -0.45f - 0.37f * k, w = 1.2f - 0.4f * k;
        a.box(m.poolTile, {PX1 - w, POOL_FLOOR, PZ0}, {PX1, top, PZ1});
    }
    // water: the main surface runs 2 cm over the edge wall; the spill sheet is a thin
    // vertical film on the outer face; the channel has its own lower surface
    a.box(m.water, {PX0, WATER - 0.01f, PZ0}, {PX1, WATER, SPILL + 0.005f}, arch::None, MeshBuilder::PosY);
    a.box(m.spill, {PX0, CATCH_WATER, SPILL + 0.004f}, {PX1, WATER - 0.002f, SPILL + 0.012f}, arch::None, MeshBuilder::PosZ);
    a.box(m.water, {PX0, CATCH_WATER - 0.01f, SPILL + 0.012f}, {PX1, CATCH_WATER, TZ1}, arch::None, MeshBuilder::PosY);
    a.collider("pool", {PX0, -2.0f, PZ0}, {PX1, 0.35f, TZ1});
    for (float x : {-9.0f, -5.4f, -1.8f, 1.8f}) {
        a.box(m.ledPool, {x - 0.1f, -0.66f, PZ0}, {x + 0.1f, -0.54f, PZ0 + 0.01f});
        c.spot("pool light", {x, -0.6f, PZ0 + 0.05f}, {0.0f, -0.35f, 1.0f}, 6000.0f, 3.0f, 30.0f, 70.0f, 7.5f, gP);
    }
    // a dim warm LED line under the channel nosing marks the edge at night
    auto edgeLed = std::make_shared<Material>(*m.ledExterior);
    edgeLed->name = "vanishing edge LED";
    edgeLed->emissiveIntensity = 3.0f;
    a.box(edgeLed, {PX0, CATCH_WATER + 0.02f, SPILL + 0.012f}, {PX1, CATCH_WATER + 0.026f, SPILL + 0.014f});

    // ======================================================= north: entrance court + driveway
    auto paved = [&](const MaterialPtr& mat, float x0, float x1, float z0, float z1, vec2 tile, vec2 origin, unsigned seed) {
        a.box(m.concrete, {x0, -0.6f, z0}, {x1, -0.05f, z1}, arch::None, MeshBuilder::All & ~MeshBuilder::PosY);
        a.tileFloor(mat, m.deckGrout, x0, x1, z0, z1, 0.0f, tile, 0.006f, origin, 0.03f, true, seed);
    };
    paved(m.deck, -4.2f, 3.0f, -9.6f, Z0, ts, kPaveOrigin, 31);                                 // entrance court
    paved(m.driveway, 3.0f, GX1, -14.4f, Z0, {2.4f, 1.2f}, {3.0f, -6.0f}, 32);                 // forecourt
    paved(m.driveway, 10.6f, GX1, -42.6f, -14.4f, {2.4f, 1.2f}, {3.0f, -6.0f}, 33);            // driveway, through the gate to the road
    // gravel garden bed north of the living room with boulders and a multi-stem tree
    a.box(m.gravel, {-12.0f, -0.2f, -11.0f}, {-4.2f, -0.06f, Z0}, arch::None, MeshBuilder::PosY);
    a.box(m.render, {-12.0f, -0.6f, -11.2f}, {-4.2f, -0.03f, -11.0f});
    a.box(m.render, {-12.2f, -0.6f, -11.2f}, {-12.0f, -0.03f, Z0});
    for (vec2 p : {vec2(-4.6f, -9.9f), vec2(-0.7f, -10.0f), vec2(2.6f, -10.0f), vec2(9.9f, -14.9f), vec2(16.9f, -14.9f),
                   vec2(11.2f, 19.9f), vec2(-12.6f, 12.0f)})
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
    // Phase 4: BlenderKit olive (Tomasz Czerniak) and birch (Alexander Novgorodtsev) trees
    // with Blender-built LODs (whole leaf islands thinned, survivors enlarged), Poly Haven
    // multi-stem trees, palms in the two terrace beds.
    const std::vector<float> treeBands{0.0f, 10.0f, 22.0f, 55.0f, 1e9f};
    auto tree = [&](const char* id, vec3 p, float yaw, float scale, bool uplight) {
        std::string b = std::string(id).rfind("tree_small", 0) == 0 ? std::string("models/") + id + "_lod/" + id + "_lod"
                                                                     : std::string("models/prepared/") + id + "_lod";
        p.y = terrain(p.x, p.z) - 0.02f;
        c.placeLod({b + "0.glb", b + "1.glb", b + "2.glb", b + "2.glb#far"}, treeBands, p, yaw, scale, "tree");
        s.colliders.push_back({"tree trunk", AABB{{p.x - 0.3f, p.y, p.z - 0.3f}, {p.x + 0.3f, p.y + 3.0f, p.z + 0.3f}}});
        if (uplight) c.spot("tree uplight", {p.x + 0.8f, p.y + 0.15f, p.z + 0.8f}, {-0.25f, 1.0f, -0.25f}, 3000.0f, 2.5f, 20.0f, 40.0f, 9.0f, gE);
    };
    tree("tree_olive", {-17.0f, 0, 25.5f}, 30.0f, 1.0f, true);         // shade over the lower lawn (west)
    tree("tree_olive", {18.0f, 0, 24.0f}, 200.0f, 0.95f, true);         // balances it on the east
    tree("tree_pine", {-18.0f, 0, 6.0f}, 110.0f, 1.0f, false);          // screens the west boundary
    tree("tree_olive", {19.8f, 0, 8.5f}, 250.0f, 0.8f, false);          // between terrace and garage side
    tree("tree_small_02", {-8.2f, 0, -8.6f}, 60.0f, 1.0f, true);       // multi-stem tree in the entrance gravel bed
    tree("tree_small_02", {19.0f, 0, -12.0f}, 160.0f, 1.0f, false);    // frames the driveway
    tree("tree_small_02", {-19.0f, 0, -14.0f}, 300.0f, 1.1f, false);
    // groves along the boundary: the garden reads as an established, enclosed plot
    struct T { const char* id; float x, z, yaw, s; };
    // (pines and multi-stem trees on the boundary, olives as specimens; the south-centre stays open
    // so the view from the house runs over the vanishing edge to the far trees)
    for (const T& t : {T{"tree_small_02", -20.0f, -24.0f, 10, 1.05f}, T{"tree_pine", -20.5f, -3.0f, 140, 1.1f},
                       T{"tree_pine", -20.5f, 15.0f, 230, 1.15f}, T{"tree_small_02", -19.5f, 31.0f, 80, 1.2f},
                       T{"tree_olive", -11.0f, 31.2f, 300, 0.85f}, T{"tree_pine", -4.5f, 33.0f, 45, 1.2f},
                       T{"tree_small_02", 9.0f, 31.5f, 170, 1.15f}, T{"tree_pine", 20.0f, 32.0f, 260, 1.1f},
                       T{"tree_pine", 20.8f, 14.5f, 20, 1.0f}, T{"tree_small_02", 20.0f, -2.0f, 110, 1.1f},
                       T{"tree_small_02", 21.0f, -30.0f, 330, 1.0f}, T{"tree_small_02", -8.0f, -33.0f, 200, 1.0f},
                       T{"tree_small_02", 2.0f, -32.0f, 20, 1.1f}, T{"tree_pine", 3.5f, 33.2f, 75, 1.05f},
                       T{"tree_pine", 14.5f, 32.4f, 160, 1.15f}})
        tree(t.id, {t.x, 0, t.z}, t.yaw, t.s, false);
    for (auto [p, yaw, sc] : {std::tuple{vec2(-6.0f, -7.3f), 40.0f, 1.0f}, std::tuple{vec2(-10.6f, -9.6f), 120.0f, 0.8f},
                              std::tuple{vec2(-5.2f, -10.2f), 200.0f, 0.6f}}) {
        c.place("models/boulder_01_lod/boulder_01_lod0.glb", {p.x, -0.32f * sc, p.y}, yaw, sc, true, -1, "landscape");
    }

    // planting beds: bark mulch raised 4 cm over the lawn, a steel edge, then layered
    // planting - a tall accent (palm), mid-height ornamental grass drifts, agaves and a
    // low flowering edge at the front. Positions follow a designed layout, not a scatter.
    auto bedBox = [&](float x0, float z0, float x1, float z1) {
        Arch b(s, &c.v.proceduralTriangles);
        float y = std::max({terrain(x0, z0), terrain(x1, z0), terrain(x0, z1), terrain(x1, z1)}) + 0.04f;
        b.box(m.soilBed, {x0, y - 0.5f, z0}, {x1, y, z1}, arch::None, MeshBuilder::All & ~MeshBuilder::NegY);
        b.box(m.blackMetal, {x0 - 0.01f, y - 0.3f, z0 - 0.01f}, {x1 + 0.01f, y + 0.015f, z0});
        b.box(m.blackMetal, {x0 - 0.01f, y - 0.3f, z1}, {x1 + 0.01f, y + 0.015f, z1 + 0.01f});
        b.box(m.blackMetal, {x0 - 0.01f, y - 0.3f, z0}, {x0, y + 0.015f, z1});
        b.box(m.blackMetal, {x1, y - 0.3f, z0}, {x1 + 0.01f, y + 0.015f, z1});
        b.flush(root);
        return y;
    };
    auto plant = [&](const char* id, float x, float y, float z, float yaw, float sc, bool collide = false) {
        return c.place(std::string("models/prepared/") + id + ".glb", {x, y, z}, yaw, sc, collide, -1, "plant");
    };
    // west and east of the terrace: palms with molinia drifts and agaves, phlox edging
    for (float side : {-1.0f, 1.0f}) {
        float x0 = side < 0 ? -16.2f : 12.55f, x1 = side < 0 ? -12.55f : 16.2f;
        float y = bedBox(x0, 7.2f, x1, 18.6f);
        float xc = (x0 + x1) * 0.5f, xin = side < 0 ? x1 - 0.7f : x0 + 0.7f, xout = side < 0 ? x0 + 0.8f : x1 - 0.8f;
        plant("tree_palm", xc + side * 0.3f, y, 10.2f, 40.0f, 1.0f, true);
        plant("tree_palm", xc - side * 0.2f, y, 15.9f, 160.0f, 0.88f, true);
        for (float z = 7.9f; z < 18.2f; z += 0.85f) plant("grass_molinia", xout + 0.25f * std::sin(z * 2.1f), y, z, z * 47.0f, 1.0f);
        for (float z : {8.6f, 12.9f, 17.6f}) plant("plant_agave", xin, y, z, z * 31.0f, 1.0f, true);
        for (float z = 8.0f; z < 18.4f; z += 0.65f) plant("plant_phlox", xin + side * 0.05f, y, z + 0.3f, z * 73.0f, 1.0f);
        for (float z : {11.2f, 14.4f}) plant("shrub_green", xc, y, z, z * 23.0f, 0.9f);
    }
    // entrance gravel bed: agaves and grasses among the boulders
    for (auto [x, z, sc] : {std::tuple{-7.0f, -9.2f, 1.0f}, std::tuple{-9.6f, -7.2f, 0.85f}, std::tuple{-11.2f, -8.4f, 0.9f}})
        plant("plant_agave", x, -0.06f, z, x * 40.0f, sc, true);
    for (float x = -11.4f; x < -4.8f; x += 0.75f) plant("grass_molinia", x, -0.06f, -10.45f + 0.15f * std::sin(x * 3.0f), x * 61.0f, 0.9f);
    // layered planting in front of the boundary hedges (south and the two sides)
    for (float x = -20.0f; x < 21.0f; x += 3.2f) {
        bool flower = (static_cast<int>((x + 20.0f) / 3.2f) % 2) == 1;
        float z = 33.4f + 0.3f * std::sin(x);
        plant(flower ? "bush_flowering" : "shrub_green", x, terrain(x, z), z, x * 37.0f, flower ? 0.9f : 1.15f);
    }
    for (float z = -20.0f; z < 31.0f; z += 4.0f) {
        if (std::abs(z - 12.0f) < 9.0f) continue;   // terrace beds already planted there
        plant("shrub_green", -22.0f, terrain(-22.0f, z), z, z * 29.0f, 1.1f);
        if (z > -14.0f) plant("bush_flowering", 22.0f, terrain(22.0f, z + 2.0f), z + 2.0f, z * 41.0f, 0.9f);
    }

    // stepping-stone path from the garden steps across the lawn to the bench under the
    // multi-stem tree (travertine slabs on the 1.2 x 0.6 module, set into the turf)
    {
        Arch p(s, &c.v.proceduralTriangles);
        for (int i = 0; i < 12; ++i) {
            float z = TZ1 + 2.15f + i * 0.85f, x = 7.8f + 0.9f * std::sin(i * 0.35f);
            float y = terrain(x, z) + 0.025f;
            p.box(m.deck, {x - 0.6f, y - 0.08f, z - 0.3f}, {x + 0.6f, y, z + 0.3f});
        }
        p.flush(root);
    }

    // Lawn grass (Phase 6; replaces the Phase 4-5 clump meshes that shrank away at 5-8.5 m and
    // left a visible circle): procedural blades, see shaders/common/grass.glsl. The CPU side
    // builds (1) the turf coverage + ground height map the blades are planted from and that
    // masks them off paths, beds and paving, and (2) one 2 x 2 m tile of 2,304 blades (7 vertices each),
    // instanced over every 2 m cell that holds turf, in three levels of detail by the tile
    // centre's distance: all blades to 12 m, the half with r < 0.5 to 18 m, the fifth with
    // r < 0.2 to 30.5 m. The shader keeps a blade while r < (7 m / d)^2, d >= tile distance
    // - 1.42 m, so no level ever lacks a blade the shader would draw.
    {
        auto onTurf = [&](float x, float z) {
            if (x > TX0 - 0.6f && x < TX1 + 0.6f && z > TZ0 - 0.6f && z < TZ1 + 0.6f) return false;   // terrace + walls
            if (x > 4.4f && x < 11.2f && z < TZ1 + 2.4f) return false;                                // garden steps
            if (std::abs(x - 7.8f - 0.9f * std::sin((z - TZ1 - 2.15f) / 0.85f * 0.35f)) < 0.75f && z > TZ1 + 1.7f && z < TZ1 + 12.0f) return false;   // path
            if ((x < -12.4f && x > -16.4f) || (x > 12.4f && x < 16.4f)) if (z > 7.0f && z < 18.8f) return false;   // beds
            if (z > 32.6f || std::abs(x) > 21.2f) return false;                                       // boundary planting
            if (z < 4.0f) return false;
            return true;
        };
        GrassField& gf = c.scene.grass;
        const float x0 = -22.0f, z0 = 3.4f, cell = 0.1f;
        gf.width = 440;
        gf.depth = 300;
        gf.rect = glm::vec4(x0, z0, 1.0f / (gf.width * cell), 1.0f / (gf.depth * cell));
        gf.map.resize(static_cast<size_t>(gf.width) * gf.depth);
        for (int j = 0; j < gf.depth; ++j)
            for (int i = 0; i < gf.width; ++i) {
                float x = x0 + (i + 0.5f) * cell, z = z0 + (j + 0.5f) * cell;
                float cover = 0.0f;   // 2 x 2 supersampled: soft edges along paths and beds
                for (float dx : {-0.025f, 0.025f})
                    for (float dz : {-0.025f, 0.025f}) cover += onTurf(x + dx, z + dz) ? 0.25f : 0.0f;
                gf.map[static_cast<size_t>(j) * gf.width + i] = glm::vec2(cover, terrain(x, z) - 0.005f);
            }

        // one tile of blades: stratified roots on a 48 x 48 grid (576 / m2), random height / width /
        // facing; r (the thinning threshold) sorted so the sparse LOD is a prefix
        struct Blade { glm::vec2 p; float h, w, face, r; };
        std::vector<Blade> blades;
        const int N = 48;
        const float T = 2.0f;
        for (int j = 0; j < N; ++j)
            for (int i = 0; i < N; ++i) {
                float u = (i + 0.15f + 0.7f * hash2(i * 1.7f, j * 3.1f)) / N, v = (j + 0.15f + 0.7f * hash2(j * 2.3f + 5.0f, i * 0.9f)) / N;
                Blade b;
                b.p = glm::vec2((u - 0.5f) * T, (v - 0.5f) * T);
                b.h = 0.09f * (0.7f + 0.6f * hash2(i * 0.37f + 1.0f, j * 0.71f));
                b.w = 0.0125f * (0.8f + 0.5f * hash2(j * 0.53f + 2.0f, i * 0.29f));
                b.face = 6.2831853f * hash2(i * 0.11f + 7.0f, j * 0.13f + 3.0f);
                b.r = hash2(i * 0.91f + 11.0f, j * 0.77f + 13.0f);
                blades.push_back(b);
            }
        std::sort(blades.begin(), blades.end(), [](const Blade& a, const Blade& b) { return a.r < b.r; });
        auto buildTile = [&](float maxR) {
            std::vector<Vertex> vtx;
            std::vector<uint32_t> idx;
            const float levels[3] = {0.0f, 0.4f, 0.75f};
            for (const Blade& b : blades) {
                if (b.r >= maxR) break;
                uint32_t base = static_cast<uint32_t>(vtx.size());
                auto vert = [&](float level, float s) {
                    Vertex q;
                    // position is only used for the culling bounds (the shader builds the blade):
                    // padded for the lean (<= blade height) and for ground up to 0.5 m above or
                    // below the tile centre on sloped turf
                    q.position = glm::vec3(b.p.x * 1.1f, (level - 0.5f) * 1.2f, b.p.y * 1.1f);
                    q.normal = glm::vec3(b.p.x, b.p.y, 0.0f);   // root (x, z): the shader builds the blade
                    q.uv = glm::vec2(s, level);
                    q.tangent = glm::vec4(b.h, b.w, b.face, b.r);
                    vtx.push_back(q);
                };
                for (float l : levels) { vert(l, 0.0f); vert(l, 1.0f); }
                vert(1.0f, 0.5f);
                for (uint32_t l = 0; l < 2; ++l) {
                    uint32_t a = base + 2 * l;
                    idx.insert(idx.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
                }
                idx.insert(idx.end(), {base + 4, base + 5, base + 6});
            }
            auto mesh = std::make_shared<Mesh>();
            mesh->upload(vtx, idx);
            return mesh;
        };
        auto full = buildTile(2.0f), half = buildTile(0.5f), fifth = buildTile(0.2f);

        auto blade = std::make_shared<Material>();
        blade->name = "lawn blades";
        blade->baseColor = glm::vec4(0.115f, 0.205f, 0.045f, 1.0f);   // irrigated turf (lit tips ~ mean lawn albedo, greener)
        blade->grassBlades = true;
        blade->groundNormal = 0.35f;
        blade->shading = ShadingModel::Foliage;   // back-lit blades glow
        blade->doubleSided = true;
        blade->castShadow = false;
        blade->roughness = 0.5f;

        SceneNode* lawn = root->addChild("lawn blades");
        int tiles = 0;
        for (float cz = z0 + 1.0f; cz < z0 + gf.depth * cell; cz += T)
            for (float cx = x0 + 1.0f; cx < x0 + gf.width * cell; cx += T) {
                int turf = 0;
                for (float dx = -0.9f; dx <= 0.91f; dx += 0.45f)
                    for (float dz = -0.9f; dz <= 0.91f; dz += 0.45f) turf += onTurf(cx + dx, cz + dz);
                if (turf == 0) continue;
                SceneNode* t = lawn->addChild("lawn tile");
                t->transform.position = {cx, terrain(cx, cz), cz};
                t->transform.rotation = arch::yawQuat(90.0f * std::floor(hash2(cx * 0.37f, cz * 0.61f) * 4.0f));
                const struct { const std::shared_ptr<Mesh>* mesh; float from, to; } lods[3] = {{&full, 0.0f, 12.0f}, {&half, 12.0f, 18.0f}, {&fifth, 18.0f, 30.5f}};
                for (const auto& l : lods) {
                    SceneNode* n = t->addChild("blades");
                    n->addMesh(*l.mesh, blade);
                    n->lodMin = l.from;
                    n->lodMax = l.to;
                }
                ++tiles;
            }
        lawn->updateWorld(glm::mat4(1.0f));
        LOG_INFO("lawn grass: %d blade tiles (%d blades each; LODs %d / %d / %d), turf map %dx%d", tiles, static_cast<int>(blades.size()),
                 full->indexCount() / 15, half->indexCount() / 15, fifth->indexCount() / 15, gf.width, gf.depth);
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
    for (float x = -11.0f; x < -4.6f; x += 2.0f) hedge({x + 1.0f, -0.12f, -10.6f}, 0.0f, {1.0f, 0.7f, 0.7f}, true);
    for (float z = -36.0f; z < 34.0f; z += 2.0f) {
        hedge({-23.5f, terrain(-23.5f, z + 1.0f) - 0.05f, z + 1.0f}, 90.0f, {1.0f, 1.5f, 1.0f}, true);
        hedge({23.5f, terrain(23.5f, z + 1.0f) - 0.05f, z + 1.0f}, 90.0f, {1.0f, 1.5f, 1.0f}, true);
    }
    for (float x = -22.0f; x < 23.0f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, 35.0f) - 0.05f, 35.0f}, 0.0f, {1.0f, 1.5f, 1.0f}, true);
    for (float x = -22.0f; x < 9.5f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, -37.0f) - 0.05f, -37.0f}, 0.0f, {1.0f, 1.5f, 1.0f}, true);
    for (float x = 19.6f; x < 22.5f; x += 2.0f) hedge({x + 1.0f, terrain(x + 1.0f, -37.0f) - 0.05f, -37.0f}, 0.0f, {1.0f, 1.5f, 1.0f}, true);   // east of the gates
    // ivy-dense corner blocks close the rows where they meet (no gap at the corners)
    for (vec2 p : {vec2(-23.5f, -37.0f), vec2(23.5f, -37.0f), vec2(-23.5f, 35.0f), vec2(23.5f, 35.0f)})
        hedge({p.x, terrain(p.x, p.y) - 0.05f, p.y}, 0.0f, {1.0f, 1.5f, 1.0f}, true);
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
    // sun loungers east of the pool, facing the water and the west sun
    for (float z : {13.2f, 14.6f, 16.0f, 17.4f}) c.place("models/authored/sun_lounger.glb", {7.3f, 0.0f, z}, -90.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {7.9f, 0.0f, 13.9f}, 0.0f, 0.8f, false);
    c.place("models/authored/side_table.glb", {7.9f, 0.0f, 16.7f}, 0.0f, 0.8f, false);
    // balcony lounge (master bedroom / bedroom 2)
    c.place("models/authored/outdoor_armchair.glb", {6.75f, F1, 7.2f}, 90.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {9.05f, F1, 7.2f}, -90.0f, 1.0f, true);
    c.place("models/authored/outdoor_coffee_table.glb", {7.9f, F1, 7.2f}, 90.0f, 0.8f, true);

    // ======================================================= car on the forecourt
    // Mercedes-AMG GT 63 (BlenderKit, 3D Cars Studio): decimated 432k -> 257k triangles and
    // re-materialed in Blender (graphite metallic paint + clear coat, tinted glass, chrome)
    // Phase 5: drivable (CarController + Jolt vehicle): no static collider, two head-lamp spots
    buildWorld(c, root);

    c.v.carNode = c.place("models/prepared/car_amg_gt.glb", {13.1f, 0.0f, -10.8f}, 180.0f, 1.0f, false, -1, "vehicle");
    if (c.v.carNode) c.v.carNode->dynamic = true;
    for (const char* n : {"car headlight L", "car headlight R"})
        c.spot(n, {13.1f, 0.7f, -13.2f}, {0.0f, -0.09f, -1.0f}, 5600.0f, 60.0f, 9.0f, 24.0f, 45.0f, c.v.groupCar, false);
}

} // namespace sv::villa
