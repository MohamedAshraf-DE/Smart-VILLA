// Interior: procedural millwork (fireplace wall, shelving, oak slats, cove ceiling, kitchen
// cabinetry + island, bathroom cladding, chandelier) + authored furniture + room lighting.
#include "showcase/VillaInternal.h"

#include "audio/Audio.h"
#include "core/Log.h"

#include <algorithm>
#include <cmath>

namespace sv::villa {

namespace {
constexpr float K_WARM = 2900.0f;

// Vertical slats (oak) on felt, along X (axis 0, at z face) or Z (axis 2, at x face).
void slats(Arch& a, const Mats& m, int axis, float a0, float a1, float face, float dir, float y0, float y1) {
    const float pitch = 0.1f, w = 0.045f, d = 0.04f;
    if (axis == 0) a.box(m.felt, {a0, y0, face}, {a1, y1, face + dir * 0.01f});
    else a.box(m.felt, {face, y0, a0}, {face + dir * 0.01f, y1, a1});
    for (float u = a0 + 0.02f; u + w <= a1; u += pitch) {
        unsigned k = static_cast<unsigned>((u + 50.0f) * 100.0f);
        glm::vec2 off(arch::hash01(k, 5) * 3.0f, arch::hash01(k, 6) * 3.0f);
        if (axis == 0) a.boxUV(m.oakSlat, {u, y0, face + dir * 0.01f}, {u + w, y1, face + dir * (0.01f + d)}, off);
        else a.boxUV(m.oakSlat, {face + dir * 0.01f, y0, u}, {face + dir * (0.01f + d), y1, u + w}, off);
    }
}
} // namespace

void buildInterior(Ctx& c, SceneNode* root) {
    Mats& m = c.m;
    Arch a(c.scene, &c.v.proceduralTriangles);
    int gI = c.setRoom("Living room");
    const int gF = c.v.groupFireplace;

    // ======================================================= LIVING ROOM (double height)
    // Fireplace wall (north): travertine bench along the whole wall, bookmatched white
    // marble chimney breast with a linear fire, bronze shelving niches with LED, oak slats.
    const float NZ = Z0 + WT;                       // -5.7 inner face
    a.box(m.travertineBench, {X0 + WT, 0.0f, NZ}, {-3.0f, 0.42f, NZ + 0.5f}, arch::Collide);
    const float bx0 = -8.7f, bx1 = -5.3f, bz = NZ + 0.45f, fy0 = 0.62f, fy1 = 1.02f, fx0 = -8.2f, fx1 = -5.8f;
    a.wall(m.marbleWhite, 0, bx0, bx1, NZ, bz, 0.42f, C2, {{fx0, fx1, fy0, fy1}}, arch::Collide);
    a.box(m.fireBox, {fx0, fy0, NZ + 0.02f}, {fx1, fy1, NZ + 0.06f});
    a.box(m.fireBox, {fx0, fy0, NZ}, {fx1, fy0 + 0.02f, bz});
    a.box(m.fireBox, {fx0, fy1 - 0.02f, NZ}, {fx1, fy1, bz});
    a.box(m.fireBox, {fx0, fy0, NZ}, {fx0 + 0.02f, fy1, bz});
    a.box(m.fireBox, {fx1 - 0.02f, fy0, NZ}, {fx1, fy1, bz});
    a.box(m.bronze, {fx0 + 0.15f, fy0 + 0.02f, bz - 0.28f}, {fx1 - 0.15f, fy0 + 0.05f, bz - 0.16f});
    a.of(m.flame).addQuad({fx0 + 0.2f, fy0 + 0.05f, bz - 0.22f}, {fx1 - 0.2f, fy0 + 0.05f, bz - 0.22f},
                          {fx1 - 0.2f, fy1 - 0.03f, bz - 0.22f}, {fx0 + 0.2f, fy1 - 0.03f, bz - 0.22f},
                          {0, 0}, {1, 0}, {1, 1}, {0, 1});
    a.box(m.glass, {fx0, fy0, bz - 0.006f}, {fx1, fy1, bz - 0.001f});
    c.point("fireplace", {-7.0f, 0.85f, bz + 0.15f}, 1700.0f, 0.6f, 6.0f, gF).flicker = 0.18f;

    // Wall-mounted 75" TV on the marble above the fire (BlenderKit "Modern TV", desk stand
    // removed in Blender). The panel is an Interactive: T or click toggles it. Its screen
    // material is swapped for one whose emission follows the "TV" light group: off = black
    // glossy glass that mirrors the room, on = a picture (a still rendered by this engine
    // from the garden) at roughly 250 cd/m2, plus a dim cool fill light on the room.
    {
        const vec3 tvPos{-7.0f, 1.52f, bz + 0.045f};
        auto screen = std::make_shared<Material>();
        screen->name = "tv screen (live)";
        screen->baseColor = glm::vec4(0.006f, 0.007f, 0.008f, 1.0f);
        screen->roughness = 0.05f;
        screen->emissiveMap = c.mf.t("textures/tv/villa_feed.jpg", TexUsage::Color);
        screen->emissive = vec3(1.0f);
        screen->emissiveIntensity = 2.2f;
        screen->lightGroup = c.v.groupTV;
        SceneNode* tv = c.place("models/prepared/tv_wall.glb", tvPos, 0.0f, 1.0f, true, -1, "tv");
        int swapped = c.swapMaterial(tv, "tv_screen", screen);
        if (swapped == 0) LOG_WARN("TV: screen material 'tv_screen' not found");
        c.point("tv glow", {-7.0f, 2.0f, bz + 0.6f}, 7500.0f, 0.35f, 4.5f, c.v.groupTV);
        Interactive it;
        it.name = "Television";
        it.key = "tv";
        it.node = tv;
        it.duration = 0.25f;
        Scene* scene = &c.scene;
        const int g = c.v.groupTV;
        // Phase 6 fix: switch the group at once. Switching it from apply() at the half-way
        // point never happened, because syncSwitches() copies the (still off) group state back
        // into every light-group item each frame: E / T / the panel toasted "on", the screen
        // stayed black. Only instant sets (the capture tools) worked.
        it.onSwitch = [scene, g](Interactive&, bool on) { scene->setGroup(g, on); };
        it.pickBox = AABB{{-7.9f, 1.45f, bz - 0.1f}, {-6.1f, 2.55f, bz + 0.25f}};
        it.verbOn = "Turn on";
        it.verbOff = "Turn off";
        it.room = "Living room";
        it.lightGroup = g;
        c.animator.add(it);
    }

    // shelving niches either side of the breast
    for (auto [x0, x1] : {std::pair{-10.55f, -8.85f}, std::pair{-5.15f, -3.25f}}) {
        const float d0 = NZ, d1 = NZ + 0.38f;
        a.box(m.walnut, {x0, 0.42f, d0}, {x1, 3.8f, d0 + 0.02f});
        a.box(m.bronze, {x0, 0.42f, d0}, {x0 + 0.03f, 3.8f, d1}, arch::Collide);
        a.box(m.bronze, {x1 - 0.03f, 0.42f, d0}, {x1, 3.8f, d1}, arch::Collide);
        for (float y : {1.3f, 2.15f, 3.0f, 3.77f}) {
            a.box(m.bronze, {x0, y, d0}, {x1, y + 0.03f, d1});
            if (y < 3.7f) a.box(c.led(), {x0 + 0.05f, y - 0.004f, d1 - 0.06f}, {x1 - 0.05f, y, d1 - 0.04f});
        }
    }
    // oak slats on the rest of the north wall and on the solid west wall
    slats(a, m, 0, X0 + WT, bx0, NZ, +1, 0.42f, C2);
    slats(a, m, 0, bx1, -3.0f, NZ, +1, 0.42f, C2);
    slats(a, m, 2, NZ, 0.8f, X0 + WT, +1, 0.0f, C2);

    // Ceiling: plaster perimeter drop with a hidden LED cove, oak coffer above
    const float cx0 = X0 + WT, cx1 = -3.0f, cz0 = NZ, cz1 = 5.7f, ring = 0.7f, drop = 0.35f;
    a.box(m.oak, {cx0, C2 - 0.03f, cz0}, {cx1, C2, cz1});
    a.box(m.plaster, {cx0, C2 - drop, cz0}, {cx1, C2 - 0.03f, cz0 + ring});
    a.box(m.plaster, {cx0, C2 - drop, cz1 - ring}, {cx1, C2 - 0.03f, cz1});
    a.box(m.plaster, {cx0, C2 - drop, cz0 + ring}, {cx0 + ring, C2 - 0.03f, cz1 - ring});
    a.box(m.plaster, {cx1 - ring, C2 - drop, cz0 + ring}, {cx1, C2 - 0.03f, cz1 - ring});
    a.box(c.led(), {cx0 + ring - 0.02f, C2 - drop + 0.002f, cz0 + ring}, {cx1 - ring + 0.02f, C2 - drop + 0.03f, cz0 + ring + 0.012f});
    a.box(c.led(), {cx0 + ring - 0.02f, C2 - drop + 0.002f, cz1 - ring - 0.012f}, {cx1 - ring + 0.02f, C2 - drop + 0.03f, cz1 - ring});
    a.box(c.led(), {cx0 + ring, C2 - drop + 0.002f, cz0 + ring}, {cx0 + ring + 0.012f, C2 - drop + 0.03f, cz1 - ring});
    a.box(c.led(), {cx1 - ring - 0.012f, C2 - drop + 0.002f, cz0 + ring}, {cx1 - ring, C2 - drop + 0.03f, cz1 - ring});
    for (float x : {-9.0f, -4.8f})
        for (float z : {-3.0f, 3.0f})   // the cove light grazing the oak ceiling
            c.spot("cove uplight", {x, C2 - drop - 0.02f, z}, {0, 1, 0}, K_WARM, 0.5f, 60.0f, 85.0f, 4.5f, gI);
    // downlights in the drop: two shadowed spots on the seating, washers on the marble
    c.downlight(a, {-6.9f, C2 - 0.03f, 2.4f}, c.lens(), 0.06f);
    c.downlight(a, {-6.9f, C2 - 0.03f, -1.6f}, c.lens(), 0.06f);
    c.spot("living key spot", {-6.9f, C2 - 0.05f, 2.4f}, {0.0f, -1.0f, -0.35f}, K_WARM, 6.0f, 14.0f, 28.0f, 12.0f, gI, true);
    c.spot("living key spot", {-6.9f, C2 - 0.05f, -1.6f}, {0.0f, -1.0f, 0.1f}, K_WARM, 6.0f, 14.0f, 28.0f, 12.0f, gI, true);
    for (float x : {-8.0f, -6.0f}) {
        c.downlight(a, {x, C2 - drop, cz0 + 0.35f}, c.lens());
        c.spot("marble washer", {x, C2 - drop - 0.03f, cz0 + 0.35f}, {0.0f, -1.0f, -0.12f}, K_WARM, 3.5f, 10.0f, 22.0f, 9.0f, gI);
    }
    for (float x : {-10.0f, -4.0f})
        c.spot("shelf washer", {x, C2 - drop - 0.03f, cz0 + 0.35f}, {0.0f, -1.0f, -0.08f}, K_WARM, 1.6f, 12.0f, 26.0f, 8.0f, gI);
    a.box(m.rug, {-9.6f, 0.0f, -2.9f}, {-4.4f, 0.012f, 1.9f}, arch::None, MeshBuilder::All & ~MeshBuilder::NegY);

    // Chandelier (procedural): 72 brass rods of varying length on a ring, glowing tips.
    {
        const vec3 ctr{-6.9f, C2, -0.8f};
        auto opal = std::make_shared<Material>(*c.library["SV_glass_opal"]);   // glows with the living-room circuit
        opal->lightGroup = gI;
        a.of(m.brass).addCylinder({ctr.x, C2 - 0.04f, ctr.z}, 0.25f, 0.04f, 48, true);
        for (int i = 0; i < 72; ++i) {
            float ang = i * 2.39996f;                       // golden angle: even, non-repeating spread
            float r = 0.12f + 0.55f * std::sqrt((i + 0.5f) / 72.0f);
            float len = 1.1f + 0.9f * arch::hash01(i, 9) * (1.0f - r);
            vec3 base{ctr.x + std::cos(ang) * r, C2 - 0.04f - len, ctr.z + std::sin(ang) * r};
            a.of(m.brass).addCylinder(base, 0.006f, len, 6, false);
            a.of(opal).addSphere(base, 0.022f, 8, 6);
        }
        c.point("chandelier", {ctr.x, C2 - 1.6f, ctr.z}, 2700.0f, 2.2f, 9.0f, gI);
    }

    gI = c.setRoom("Entrance hall");
    // ======================================================= ENTRANCE HALL
    c.downlight(a, {-1.6f, C1, -4.2f}, c.lens());
    c.downlight(a, {-1.6f, C1, 1.5f}, c.lens());
    c.spot("hall", {-1.6f, C1 - 0.03f, -4.2f}, {0, -1, 0}, K_WARM, 2.2f, 25.0f, 50.0f, 7.0f, gI, true);
    c.spot("hall", {-1.6f, C1 - 0.03f, 1.5f}, {0, -1, 0}, K_WARM, 1.8f, 25.0f, 50.0f, 7.0f, gI);
    a.box(m.mirror, {-2.85f, 1.1f, -4.9f}, {-2.84f, 2.4f, -3.5f});
    a.box(m.bronze, {-2.85f, 1.08f, -4.92f}, {-2.835f, 2.42f, -3.48f});
    c.spot("stair grazer", {0.6f, C2 - 0.03f, 2.5f}, {0.15f, -1, 0}, K_WARM, 3.0f, 20.0f, 45.0f, 9.0f, gI);

    gI = c.setRoom("Kitchen");
    // ======================================================= KITCHEN
    // tall wall of walnut cabinetry (fridge, ovens, pantry) with an open marble niche
    const float kz0 = NZ, kz1 = NZ + 0.62f, kTop = 2.35f;
    a.box(m.blackMetal, {1.6f, 0.0f, kz0}, {9.4f, 0.1f, kz1 - 0.05f});                       // recessed plinth
    // carcass, open between x 4.6 and 7.6 for the marble niche (counter 0.88-0.92, uppers from 2.0)
    // Phase 5: columns 0-1 are a French-door fridge, column 10 a pantry (hollow, doors open)
    a.box(m.walnut, {2.8f, 0.1f, kz0}, {4.6f, kTop, kz1 - 0.02f}, arch::Collide);
    a.box(m.walnut, {8.2f, 0.1f, kz0}, {9.4f, kTop, kz1 - 0.02f}, arch::Collide);
    auto tallUnit = [&](float x0, float x1, const MaterialPtr& liner, const MaterialPtr& shelf, std::initializer_list<float> shelves) {
        const float zb = kz1 - 0.025f;
        a.box(m.walnut, {x0, 0.1f, kz0}, {x0 + 0.02f, kTop, zb});
        a.box(m.walnut, {x1 - 0.02f, 0.1f, kz0}, {x1, kTop, zb});
        a.box(m.walnut, {x0, 0.1f, kz0}, {x1, 0.16f, zb});
        a.box(m.walnut, {x0, kTop - 0.04f, kz0}, {x1, kTop, zb});
        a.box(liner, {x0 + 0.02f, 0.16f, kz0}, {x1 - 0.02f, kTop - 0.04f, kz0 + 0.03f});
        a.box(liner, {x0 + 0.02f, 0.16f, kz0 + 0.03f}, {x0 + 0.026f, kTop - 0.04f, zb});
        a.box(liner, {x1 - 0.026f, 0.16f, kz0 + 0.03f}, {x1 - 0.02f, kTop - 0.04f, zb});
        a.box(liner, {x0 + 0.02f, 0.16f, kz0 + 0.03f}, {x1 - 0.02f, 0.166f, zb});
        a.box(liner, {x0 + 0.02f, kTop - 0.046f, kz0 + 0.03f}, {x1 - 0.02f, kTop - 0.04f, zb});
        for (float y : shelves) a.box(shelf, {x0 + 0.026f, y, kz0 + 0.03f}, {x1 - 0.026f, y + 0.012f, zb - 0.03f});
        a.collider("tall unit", {x0, 0.0f, kz0}, {x1, kTop, zb - 0.02f});
    };
    {
        auto liner = c.mf.plain("fridge liner", vec3(0.86f, 0.87f, 0.88f), 0.3f);
        tallUnit(1.6f, 2.8f, liner, m.glass, {0.62f, 1.0f, 1.38f, 1.76f});
        auto cold = std::make_shared<Material>(*m.ledStrip);
        cold->name = "fridge light";
        cold->emissive = lampColor(5600.0f);
        cold->emissiveIntensity = 12.0f;
        cold->lightGroup = c.v.groupFridge;
        a.box(cold, {1.7f, kTop - 0.05f, kz0 + 0.05f}, {2.7f, kTop - 0.046f, kz0 + 0.2f});
        c.point("fridge light", {2.2f, 1.9f, kz0 + 0.35f}, 5600.0f, 0.25f, 2.2f, c.v.groupFridge);
        // contents: bottles in the lower shelf, two storage boxes, produce
        auto bottle = c.mf.plain("bottle glass", vec3(0.25f, 0.45f, 0.3f), 0.08f);
        for (int i = 0; i < 5; ++i) a.of(bottle).addCylinder({1.75f + i * 0.09f, 0.632f, kz0 + 0.18f}, 0.035f, 0.3f, 14, true);
        auto tub = c.mf.plain("storage box", vec3(0.92f, 0.92f, 0.9f), 0.35f);
        a.box(tub, {2.2f, 1.012f, kz0 + 0.06f}, {2.6f, 1.16f, kz0 + 0.36f});
        a.box(tub, {1.75f, 1.392f, kz0 + 0.08f}, {2.05f, 1.5f, kz0 + 0.33f});
        c.place("models/prepared/fruit_bowl.glb", {2.35f, 1.392f, kz0 + 0.25f}, 0.0f, 0.8f, false, -1, "decor");
        tallUnit(7.6f, 8.2f, m.oak, m.oak, {0.5f, 0.9f, 1.3f, 1.7f});
    }
    a.box(m.walnut, {4.6f, 0.1f, kz0}, {7.6f, 0.88f, kz1 - 0.02f}, arch::Collide);
    a.box(m.walnut, {4.6f, 2.0f, kz0}, {7.6f, kTop, kz1 - 0.02f});
    for (int i = 0; i < 13; ++i) {
        float x0 = 1.6f + i * 0.6f + 0.0015f, x1 = x0 + 0.597f;
        bool niche = i >= 5 && i <= 9;
        if (i == 0 || i == 1 || i == 10) continue;   // fridge and pantry doors are interactive (below)
        if (niche) {
            a.box(m.walnut, {x0, 0.1f, kz1 - 0.02f}, {x1, 0.88f, kz1}, arch::None, MeshBuilder::PosZ);
            a.box(m.walnut, {x0, 2.0f, kz1 - 0.02f}, {x1, kTop, kz1}, arch::None, MeshBuilder::PosZ);
            continue;
        }
        if (i == 3 || i == 4) {   // stacked ovens: black glass, brushed steel bar
            a.box(m.walnut, {x0, 0.1f, kz1 - 0.02f}, {x1, 0.85f, kz1});
            a.box(m.ovenGlass, {x0, 0.85f, kz1 - 0.02f}, {x1, 1.45f, kz1});
            a.box(m.ovenGlass, {x0, 1.452f, kz1 - 0.02f}, {x1, 2.05f, kz1});
            a.box(m.steel, {x0 + 0.06f, 1.36f, kz1}, {x1 - 0.06f, 1.38f, kz1 + 0.025f});
            a.box(m.walnut, {x0, 2.052f, kz1 - 0.02f}, {x1, kTop, kz1});
            continue;
        }
        a.box(m.walnut, {x0, 0.1f, kz1 - 0.02f}, {x1, kTop, kz1});
        a.box(m.bronze, {i % 2 ? x0 + 0.01f : x1 - 0.03f, 0.9f, kz1}, {i % 2 ? x0 + 0.03f : x1 - 0.01f, 1.6f, kz1 + 0.02f});
    }
    // niche: marble back + counter, LED under the upper units
    a.box(m.marbleWhite, {4.6f, 0.88f, kz0 + 0.3f}, {7.6f, 0.92f, kz1 + 0.01f});
    a.box(m.marbleWhite, {4.6f, 0.92f, kz0 + 0.3f}, {7.6f, 2.0f, kz0 + 0.32f});
    a.box(c.led(), {4.65f, 1.996f, kz1 - 0.08f}, {7.55f, 2.0f, kz1 - 0.06f});
    a.box(m.walnut, {1.6f, kTop, kz0}, {9.4f, 2.45f, kz1 - 0.02f});
    {   // Phase 5 interactive kitchen: fridge, pantry, ovens (warm window glow), hob, drawers, tap
        const float dh = kTop - 0.1f, dz = kz1 - 0.01f;
        HingeSpec f{"fridgeL", "Fridge", {1.6015f, 0.1f, dz}, 0.597f, dh, 0.02f, 0.0f, -100.0f, m.walnut, 0.9f, "Kitchen"};
        f.cabinet = true; f.pair = "fridge"; f.lightGroup = c.v.groupFridge;
        hingedDoor(c, f);
        HingeSpec f2 = f;
        f2.key = "fridgeR"; f2.hinge = {2.7985f, 0.1f, dz}; f2.closedYaw = 180.0f; f2.openDeg = 100.0f;
        hingedDoor(c, f2);
        HingeSpec pd{"pantry", "Pantry", {7.6015f, 0.1f, dz}, 0.597f, dh, 0.02f, 0.0f, -100.0f, m.walnut, 0.9f, "Kitchen"};
        pd.cabinet = true;
        hingedDoor(c, pd);

        auto glow = std::make_shared<Material>(*m.ledStrip);
        glow->name = "oven glow";
        glow->baseColor = glm::vec4(0.02f, 0.02f, 0.02f, 1.0f);
        glow->emissive = vec3(1.0f, 0.48f, 0.18f);
        glow->emissiveIntensity = 2.2f;
        glow->lightGroup = c.v.groupOven;
        for (float x0 : {3.4015f, 4.0015f}) a.box(glow, {x0 + 0.05f, 0.92f, kz1 + 0.0005f}, {x0 + 0.547f, 1.3f, kz1 + 0.0012f});
        c.point("oven glow", {4.0f, 1.1f, kz1 + 0.35f}, 2200.0f, 0.12f, 2.0f, c.v.groupOven);
        groupSwitch(c, "oven", "Oven", c.v.groupOven, AABB{{3.4f, 0.85f, kz1 - 0.05f}, {4.6f, 1.45f, kz1 + 0.12f}}, "Kitchen", true);

        auto hob = std::make_shared<Material>(*m.ledStrip);
        hob->name = "hob zones";
        hob->baseColor = glm::vec4(0.05f, 0.01f, 0.01f, 1.0f);
        hob->emissive = vec3(1.0f, 0.12f, 0.03f);
        hob->emissiveIntensity = 3.5f;
        hob->lightGroup = c.v.groupHob;
        for (vec2 z : {vec2(6.1f, -2.88f), vec2(6.5f, -2.88f), vec2(6.12f, -2.66f), vec2(6.48f, -2.66f)})
            for (float r : {0.095f, 0.06f}) a.of(hob).addCylinder({z.x, 0.92f + 0.0042f, z.y}, r, 0.0006f + (r < 0.07f ? 0.0002f : 0.0f), 28, true);
        groupSwitch(c, "hob", "Hob", c.v.groupHob, AABB{{5.85f, 0.87f, -3.1f}, {6.75f, 1.07f, -2.45f}}, "Kitchen", true);

        // east run: two drawer stacks facing the island
        drawer(c, "drawerA", {9.05f, 0.0f, 0.0f}, 0.56f, 0.86f, -4.85f, -2.95f, 0.6f, "Kitchen");
        drawer(c, "drawerB", {9.05f, 0.0f, 0.0f}, 0.12f, 0.55f, -4.85f, -2.95f, 0.6f, "Kitchen");
        drawer(c, "drawerC", {9.05f, 0.0f, 0.0f}, 0.56f, 0.86f, -2.85f, -0.95f, 0.6f, "Kitchen");
        drawer(c, "drawerD", {9.05f, 0.0f, 0.0f}, 0.12f, 0.55f, -2.85f, -0.95f, 0.6f, "Kitchen");
        waterStream(c, "tap", "Kitchen tap", {4.42f, 0.92f + 0.32f, -2.935f}, 0.32f, 0.0f,
                    AABB{{4.2f, 0.88f, -3.3f}, {4.9f, 1.32f, -2.55f}}, "Kitchen", 0.5f);
    }

    // island with waterfall marble top, sink, induction hob
    const float ix0 = 3.2f, ix1 = 7.6f, iz0 = -3.25f, iz1 = -2.15f, top = 0.92f;
    a.box(m.walnut, {ix0 + 0.05f, 0.1f, iz0}, {ix1 - 0.05f, top - 0.04f, iz1});
    a.box(m.blackMetal, {ix0 + 0.1f, 0.0f, iz0 + 0.05f}, {ix1 - 0.1f, 0.1f, iz1 - 0.05f});
    a.box(m.marbleWhite, {ix0, top - 0.04f, iz0}, {ix1, top, iz1 + 0.3f});
    a.box(m.marbleWhite, {ix0, 0.0f, iz0}, {ix0 + 0.04f, top - 0.04f, iz1 + 0.3f});
    a.box(m.marbleWhite, {ix1 - 0.04f, 0.0f, iz0}, {ix1, top - 0.04f, iz1 + 0.3f});
    a.collider("island", {ix0, 0, iz0}, {ix1, top, iz1 + 0.3f});
    a.box(m.steel, {4.0f, top - 0.002f, -3.1f}, {4.85f, top + 0.001f, -2.6f});
    a.box(m.blackMetal, {4.05f, top - 0.001f, -3.05f}, {4.8f, top + 0.002f, -2.65f});
    a.of(m.steel).addCylinder({4.42f, top, -3.17f}, 0.016f, 0.34f, 16, true);
    a.box(m.steel, {4.405f, top + 0.32f, -3.17f}, {4.435f, top + 0.34f, -2.92f});
    a.box(m.ovenGlass, {5.9f, top, -3.05f}, {6.7f, top + 0.004f, -2.5f});
    // east cooking run with open oak shelves
    a.box(m.walnut, {9.05f, 0.1f, -4.9f}, {9.7f, 0.88f, -0.9f}, arch::Collide);
    a.box(m.blackMetal, {9.1f, 0.0f, -4.9f}, {9.7f, 0.1f, -0.9f});
    a.box(m.marbleWhite, {9.0f, 0.88f, -4.9f}, {9.7f, 0.92f, -0.9f});
    a.box(m.marbleWhite, {9.68f, 0.92f, -4.9f}, {9.7f, 2.4f, -0.9f});
    for (float y : {1.55f, 2.05f}) {
        a.box(m.oak, {9.42f, y, -4.6f}, {9.68f, y + 0.04f, -1.2f});
        a.box(c.led(), {9.45f, y - 0.004f, -4.55f}, {9.48f, y, -1.25f});
    }
    for (float x : {4.3f, 5.4f, 6.5f}) {
        c.place("models/authored/pendant_globe.glb", {x, C1, -2.7f}, 0.0f, 0.85f, false, gI, "lighting");
        c.point("island pendant", {x, C1 - 0.75f, -2.7f}, 2700.0f, 0.55f, 5.0f, gI);
    }
    for (float x : {3.6f, 7.2f}) {
        c.downlight(a, {x, C1, -2.7f}, c.lens());
        c.spot("kitchen", {x, C1 - 0.03f, -2.7f}, {0, -1, 0}, K_WARM, 2.0f, 22.0f, 45.0f, 7.0f, gI, true);
    }
    for (float x : {3.0f, 6.0f, 8.6f}) {
        c.downlight(a, {x, C1, -4.6f}, c.lens());
        c.spot("cabinet washer", {x, C1 - 0.03f, -4.6f}, {0, -1, -0.15f}, K_WARM, 1.6f, 18.0f, 40.0f, 6.0f, gI);
    }
    for (float x : {4.4f, 5.4f, 6.4f})
        c.place("models/authored/bar_stool.glb", {x, 0.0f, -1.45f}, 180.0f, 1.0f, false, -1);
    // kitchen accessories (BlenderKit): espresso machine and boards in the marble niche,
    // fruit on the island - a lived-in kitchen, not a staged one
    c.place("models/prepared/coffee_machine.glb", {5.05f, 0.92f, -5.21f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/prepared/cutting_boards.glb", {7.05f, 0.92f, -5.3f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/prepared/fruit_bowl.glb", {7.1f, 0.92f, -2.35f}, 25.0f, 1.0f, false, -1, "decor");

    gI = c.setRoom("Dining");
    // ======================================================= DINING
    c.place("models/authored/dining_table.glb", {5.4f, 0.0f, 3.0f}, 0.0f, 1.0f, true);
    for (float x : {4.4f, 5.4f, 6.4f}) {
        c.place("models/authored/dining_chair.glb", {x, 0.0f, 2.25f}, 0.0f, 1.0f, false);
        c.place("models/authored/dining_chair.glb", {x, 0.0f, 3.75f}, 180.0f, 1.0f, false);
    }
    c.place("models/authored/dining_chair.glb", {3.55f, 0.0f, 3.0f}, 90.0f, 1.0f, false);
    c.place("models/authored/dining_chair.glb", {7.25f, 0.0f, 3.0f}, -90.0f, 1.0f, false);
    c.place("models/authored/pendant_linear.glb", {5.4f, C1, 3.0f}, 0.0f, 1.0f, false, gI, "lighting");
    c.spot("dining pendant", {5.4f, C1 - 1.1f, 3.0f}, {0, -1, 0}, 2700.0f, 2.6f, 40.0f, 70.0f, 6.0f, gI, true);
    c.place("models/GlassVaseFlowers/GlassVaseFlowers.glb", {5.0f, 0.75f, 3.0f}, 20.0f, 1.6f, false, -1, "decor");
    c.place("models/wooden_bowl_01/wooden_bowl_01.gltf", {6.0f, 0.75f, 3.05f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/authored/console_low.glb", {9.45f, 0.0f, 3.4f}, -90.0f, 1.0f, true);
    c.place("models/ceramic_vase_03/ceramic_vase_03.gltf", {9.45f, 0.5f, 2.6f}, 0.0f, 1.3f, false, -1, "decor");
    c.place("models/ceramic_vase_01/ceramic_vase_01.gltf", {9.45f, 0.5f, 3.0f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/potted_plant_02/potted_plant_02.gltf", {9.05f, 0.0f, 5.25f}, 40.0f, 1.6f, true, -1, "plant");
    for (vec2 p : {vec2(2.6f, 1.0f), vec2(8.2f, 1.0f), vec2(2.6f, 5.0f), vec2(8.2f, 5.0f)}) {
        c.downlight(a, {p.x, C1, p.y}, c.lens());
        c.spot("dining", {p.x, C1 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.3f, 25.0f, 50.0f, 6.0f, gI);
    }

    gI = c.setRoom("Living room");
    // ======================================================= LIVING ROOM furniture
    c.place("models/authored/sofa_sectional.glb", {-6.8f, 0.012f, 1.0f}, 180.0f, 1.0f, true);
    c.place("models/authored/coffee_table_travertine.glb", {-6.6f, 0.012f, -0.9f}, 0.0f, 1.0f, true);
    c.place("models/authored/lounge_chair.glb", {-8.1f, 0.012f, -2.4f}, 18.0f, 1.0f, true);
    c.place("models/authored/lounge_chair.glb", {-5.3f, 0.012f, -2.4f}, -18.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {-4.75f, 0.0f, 1.2f}, 0.0f, 1.0f, true);
    c.place("models/authored/floor_lamp.glb", {-9.05f, 0.0f, 1.95f}, 0.0f, 1.0f, true, gI, "lighting");
    c.point("floor lamp", {-9.05f, 1.45f, 1.95f}, 2700.0f, 0.6f, 5.0f, gI);
    c.place("models/ceramic_vase_03/ceramic_vase_03.gltf", {-6.85f, 0.352f, -0.95f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/wooden_bowl_01/wooden_bowl_01.gltf", {-6.35f, 0.352f, -0.75f}, 0.0f, 1.0f, false, -1, "decor");
    // Phase 6: the books were beside the drums, floating over the rug (the table is two nesting
    // drums: r 0.55 top 0.352 at (-6.75, -0.90) and r 0.36 top 0.272 at (-6.05, -0.55))
    c.place("models/prepared/books_stack.glb", {-6.05f, 0.272f, -0.57f}, -20.0f, 1.0f, false, -1, "decor");
    c.place("models/potted_plant_02/potted_plant_02.gltf", {-10.05f, 0.0f, 5.05f}, 30.0f, 1.8f, true, -1, "plant");
    c.place("models/authored/console_low.glb", {-10.45f, 0.0f, -2.6f}, 90.0f, 1.0f, true);
    c.place("models/ceramic_vase_01/ceramic_vase_01.gltf", {-10.45f, 0.5f, -3.3f}, 0.0f, 1.2f, false, -1, "decor");
    c.place("models/standing_picture_frame_02/standing_picture_frame_02.gltf", {-10.5f, 0.5f, -2.0f}, 70.0f, 1.6f, false, -1, "decor");
    // shelf decor
    c.place("models/ceramic_vase_03/ceramic_vase_03.gltf", {-9.4f, 1.33f, NZ + 0.2f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/ceramic_vase_01/ceramic_vase_01.gltf", {-9.9f, 2.18f, NZ + 0.2f}, 0.0f, 0.9f, false, -1, "decor");
    c.place("models/wooden_bowl_01/wooden_bowl_01.gltf", {-4.2f, 1.33f, NZ + 0.2f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/ceramic_vase_03/ceramic_vase_03.gltf", {-3.8f, 2.18f, NZ + 0.2f}, 0.0f, 1.2f, false, -1, "decor");
    c.place("models/standing_picture_frame_02/standing_picture_frame_02.gltf", {-4.6f, 3.03f, NZ + 0.2f}, 10.0f, 1.3f, false, -1, "decor");
    // entrance hall
    c.place("models/authored/console_low.glb", {-2.62f, 0.0f, -4.2f}, 90.0f, 0.75f, true);
    c.place("models/GlassVaseFlowers/GlassVaseFlowers.glb", {-2.62f, 0.375f, -4.5f}, 0.0f, 1.5f, false, -1, "decor");
    c.place("models/potted_plant_02/potted_plant_02.gltf", {-2.2f, 0.0f, 5.2f}, 120.0f, 1.5f, true, -1, "plant");
    c.place("models/prepared/art_gestural.glb", {-2.97f, 0.95f, -4.3f}, 90.0f, 0.75f, false, -1, "art");

    gI = c.setRoom("Gallery & corridor");
    // ======================================================= FIRST FLOOR
    // gallery reading corner by the north window
    c.place("models/authored/lounge_chair.glb", {-2.1f, F1, -4.4f}, 160.0f, 1.0f, true);
    c.place("models/authored/lounge_chair.glb", {-0.5f, F1, -4.4f}, 200.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {-1.3f, F1, -4.95f}, 0.0f, 0.9f, true);
    c.place("models/authored/floor_lamp.glb", {-2.6f, F1, -5.25f}, 0.0f, 1.0f, true, gI, "lighting");
    c.place("models/prepared/art_abstract_large.glb", {0.985f, F1 + 0.95f, -3.2f}, -90.0f, 1.0f, false, -1, "art");   // stair-head corridor wall
    c.place("models/prepared/art_marianna.glb", {9.66f, F1 + 1.05f, -0.7f}, -90.0f, 1.0f, false, -1, "art");   // corridor end wall
    c.point("gallery lamp", {-2.6f, F1 + 1.45f, -5.25f}, 2700.0f, 0.5f, 5.0f, gI);
    for (vec2 p : {vec2(-1.6f, -3.5f), vec2(-1.6f, 0.5f), vec2(-1.6f, 4.0f)}) {
        c.downlight(a, {p.x, C2, p.y}, c.lens());
        c.spot("gallery", {p.x, C2 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.5f, 25.0f, 50.0f, 6.0f, gI);
    }
    for (float x : {3.0f, 6.5f}) {
        c.downlight(a, {x, C2, -0.7f}, c.lens());
        c.spot("corridor", {x, C2 - 0.03f, -0.7f}, {0, -1, 0}, K_WARM, 1.0f, 25.0f, 55.0f, 5.0f, gI);
    }

    gI = c.setRoom("Master bedroom");
    // master bedroom (Phase 4: BlenderKit upholstered king bed, fluted nightstands, boucle
    // armchair, striped wool rug, framed canvas on the plaster wall, a calathea)
    const std::string P = "models/prepared/";
    // Phase 5: bed group 0.35 m east - the left nightstand stood inside the door swing
    c.place(P + "bed_king.glb", {4.15f, F1, 0.19f + 1.045f}, 0.0f, 1.0f, true);
    c.place(P + "nightstand.glb", {2.81f, F1, 0.43f}, 0.0f, 1.0f, true);
    c.place(P + "nightstand.glb", {5.49f, F1, 0.43f}, 0.0f, 1.0f, true);
    // Phase 7: a clock radio on the left nightstand (walnut cabinet, fabric speaker grille,
    // amber seven-segment clock behind smoked glass reading 7:00, a green "on" lamp). It is
    // the source of the wake-up music: E / the Smart Home panel turn it on and off.
    {
        const float ty = F1 + 0.484f, zf = 0.47f;
        a.box(m.walnut, {2.86f, ty, 0.37f}, {3.08f, ty + 0.085f, zf});
        a.box(m.blackMetal, {2.90f, ty + 0.085f, 0.40f}, {3.04f, ty + 0.094f, 0.44f});   // snooze bar
        a.box(m.felt, {2.872f, ty + 0.012f, zf}, {2.955f, ty + 0.073f, zf + 0.002f});
        a.box(m.tvGlass, {2.963f, ty + 0.018f, zf}, {3.070f, ty + 0.068f, zf + 0.0015f});
        auto digits = std::make_shared<Material>();
        digits->name = "radio clock digits";
        digits->baseColor = glm::vec4(0.02f, 0.01f, 0.0f, 1.0f);
        digits->roughness = 0.4f;
        digits->emissive = vec3(1.0f, 0.42f, 0.08f);
        digits->emissiveIntensity = 6.0f;
        auto lamp = std::make_shared<Material>(*digits);
        lamp->name = "radio on lamp";
        lamp->emissive = vec3(0.25f, 1.0f, 0.3f);
        lamp->lightGroup = c.v.groupRadio;
        // seven segments: a top, b upper right, c lower right, d bottom, e lower left, f upper left, g middle
        const float dh = 0.028f, dw = 0.015f, st = 0.0026f, y0 = ty + 0.029f, z0 = zf + 0.0015f, z1 = zf + 0.0028f;
        auto digit = [&](float x0, const char* segs) {
            for (const char* p = segs; *p; ++p) {
                const float ym = y0 + dh * 0.5f;
                switch (*p) {
                    case 'a': a.box(digits, {x0, y0 + dh - st, z0}, {x0 + dw, y0 + dh, z1}); break;
                    case 'b': a.box(digits, {x0 + dw - st, ym, z0}, {x0 + dw, y0 + dh, z1}); break;
                    case 'c': a.box(digits, {x0 + dw - st, y0, z0}, {x0 + dw, ym, z1}); break;
                    case 'd': a.box(digits, {x0, y0, z0}, {x0 + dw, y0 + st, z1}); break;
                    case 'e': a.box(digits, {x0, y0, z0}, {x0 + st, ym, z1}); break;
                    case 'f': a.box(digits, {x0, ym, z0}, {x0 + st, y0 + dh, z1}); break;
                    case 'g': a.box(digits, {x0, ym - st * 0.5f, z0}, {x0 + dw, ym + st * 0.5f, z1}); break;
                }
            }
        };
        digit(2.974f, "abc");          // 7
        for (float dy : {0.008f, 0.019f}) a.box(digits, {2.9965f, y0 + dy, z0}, {2.9990f, y0 + dy + 0.0026f, z1});
        digit(3.005f, "abcdef");       // 0
        digit(3.027f, "abcdef");       // 0
        a.box(lamp, {3.050f, y0 + 0.002f, z0}, {3.055f, y0 + 0.006f, z1});
        Interactive it;
        it.name = "Radio";
        it.key = "radio";
        it.duration = 0.2f;
        Scene* scene = &c.scene;
        const int g = c.v.groupRadio;
        it.onSwitch = [scene, g](Interactive&, bool on) {
            scene->setGroup(g, on);
            audio::radioSet(on);
        };
        it.pickBox = AABB{{2.84f, ty - 0.01f, 0.35f}, {3.10f, ty + 0.11f, 0.50f}};
        it.verbOn = "Turn on";
        it.verbOff = "Turn off";
        it.room = "Master bedroom";
        it.lightGroup = g;
        c.animator.add(it);
    }
    c.place(P + "rug_pearl.glb", {4.15f, F1 + 0.002f, 2.15f}, 0.0f, 1.0f, false, -1, "decor");
    c.place(P + "armchair_boucle.glb", {5.5f, F1, 4.75f}, -140.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {5.95f, F1, 3.85f}, 0.0f, 0.9f, true);
    c.place(P + "books_stack.glb", {5.95f, F1 + 0.5f, 3.85f}, 15.0f, 0.8f, false, -1, "decor");
    c.place("models/ceramic_vase_03/ceramic_vase_03.gltf", {2.65f, F1 + 0.48f, 0.4f}, 0.0f, 0.8f, false, -1, "decor");
    c.place("models/standing_picture_frame_02/standing_picture_frame_02.gltf", {5.65f, F1 + 0.48f, 0.4f}, -15.0f, 1.0f, false, -1, "decor");
    c.place(P + "art_rothko.glb", {6.37f, F1 + 0.85f, 2.6f}, -90.0f, 1.0f, false, -1, "art");
    c.place(P + "plant_cigar.glb", {1.65f, F1, 5.3f}, 30.0f, 1.0f, true, -1, "plant");
    for (float x : {2.81f, 5.49f}) {   // bedside pendants on long cords
        c.place("models/authored/pendant_globe.glb", {x, F1 + 2.2f, 0.45f}, 0.0f, 0.55f, false, gI, "lighting");
        a.of(m.blackMetal).addCylinder({x, F1 + 2.2f, 0.45f}, 0.003f, C2 - F1 - 2.2f, 6, false);
        c.point("bedside pendant", {x, F1 + 1.55f, 0.45f}, 2700.0f, 0.25f, 3.5f, gI);
    }
    for (vec2 p : {vec2(2.3f, 3.6f), vec2(5.3f, 3.6f)}) {
        c.downlight(a, {p.x, C2, p.y}, c.lens());
        c.spot("bedroom", {p.x, C2 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.6f, 22.0f, 48.0f, 6.0f, gI, true);
    }
    // walnut panelled bed wall - Phase 5: stops at the door (Phase 4 ran it across the
    // doorway, so the door opened onto a wall) with an oak lining in the reveal
    a.box(m.walnut, {1.15f, F1, 0.15f}, {1.47f, C2, 0.17f});
    a.box(m.walnut, {2.53f, F1, 0.15f}, {6.4f, C2, 0.17f});
    a.box(m.walnut, {1.47f, F1 + 2.52f, 0.15f}, {2.53f, C2, 0.17f});
    for (float x : {1.47f, 2.5f}) a.box(m.oak, {x, F1, -0.01f}, {x + 0.03f, F1 + 2.52f, 0.17f});
    a.box(m.oak, {1.47f, F1 + 2.49f, -0.01f}, {2.53f, F1 + 2.52f, 0.17f});

    gI = c.setRoom("Bedroom 2");
    // bedroom 2 (headboard on the east wall)
    c.place(P + "bed_king.glb", {9.68f - 0.94f, F1, 3.0f}, -90.0f, 0.9f, true);
    c.place(P + "nightstand.glb", {9.45f, F1, 1.8f}, -90.0f, 0.9f, true);
    c.place(P + "nightstand.glb", {9.45f, F1, 4.2f}, -90.0f, 0.9f, true);
    c.place("models/ceramic_vase_01/ceramic_vase_01.gltf", {9.5f, F1 + 0.44f, 4.2f}, 0.0f, 0.8f, false, -1, "decor");
    c.place(P + "books_stack.glb", {9.45f, F1 + 0.44f, 1.8f}, 80.0f, 0.75f, false, -1, "decor");
    c.place(P + "art_gestural.glb", {6.57f, F1 + 0.95f, 3.0f}, 90.0f, 0.85f, false, -1, "art");   // solid west wall (Phase 4 hung it across the doorway)
    c.place(P + "rug_modern.glb", {7.55f, F1 + 0.002f, 3.0f}, 0.0f, 1.0f, false, -1, "decor");
    for (vec2 p : {vec2(7.6f, 1.5f), vec2(7.6f, 4.5f)}) {
        c.downlight(a, {p.x, C2, p.y}, c.lens());
        c.spot("bedroom 2", {p.x, C2 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.3f, 22.0f, 50.0f, 6.0f, gI);
    }

    gI = c.setRoom("Master bath");
    // master bath: marble walls, freestanding tub at the window, double vanity, walk-in shower
    a.wall(m.bathTile, 0, 1.15f, 6.4f, NZ, NZ + 0.02f, F1, C2, {{1.8f, 4.2f, F1 + 0.9f, C2 - 0.3f}}, arch::None);
    a.box(m.marbleDark, {1.15f, F1, -3.4f}, {1.17f, C2, -1.55f});
    a.box(m.marbleDark, {1.15f, F1, -3.42f}, {2.4f, C2, -3.4f});
    a.box(m.glass, {2.4f, F1, -2.9f}, {2.412f, F1 + 2.1f, -1.9f});
    a.collider("shower screen", {2.38f, F1, -2.9f}, {2.43f, F1 + 2.1f, -1.9f});
    a.box(m.steel, {1.6f, F1 + 2.3f, -2.7f}, {1.9f, F1 + 2.31f, -2.4f});
    a.box(m.steel, {1.74f, F1 + 2.31f, -2.56f}, {1.76f, C2, -2.54f});
    waterStream(c, "shower", "Rain shower", {1.75f, F1 + 2.298f, -2.55f}, 2.3f, 0.13f,
                AABB{{1.17f, F1, -3.4f}, {2.6f, F1 + 2.2f, -1.9f}}, "Master bath", 1.0f);
    c.place("models/authored/bathtub.glb", {3.0f, F1, -4.85f}, 0.0f, 1.0f, true);
    // Phase 6: the tub had no tap or waste. Floor-mounted filler at the +X end (its spout
    // reaches 0.26 m over the rim), slotted brushed-steel waste on the tub floor below it
    c.place("models/authored/tub_filler.glb", {4.02f, F1, -4.85f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/authored/tub_drain.glb", {3.52f, F1 + 0.425f, -4.85f}, 0.0f, 1.0f, false, -1, "decor");
    c.place("models/authored/vanity_double.glb", {6.13f, F1, -3.6f}, -90.0f, 1.0f, true);
    a.box(m.mirror, {6.385f, F1 + 1.15f, -4.4f}, {6.4f, F1 + 2.2f, -2.8f});
    a.box(c.led(), {6.38f, F1 + 1.12f, -4.35f}, {6.4f, F1 + 1.14f, -2.85f});
    c.point("vanity glow", {6.0f, F1 + 1.3f, -3.6f}, 3000.0f, 0.45f, 3.5f, gI);   // light bouncing off the basin
    c.place("models/authored/wc_wallhung.glb", {5.6f, F1, -5.42f}, 0.0f, 1.0f, true);
    // towels and a heated rail (BlenderKit), folded towels on the vanity
    c.place(P + "towel_rail.glb", {3.75f, F1 + 0.15f, -1.57f - 0.1f}, 180.0f, 1.0f, false, -1, "decor");   // clear of the door leaf
    c.place(P + "towels_folded.glb", {6.15f, F1 + 0.856f, -2.95f}, 90.0f, 1.0f, false, -1, "decor");   // on the 0.855 m top
    c.place(P + "towel_hanging.glb", {1.25f, F1 + 1.0f, -1.95f}, 90.0f, 1.0f, false, -1, "decor");
    c.place(P + "plant_cigar.glb", {1.75f, F1, -5.15f}, 60.0f, 0.85f, true, -1, "plant");
    for (vec2 p : {vec2(1.8f, -2.5f), vec2(3.0f, -4.3f), vec2(5.6f, -3.6f)}) {
        c.downlight(a, {p.x, C2, p.y}, c.lens());
        c.spot("bath", {p.x, C2 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.3f, 25.0f, 50.0f, 5.0f, gI, p.y < -4.0f);
    }
    gI = c.setRoom("Bath 2");
    // bath 2
    c.place("models/authored/vanity_double.glb", {6.82f, F1, -3.7f}, 90.0f, 1.0f, true);
    a.box(m.mirror, {6.55f, F1 + 1.15f, -4.5f}, {6.565f, F1 + 2.2f, -2.9f});
    c.place("models/authored/wc_wallhung.glb", {9.45f, F1, -2.6f}, -90.0f, 1.0f, true);
    c.place(P + "towel_rail.glb", {8.95f, F1 + 0.15f, -1.67f}, 180.0f, 1.0f, false, -1, "decor");   // Phase 4 had it in the doorway
    c.place(P + "towels_folded.glb", {6.8f, F1 + 0.856f, -2.95f}, -90.0f, 1.0f, false, -1, "decor");
    a.box(m.marbleDark, {8.5f, F1, NZ}, {9.7f, C2, NZ + 0.02f});
    a.box(m.glass, {8.5f, F1, -4.5f}, {9.7f, F1 + 2.1f, -4.488f});
    a.collider("shower screen 2", {8.5f, F1, -4.52f}, {9.7f, F1 + 2.1f, -4.47f});
    a.box(m.steel, {8.95f, F1 + 2.3f, -5.25f}, {9.25f, F1 + 2.31f, -4.95f});      // Phase 5: rain head + drop rod
    a.box(m.steel, {9.09f, F1 + 2.31f, -5.11f}, {9.11f, C2, -5.09f});
    waterStream(c, "shower2", "Shower", {9.1f, F1 + 2.298f, -5.1f}, 2.3f, 0.13f, AABB{{8.5f, F1, -5.7f}, {9.7f, F1 + 2.2f, -4.3f}},
                "Bath 2", 1.0f);
    for (vec2 p : {vec2(7.4f, -3.7f), vec2(9.1f, -5.0f)}) {
        c.downlight(a, {p.x, C2, p.y}, c.lens());
        c.spot("bath 2", {p.x, C2 - 0.03f, p.y}, {0, -1, 0}, K_WARM, 1.1f, 25.0f, 50.0f, 5.0f, gI);
    }

    gI = c.setRoom("Garage");
    // garage
    for (float x : {11.8f, 14.6f}) {
        a.box(c.led(), {x - 0.6f, GH - 0.06f, -2.6f}, {x + 0.6f, GH - 0.05f, -2.5f});
        c.spot("garage", {x, GH - 0.08f, -2.55f}, {0, -1, 0}, 4000.0f, 1.4f, 40.0f, 75.0f, 6.0f, gI);
    }
    a.box(m.blackMetal, {16.15f, 1.1f, -4.8f}, {16.2f, 1.5f, -4.5f});   // EV wall charger
    a.box(c.led(), {16.14f, 1.38f, -4.72f}, {16.15f, 1.4f, -4.58f});
    a.box(m.oak, {12.0f, 0.0f, 0.85f}, {15.6f, 2.2f, 1.2f}, arch::Collide);   // storage wall

    a.flush(root);
}

} // namespace sv::villa
