// The villa's building shell - 100 % procedural geometry (ArchKit boxes on OpenGL triangles):
// exterior walls with openings, slabs and cantilevers, glazing, partitions, floors,
// ceilings, the floating stair, balustrades, and the animated doors (transformations).
#include "showcase/VillaInternal.h"

#include "audio/Audio.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace sv::villa {

namespace {

using Op = Arch::Opening;

// Exterior wall = 100 mm outer skin (render or cedar) + 200 mm inner leaf (interior finish),
// both cut by the same openings so window reveals show both layers like a real wall.
void extWall(Arch& a, const MaterialPtr& outer, const MaterialPtr& inner, int axis, float a0, float a1, float faceOut,
             float inward, float y0, float y1, const std::vector<Op>& ops) {
    float t0 = faceOut, t1 = faceOut + inward * 0.1f, t2 = faceOut + inward * WT;
    a.wall(outer, axis, a0, a1, std::min(t0, t1), std::max(t0, t1), y0, y1, ops);
    a.wall(inner, axis, a0, a1, std::min(t1, t2), std::max(t1, t2), y0, y1, ops, arch::None);
}

// Sliding glass panel (own node -> animated by translation)
SceneNode* slidingPanel(Ctx& c, const char* name, float x0, float x1, float y0, float y1, float z) {
    SceneNode* n = c.scene.root.addChild(name);
    n->transform.position = {x0, y0, z};
    Arch a(c.scene, &c.v.proceduralTriangles);
    float w = x1 - x0, h = y1 - y0, f = 0.06f;
    a.box(c.m.frame, {0, 0, -0.035f}, {f, h, 0.035f});
    a.box(c.m.frame, {w - f, 0, -0.035f}, {w, h, 0.035f});
    a.box(c.m.frame, {f, 0, -0.035f}, {w - f, 0.07f, 0.035f});
    a.box(c.m.frame, {f, h - 0.07f, -0.035f}, {w - f, h, 0.035f});
    a.box(c.m.steel, {w - f - 0.03f, h * 0.33f, 0.035f}, {w - f - 0.015f, h * 0.33f + 0.45f, 0.05f});   // pull
    a.box(c.m.glass, {f, 0.07f, -0.006f}, {w - f, h - 0.07f, 0.006f});
    a.flush(n);
    return n;
}

} // namespace

void buildArchitecture(Ctx& c, SceneNode* root) {
    Mats& m = c.m;
    Arch a(c.scene, &c.v.proceduralTriangles);
    const float FOUND = -0.45f;

    // =========================================================== slabs ==========
    // ground slab (structure under the finishes) + garage slab
    a.box(m.concrete, {X0, FOUND, Z0}, {X1, -0.03f, Z1});
    a.box(m.concrete, {GX0, FOUND, GZ0}, {GX1, -0.05f, GZ1});

    // first-floor slab (y C1..F1-0.03): main block east of the living room + stair void,
    // cantilevered 2.4 m to the south as balcony / terrace canopy, and over the entrance
    const float S0 = C1, S1 = F1 - 0.03f;
    a.box(m.render, {-3.0f, S0, Z0}, {-0.2f, S1, CANT});
    a.box(m.render, {-0.2f, S0, Z0}, {1.0f, S1, -0.35f});
    a.box(m.render, {-0.2f, S0, 5.7f}, {1.0f, S1, CANT});
    a.box(m.render, {1.0f, S0, Z0}, {X1, S1, CANT});
    a.box(m.render, {X0, S0, Z1}, {-3.0f, F1, CANT});                         // canopy outside the living room
    a.box(m.render, {-3.4f, S0, -8.2f}, {1.4f, F1 - 0.03f, Z0});              // entrance canopy (north) = gallery terrace
    a.box(m.render, {X0, S0 - 0.2f, CANT - 0.2f}, {X1, S0, CANT});             // deeper fascia at the edges
    a.box(m.render, {-3.4f, S0 - 0.2f, -8.2f}, {1.4f, S0, -8.0f});
    // LED line under the cantilever fascia (warm grazing light on the facade, ref. 1)
    a.box(m.ledExterior, {X0 + 0.1f, S0 - 0.204f, CANT - 0.26f}, {X1 - 0.1f, S0 - 0.2f, CANT - 0.22f});

    // roof slab with 0.4 m overhangs, upstand and gravel; cantilevers over the balcony
    // Phase 5: the slab is cut for the roof stair (x -1.3..-0.2, z 0.2..4.01)
    a.box(m.render, {X0 - 0.4f, C2, Z0 - 0.4f}, {-1.3f, ROOF, CANT});
    a.box(m.render, {-0.2f, C2, Z0 - 0.4f}, {X1 + 0.4f, ROOF, CANT});
    a.box(m.render, {-1.3f, C2, Z0 - 0.4f}, {-0.2f, ROOF, 0.2f});
    a.box(m.render, {-1.3f, C2, 4.01f}, {-0.2f, ROOF, CANT});
    a.box(m.render, {X0 - 0.4f, C2 - 0.2f, CANT - 0.2f}, {X1 + 0.4f, C2, CANT});
    a.box(m.render, {X0 - 0.4f, ROOF, Z0 - 0.4f}, {X1 + 0.4f, ROOF + 0.22f, Z0 - 0.15f});
    a.box(m.render, {X0 - 0.4f, ROOF, CANT - 0.25f}, {X1 + 0.4f, ROOF + 0.22f, CANT});
    a.box(m.render, {X0 - 0.4f, ROOF, Z0 - 0.15f}, {X0 - 0.15f, ROOF + 0.22f, CANT - 0.25f});
    a.box(m.render, {X1 + 0.15f, ROOF, Z0 - 0.15f}, {X1 + 0.4f, ROOF + 0.22f, CANT - 0.25f});
    // roof terrace deck (Phase 5): travertine on the paving grid around the stair pavilion
    {
        const float y = ROOF + 0.06f, rz0 = Z0 - 0.15f, rz1 = CANT - 0.25f;
        a.tileFloor(m.deck, m.deckGrout, X0 - 0.15f, -1.6f, rz0, rz1, y, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.06f, true, 41);
        a.tileFloor(m.deck, m.deckGrout, 0.1f, X1 + 0.15f, rz0, rz1, y, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.06f, true, 42);
        a.tileFloor(m.deck, m.deckGrout, -1.6f, 0.1f, rz0, 0.0f, y, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.06f, true, 43);
        a.tileFloor(m.deck, m.deckGrout, -1.6f, 0.1f, 5.1f, rz1, y, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.06f, true, 44);
        a.tileFloor(m.floorStone, m.floorGrout, -1.45f, -0.05f, 4.01f, 5.1f, y, {1.2f, 1.2f}, 0.003f, kPaveOrigin, 0.06f, true, 45);
        // frameless glass guard on the 22 cm upstand all round (1.2 m above the deck)
        a.glassRail(m.glass, m.frame, 0, X0 - 0.3f, X1 + 0.3f, Z0 - 0.27f, ROOF + 0.22f);
        a.glassRail(m.glass, m.frame, 0, X0 - 0.3f, X1 + 0.3f, CANT - 0.12f, ROOF + 0.22f);
        a.glassRail(m.glass, m.frame, 2, Z0 - 0.27f, CANT - 0.12f, X0 - 0.27f, ROOF + 0.22f);
        a.glassRail(m.glass, m.frame, 2, Z0 - 0.27f, CANT - 0.12f, X1 + 0.27f, ROOF + 0.22f);
    }
    a.box(m.ledExterior, {X0, C2 - 0.204f, CANT - 0.26f}, {X1, C2 - 0.2f, CANT - 0.22f});

    // =========================================================== exterior walls ==========
    // North facade (z = -6): living (render), hall (cedar, entrance door + sidelight,
    // gallery window), kitchen + baths (render, clerestory and bath windows)
    extWall(a, m.limestone, m.plaster, 0, X0, -3.0f, Z0, +1, FOUND, C2, {});   // limestone-clad living room volume
    extWall(a, m.cedar, m.plaster, 0, -3.0f, 1.0f, Z0, +1, FOUND, C2,
            {{-2.1f, -0.7f, 0.0f, 3.0f}, {-0.55f, 0.75f, 0.0f, 3.0f}, {-2.7f, 0.75f, F1 + 0.05f, C2 - 0.05f}});
    extWall(a, m.render, m.plaster, 0, 1.0f, X1, Z0, +1, FOUND, C2,
            {{1.6f, 9.4f, 2.45f, 3.05f}, {1.8f, 4.2f, F1 + 0.9f, C2 - 0.3f}, {7.4f, 9.2f, F1 + 0.9f, C2 - 0.3f}});
    a.glazing(m.glass, m.frame, 0, -0.55f, 0.75f, -5.85f, 0.0f, 3.0f, 1.4f);
    a.glazing(m.glass, m.frame, 0, -2.7f, -0.95f, -5.9f, F1 + 0.05f, C2 - 0.05f, 1.8f, {}, false);   // fixed (outer track)
    a.collider("gallery north glazing", {-2.7f, F1, -5.96f}, {-0.95f, C2, -5.84f});
    a.glazing(m.glass, m.frame, 0, 1.6f, 9.4f, -5.85f, 2.45f, 3.05f, 1.6f);
    a.glazing(m.glass, m.frame, 0, 1.8f, 4.2f, -5.85f, F1 + 0.9f, C2 - 0.3f, 1.3f);
    a.glazing(m.glass, m.frame, 0, 7.4f, 9.2f, -5.85f, F1 + 0.9f, C2 - 0.3f, 1.0f);

    // West facade (x = -11): living room - solid with a floor-to-ceiling corner window
    extWall(a, m.render, m.plaster, 2, Z0, 5.7f, X0, +1, FOUND, C2, {{0.8f, 5.7f, 0.0f, C2 - 0.02f}});
    a.glazing(m.glass, m.frame, 2, 0.8f, 5.7f, X0 + 0.15f, 0.0f, C2 - 0.02f, 1.7f, {3.4f});

    // East facade (x = 10): beside the garage the wall is internal (plaster both sides)
    extWall(a, m.render, m.plaster, 2, Z0, GZ1, X1, -1, FOUND, C1, {});
    extWall(a, m.render, m.plaster, 2, Z0, GZ1, X1, -1, C1, C2, {});
    extWall(a, m.render, m.plaster, 2, GZ1, 5.7f, X1, -1, FOUND, C2,
            {{2.2f, 5.2f, 0.0f, C1 - 0.02f}, {2.2f, 5.0f, F1 + 0.05f, C2 - 0.05f}});
    extWall(a, m.render, m.plaster, 2, -1.4f, 0.0f, X1, -1, C1, C1, {});
    a.glazing(m.glass, m.frame, 2, 2.2f, 5.2f, X1 - 0.15f, 0.0f, C1 - 0.02f, 1.6f);
    a.glazing(m.glass, m.frame, 2, 2.2f, 5.0f, X1 - 0.15f, F1 + 0.05f, C2 - 0.05f, 1.5f);

    // South facade (z = 6): cedar piers + panoramic glazing
    auto pier = [&](float x0, float x1, float y0, float y1) {
        a.box(m.cedar, {x0, y0, 5.9f}, {x1, y1, Z1 + 0.04f}, arch::Collide);
        a.box(m.plaster, {x0, y0, 5.7f}, {x1, y1, 5.9f});
    };
    pier(X0, -10.2f, FOUND, C2);
    pier(-3.4f, -2.6f, FOUND, C2);
    pier(1.0f, 1.6f, FOUND, C2);
    pier(9.2f, X1, FOUND, C2);
    pier(5.4f, 6.6f, F1, C2);
    a.box(m.render, {-10.2f, FOUND, 5.7f}, {9.2f, -0.03f, Z1});                     // footing under the glazing
    a.glazing(m.glass, m.frame, 0, -10.2f, -3.4f, 5.85f, 0.0f, C2, 1.7f, {3.4f});    // living, double height
    a.glazing(m.glass, m.frame, 0, -2.6f, 1.0f, 5.85f, 0.0f, C1, 1.8f);              // hall
    // Phase 5: the gallery and bedroom 2 open onto the balcony (fixed pane + slider)
    a.glazing(m.glass, m.frame, 0, -0.8f, 1.0f, 5.9f, F1, C2, 2.0f, {}, false);      // gallery, fixed
    a.collider("gallery south glazing", {-0.8f, F1, 5.82f}, {1.0f, C2, 5.98f});
    a.glazing(m.glass, m.frame, 0, 7.9f, 9.2f, 5.9f, F1, C2, 2.0f, {}, false);       // bedroom 2, fixed
    a.collider("bedroom 2 glazing", {7.9f, F1, 5.82f}, {9.2f, C2, 5.98f});
    for (auto [x0, x1] : {std::pair{-2.6f, 1.0f}, std::pair{6.6f, 9.2f}}) {
        a.box(m.frame, {x0, F1, 5.72f}, {x1, F1 + 0.03f, 5.96f});
        a.box(m.frame, {x0, C2 - 0.06f, 5.72f}, {x1, C2, 5.96f});
    }
    // dining: two fixed panes on the outer track, two sliders (separate nodes) on the inner track
    a.glazing(m.glass, m.frame, 0, 1.6f, 3.5f, 5.9f, 0.0f, C1, 2.0f, {}, false);
    a.glazing(m.glass, m.frame, 0, 7.3f, 9.2f, 5.9f, 0.0f, C1, 2.0f, {}, false);
    a.box(m.frame, {1.6f, 0.0f, 5.72f}, {9.2f, 0.03f, 5.96f});
    a.box(m.frame, {1.6f, C1 - 0.06f, 5.72f}, {9.2f, C1, 5.96f});
    a.collider("dining glazing W", {1.6f, 0, 5.82f}, {3.5f, C1, 5.98f});
    a.collider("dining glazing E", {7.3f, 0, 5.82f}, {9.2f, C1, 5.98f});
    // master bedroom: one fixed pane + one slider
    a.glazing(m.glass, m.frame, 0, 1.6f, 3.5f, 5.9f, F1, C2, 2.0f, {}, false);
    a.box(m.frame, {1.6f, F1, 5.72f}, {5.4f, F1 + 0.03f, 5.96f});
    a.box(m.frame, {1.6f, C2 - 0.06f, 5.72f}, {5.4f, C2, 5.96f});
    a.collider("master glazing", {1.6f, F1, 5.82f}, {3.5f, C2, 5.98f});

    // =========================================================== garage ==========
    extWall(a, m.cedar, m.concrete, 0, GX0, GX1, GZ0, +1, FOUND, GH, {{11.0f, 15.5f, 0.0f, 2.6f}});
    extWall(a, m.cedar, m.concrete, 0, GX0 + 0.3f, GX1, GZ1, -1, FOUND, GH, {});
    extWall(a, m.cedar, m.concrete, 2, GZ0 + 0.3f, GZ1 - 0.3f, GX1, -1, FOUND, GH, {{-3.6f, -1.0f, 1.0f, 2.2f}});
    a.glazing(m.glass, m.frame, 2, -3.6f, -1.0f, GX1 - 0.15f, 1.0f, 2.2f, 1.3f);
    a.box(m.render, {GX0, GH, GZ0 - 0.3f}, {GX1 + 0.3f, GH + 0.35f, GZ1 + 0.3f});            // flat roof
    a.box(m.render, {GX0, GH + 0.35f, GZ0 - 0.3f}, {GX1 + 0.3f, GH + 0.5f, GZ0 - 0.1f});
    a.box(m.render, {GX0, GH + 0.35f, GZ1 + 0.1f}, {GX1 + 0.3f, GH + 0.5f, GZ1 + 0.3f});
    a.box(m.render, {GX1 + 0.1f, GH + 0.35f, GZ0 - 0.1f}, {GX1 + 0.3f, GH + 0.5f, GZ1 + 0.1f});
    a.box(m.gravel, {GX0, GH + 0.35f, GZ0 - 0.1f}, {GX1 + 0.1f, GH + 0.4f, GZ1 + 0.1f}, arch::None, MeshBuilder::PosY);
    a.box(m.garageFloor, {GX0 + 0.0f, -0.05f, GZ0 + 0.3f}, {GX1 - 0.3f, 0.0f, GZ1 - 0.3f}, arch::Walk);
    a.box(m.ceiling, {GX0, GH - 0.05f, GZ0 + 0.3f}, {GX1 - 0.3f, GH, GZ1 - 0.3f});
    a.box(m.garageFloor, {11.0f, -0.05f, GZ0}, {15.5f, 0.0f, GZ0 + 0.3f}, arch::Walk);
    c.scene.cameraBlockers.push_back(AABB{{GX0, -1.0f, GZ0 - 0.1f}, {GX1, GH + 0.5f, GZ1}});   // Phase 6 hotfix: chase camera
    a.box(m.frame, {10.95f, 0.0f, -6.06f}, {11.0f, 2.65f, -5.94f});
    a.box(m.frame, {15.5f, 0.0f, -6.06f}, {15.55f, 2.65f, -5.94f});
    a.box(m.frame, {10.95f, 2.6f, -6.06f}, {15.55f, 2.65f, -5.94f});

    // =========================================================== partitions ==========
    // ground floor
    a.box(m.plaster, {-3.0f, 0.0f, -5.7f}, {-2.85f, C1, -2.8f}, arch::Collide);            // living | entrance
    a.wall(m.plaster, 2, -5.7f, 5.7f, 1.0f, 1.15f, 0.0f, C1, {{-4.8f, -2.8f, 0.0f, 2.7f}});   // hall | kitchen
    // first floor
    a.wall(m.plaster, 2, -5.7f, 5.7f, 1.0f, 1.15f, F1, C2, {{-1.4f, 0.0f, F1, F1 + 2.7f}});    // gallery | rooms
    a.wall(m.plaster, 0, 1.15f, 9.7f, 0.0f, 0.15f, F1, C2, {{1.5f, 2.5f, F1, F1 + 2.5f}, {6.9f, 7.9f, F1, F1 + 2.5f}});
    a.wall(m.plaster, 0, 1.15f, 9.7f, -1.55f, -1.4f, F1, C2, {{4.6f, 5.6f, F1, F1 + 2.5f}, {7.0f, 8.0f, F1, F1 + 2.5f}});
    a.box(m.plaster, {6.4f, F1, 0.15f}, {6.55f, C2, 5.7f}, arch::Collide);
    a.box(m.plaster, {6.4f, F1, -5.7f}, {6.55f, C2, -1.55f}, arch::Collide);
    a.box(m.plaster, {-0.2f, C1, 5.7f}, {1.0f, F1, 5.9f});                                     // band at the stairwell glazing

    // =========================================================== floors ==========
    a.tileFloor(m.floorStone, m.floorGrout, X0 + WT, X1 - WT, Z0 + WT, 5.85f, 0.0f, {1.2f, 1.2f}, 0.003f, kPaveOrigin, 0.03f, true, 11);
    // first floor: stone in the gallery, oak herringbone in the bedrooms + corridor, marble in the baths
    a.tileFloor(m.floorStone, m.floorGrout, -3.0f, -0.2f, -5.7f, 5.85f, F1, {1.2f, 1.2f}, 0.003f, kPaveOrigin, 0.03f, true, 12);
    a.tileFloor(m.floorStone, m.floorGrout, -0.2f, 1.0f, -5.7f, -0.35f, F1, {1.2f, 1.2f}, 0.003f, kPaveOrigin, 0.03f, true, 13);
    a.box(m.parquet, {1.15f, F1 - 0.03f, -1.4f}, {9.7f, F1, 0.0f}, arch::Walk);
    a.box(m.parquet, {1.0f, F1 - 0.03f, -1.4f}, {1.15f, F1, 0.0f}, arch::Walk);
    a.box(m.parquet, {1.15f, F1 - 0.03f, 0.0f}, {9.7f, F1, 5.85f}, arch::Walk);
    a.tileFloor(m.bathTile, m.floorGrout, 1.15f, 9.7f, -5.7f, -1.4f, F1, {0.6f, 1.2f}, 0.003f, kPaveOrigin, 0.03f, true, 14);
    // balcony (outdoor travertine on the paving grid, flush threshold)
    a.tileFloor(m.deck, m.deckGrout, -3.0f, X1, 5.96f, CANT - 0.05f, F1, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.03f, true, 15);

    // =========================================================== ceilings ==========
    a.box(m.ceiling, {-2.85f, C1 - 0.04f, -5.7f}, {-0.2f, C1, 5.7f});
    a.box(m.ceiling, {-0.2f, C1 - 0.04f, -5.7f}, {1.0f, C1, -0.35f});
    a.box(m.ceiling, {1.15f, C1 - 0.04f, -5.7f}, {X1 - WT, C1, 5.7f});
    a.box(m.ceiling, {-3.0f, C2 - 0.04f, -5.7f}, {-1.3f, C2, 5.7f});
    a.box(m.ceiling, {-0.2f, C2 - 0.04f, -5.7f}, {X1 - WT, C2, 5.7f});
    a.box(m.ceiling, {-1.3f, C2 - 0.04f, -5.7f}, {-0.2f, C2, 0.2f});
    a.box(m.ceiling, {-1.3f, C2 - 0.04f, 4.01f}, {-0.2f, C2, 5.7f});
    // gallery slab edge seen from the living room: crisp plaster fascia
    a.box(m.plaster, {-3.02f, C1 - 0.1f, -5.7f}, {-3.0f, F1, 5.7f});

    // =========================================================== stair ==========
    // floating oak treads cantilevered from the oak-clad wall, LED under every nosing,
    // stepped frameless glass balustrade on the open side; 20 risers x 180 mm = 3.6 m
    const float sx0 = -0.15f, sx1 = 0.97f, sz = 5.2f, rise = 0.18f, go = 0.29f;
    a.straightStair(m.oak, m.ledStrip, sx0, sx1, sz, -1, 0.0f, 20, rise, go, 0.09f);
    // stair head: the last tread ends 40 mm short of the slab edge (z -0.31 vs -0.35); a walk
    // strip bridges it so a footstep landing in the joint never finds the ground floor below
    a.walk({sx0, F1 - 0.03f, -0.40f}, {sx1, F1, -0.26f});
    for (int i = 0; i < 19; ++i) {
        float top = (i + 1) * rise, za = sz - (i + 1) * go, zb = sz - i * go;
        a.box(m.glass, {sx0 - 0.03f, top, za}, {sx0 - 0.014f, top + 1.0f, zb - 0.004f});
        a.collider("stair balustrade", {sx0 - 0.06f, top, za}, {sx0, top + 1.0f, zb});
    }
    // Phase 5: roof stair - a second floating oak flight rising south beside the first
    // (x -1.3..-0.2, in the gallery), 18 risers x 192 mm to the roof deck at 7.06 m, glass
    // balustrades on both sides; it arrives inside the stair pavilion on the roof.
    {
        const float rx0 = -1.3f, rx1 = -0.2f, rz = -0.75f, rr = (ROOF + 0.06f - F1) / 18.0f, rg = 0.28f;
        a.straightStair(m.oak, m.ledStrip, rx0, rx1, rz, +1, F1, 18, rr, rg, 0.09f);
        for (int i = 0; i < 17; ++i) {
            float top = F1 + (i + 1) * rr, za = rz + i * rg, zb = za + rg;
            a.box(m.blackMetal, {rx0 - 0.012f, top - 0.3f, za}, {rx0, top, zb});              // sawtooth steel stringer (west)
            a.box(m.glass, {rx0 - 0.03f, top, za + 0.004f}, {rx0 - 0.016f, std::min(top + 1.0f, C2 - 0.06f), zb});
            a.collider("roof stair balustrade W", {rx0 - 0.06f, top, za}, {rx0 - 0.01f, top + 1.0f, zb});
            if (top + 1.0f > F1 + 1.07f) {
                a.box(m.glass, {rx1 + 0.002f, std::max(top, F1 + 1.06f), za + 0.004f}, {rx1 + 0.016f, std::min(top + 1.0f, C2 - 0.06f), zb});
                a.collider("roof stair balustrade E", {rx1 - 0.01f, top, za}, {rx1 + 0.04f, top + 1.0f, zb});
            }
        }
        // stair pavilion on the roof: white render box around the arrival, glass door south
        const float y0 = ROOF + 0.06f, y1 = y0 + 2.55f, px0 = -1.6f, px1 = 0.1f, pz0 = 0.0f, pz1 = 5.1f;
        a.box(m.render, {px0, y0, pz0}, {px0 + 0.15f, y1, pz1}, arch::Collide);
        a.box(m.render, {px1 - 0.15f, y0, pz0}, {px1, y1, pz1}, arch::Collide);
        a.box(m.render, {px0, y0, pz0}, {px1, y1, pz0 + 0.15f}, arch::Collide);
        a.box(m.render, {px0, y0 + 2.3f, pz1 - 0.15f}, {px1, y1, pz1}, arch::Collide);        // lintel over the door
        a.box(m.render, {px0 - 0.15f, y1, pz0 - 0.15f}, {px1 + 0.15f, y1 + 0.18f, pz1 + 0.35f});   // roof plate, cantilevered
        a.box(m.plaster, {px0 + 0.15f, y1 - 0.02f, pz0 + 0.15f}, {px1 - 0.15f, y1, pz1 - 0.15f});
        a.box(m.ledExterior, {px0 - 0.1f, y1 - 0.004f, pz1 + 0.22f}, {px1 + 0.1f, y1, pz1 + 0.26f});
        a.box(m.plaster, {px0 + 0.15f, C2 - 0.04f, pz0 + 0.15f}, {px0 + 0.16f, y0 + 2.3f, pz1});   // inner finish of the shaft
        a.box(m.plaster, {px1 - 0.16f, C2 - 0.04f, pz0 + 0.15f}, {px1 - 0.15f, y0 + 2.3f, pz1});
    }
    a.box(m.oak, {0.97f, 0.0f, -0.35f}, {1.0f, C2, 5.7f});                                  // oak-clad stair wall
    a.glassRail(m.glass, m.frame, 2, -0.35f, 5.7f, -0.2f, F1);                               // stair void (first floor)
    a.glassRail(m.glass, m.frame, 2, -5.7f, 5.7f, -2.94f, F1);                               // gallery over the living room

    // balcony balustrades
    a.glassRail(m.glass, m.frame, 0, -3.0f, X1, CANT - 0.12f, F1);
    a.glassRail(m.glass, m.frame, 2, Z1, CANT - 0.12f, -2.94f, F1);
    a.glassRail(m.glass, m.frame, 2, Z1, CANT - 0.12f, X1 - 0.06f, F1);
    a.collider("balcony edge E", {X1 - 0.1f, F1, Z1}, {X1 + 0.5f, F1 + 2.0f, CANT});
    a.box(m.render, {-11.0f, F1, Z1}, {-3.0f, F1 + 0.02f, CANT}, arch::None, MeshBuilder::PosY);   // canopy top finish
    // Phase 5: the entrance canopy is a small terrace off the gallery (the window at the
    // stair head is now a sliding door onto it)
    a.tileFloor(m.deck, m.deckGrout, -3.4f, 1.4f, -8.2f, Z0, F1, {1.2f, 0.6f}, 0.006f, kPaveOrigin, 0.03f, true, 16);
    a.glassRail(m.glass, m.frame, 0, -3.4f, 1.4f, -8.14f, F1);
    a.glassRail(m.glass, m.frame, 2, -8.2f, Z0, -3.34f, F1);
    a.glassRail(m.glass, m.frame, 2, -8.2f, Z0, 1.34f, F1);

    a.flush(root);

    // =========================================================== animated elements ==========
    Animator& anim = c.animator;
    // Entrance pivot door (ROTATION about an off-centre vertical pivot)
    {
        SceneNode* pivot = c.scene.root.addChild("entrance pivot door");
        pivot->transform.position = {-1.75f, 0.0f, -5.85f};
        Arch d(c.scene, &c.v.proceduralTriangles);
        d.box(m.walnut, {-0.33f, 0.005f, -0.035f}, {1.03f, 2.99f, 0.035f});
        d.box(m.brass, {0.85f, 0.7f, -0.09f}, {0.88f, 2.3f, -0.06f});      // full-height pulls
        d.box(m.brass, {0.85f, 0.7f, 0.06f}, {0.88f, 2.3f, 0.09f});
        d.box(m.brass, {0.855f, 0.75f, -0.06f}, {0.875f, 0.77f, 0.06f});
        d.box(m.brass, {0.855f, 2.23f, -0.06f}, {0.875f, 2.25f, 0.06f});
        d.flush(pivot);
        c.scene.colliders.push_back({"entrance door", AABB{{-2.1f, 0, -5.95f}, {-0.7f, 3.0f, -5.75f}}});
        Interactive it;
        it.name = "Entrance door";
        it.key = "entrance";
        it.node = pivot;
        it.duration = 2.2f;
        it.apply = [](SceneNode& n, float e) { n.transform.rotation = arch::yawQuat(-88.0f * e); };
        it.onSwitch = [](Interactive&, bool open) { audio::play(open ? audio::Sfx::DoorOpen : audio::Sfx::DoorClose); };
        it.pickBox = AABB{{-2.2f, 0, -6.4f}, {-0.6f, 3.0f, -5.3f}};
        it.colliderIndex = static_cast<int>(c.scene.colliders.size()) - 1;
        it.hasCollisionBox = true;
        it.localCollision = AABB{{-0.33f, 0.0f, -0.035f}, {1.03f, 2.99f, 0.035f}};
        it.room = "Entrance hall";
        anim.add(it);
    }
    // Sliding glass doors (TRANSLATION)
    auto slider = [&](const char* key, const char* name, float x0, float x1, float y0, float y1, float travel) {
        SceneNode* n = slidingPanel(c, name, x0, x1, y0, y1, 5.8f);
        c.scene.colliders.push_back({name, AABB{{x0, y0, 5.74f}, {x1, y1, 5.86f}}});
        Interactive it;
        it.name = name;
        it.key = key;
        it.node = n;
        it.duration = 2.2f;
        it.apply = [x0, travel](SceneNode& node, float e) { node.transform.position.x = x0 + travel * e; };
        it.pickBox = AABB{{std::min(x0, x0 + travel), y0, 5.2f}, {std::max(x1, x1 + travel), y1, 6.4f}};
        it.colliderIndex = static_cast<int>(c.scene.colliders.size()) - 1;
        it.colliderOpenThreshold = 0.5f;
        it.hasCollisionBox = true;
        it.localCollision = AABB{{0.0f, 0.0f, -0.035f}, {x1 - x0, y1 - y0, 0.035f}};
        it.room = y0 > 1.0f ? "Master bedroom" : "Dining";
        it.onSwitch = [](Interactive&, bool open) { audio::play(open ? audio::Sfx::SlideOpen : audio::Sfx::SlideClose); };
        anim.add(it);
    };
    slider("diningW", "Dining slider (west)", 3.5f, 5.4f, 0.03f, C1 - 0.06f, -1.85f);
    slider("diningE", "Dining slider (east)", 5.4f, 7.3f, 0.03f, C1 - 0.06f, 1.85f);
    slider("masterSlider", "Bedroom balcony slider", 3.5f, 5.4f, F1 + 0.03f, C2 - 0.06f, -1.85f);
    for (const char* k : {"diningW", "diningE"}) anim.find(k)->pair = "diningSliders";

    // Garage up-and-over door, retractable type (ROTATION about a horizontal axis + TRANSLATION
    // of that axis). Phase 6: the top edge runs back along ceiling tracks at the head height
    // while the bottom edge rises in the door plane - a ladder sliding on two guides. With the
    // leaf tilted by phi, top T = (2.58, -6 + L sin phi), bottom B = (2.58 - L cos phi, -6).
    // Phase 5 swung the whole leaf about the head, so its bottom edge swept 1.8 m into the
    // garage down to 1 m above the floor - through the bonnet of a parked car, which the
    // kinematic leaf then lifted. Now nothing of the leaf ever comes lower inside the garage
    // than the straight line from B to T.
    {
        SceneNode* head = c.scene.root.addChild("garage door");
        head->transform.position = {11.02f, 2.58f, -6.0f};
        Arch d(c.scene, &c.v.proceduralTriangles);
        for (int i = 0; i < 26; ++i) {   // vertical cedar boards with shadow gaps
            float x = i * 0.1715f;
            d.boxUV(m.cedar, {x + 0.004f, -2.57f, -0.04f}, {x + 0.1675f, 0.0f, 0.0f}, glm::vec2(i * 0.37f, i * 0.91f));
        }
        d.box(m.blackMetal, {0.0f, -2.56f, 0.0f}, {4.46f, -0.01f, 0.02f});
        d.flush(head);
        c.scene.colliders.push_back({"garage door", AABB{{11.0f, 0, -6.08f}, {15.5f, 2.6f, -5.94f}}});
        Interactive it;
        it.name = "Garage door";
        it.key = "garage";
        it.node = head;
        it.duration = 3.5f;
        it.apply = [](SceneNode& n, float e) {
            const float L = 2.57f, phi = glm::radians(90.0f * e);
            n.transform.rotation = glm::angleAxis(phi, vec3(1, 0, 0));   // local -Y (the leaf) -> down and out, then -Z
            n.transform.position = {11.02f, 2.58f, -6.0f + L * std::sin(phi)};
        };
        it.pickBox = AABB{{10.9f, 0, -7.5f}, {15.6f, 2.7f, -5.6f}};
        it.colliderIndex = static_cast<int>(c.scene.colliders.size()) - 1;
        it.hasCollisionBox = true;
        it.localCollision = AABB{{0.0f, -2.57f, -0.04f}, {4.46f, 0.0f, 0.02f}};
        it.room = "Garage";
        it.onSwitch = [](Interactive&, bool) { audio::play(audio::Sfx::GateMotor, 0.8f); };
        anim.add(it);
    }
    // Hinged doors (ROTATION about the hinge line - hierarchical transform). Phase 5: one
    // builder for all of them; the leaf's collision follows it (Jolt kinematic box).
    hingedDoor(c, {"masterDoor", "Bedroom door", {1.52f, F1, 0.075f}, 0.96f, 2.49f, 0.05f, 0.0f, -92.0f, m.oak, 1.4f, "Master bedroom"});
    hingedDoor(c, {"bed2Door", "Bedroom 2 door", {7.88f, F1, 0.075f}, 0.96f, 2.49f, 0.05f, 180.0f, 92.0f, m.oak, 1.4f, "Bedroom 2"});
    hingedDoor(c, {"bathDoor", "Bathroom door", {4.62f, F1, -1.475f}, 0.96f, 2.49f, 0.05f, 0.0f, 92.0f, m.oak, 1.4f, "Master bath"});
    hingedDoor(c, {"bath2Door", "Bathroom 2 door", {7.98f, F1, -1.475f}, 0.96f, 2.49f, 0.05f, 180.0f, -92.0f, m.oak, 1.4f, "Bath 2"});
    hingedDoor(c, {"roofDoor", "Roof terrace door", {-0.07f, ROOF + 0.06f, 5.03f}, 0.98f, 2.28f, 0.04f, 180.0f, 95.0f, nullptr, 1.3f,
                   "Rooftop", true});
    {   // fixed glass sidelight beside the roof door
        Arch g(c.scene, &c.v.proceduralTriangles);
        g.box(m.glass, {-1.45f, ROOF + 0.06f, 5.024f}, {-1.07f, ROOF + 2.36f, 5.036f});
        g.box(m.frame, {-1.09f, ROOF + 0.06f, 5.0f}, {-1.05f, ROOF + 2.36f, 5.06f});
        g.collider("roof sidelight", {-1.45f, ROOF + 0.06f, 4.99f}, {-1.05f, ROOF + 2.36f, 5.07f});
        g.flush(root);
    }
    // Phase 5 sliders: stair-head window -> gallery terrace, gallery and bedroom 2 -> balcony
    slidingGlass(c, "galleryNorth", "Gallery terrace door", -0.95f, 0.75f, F1 + 0.05f, C2 - 0.05f, -5.8f, -1.7f, "Gallery & corridor");
    slidingGlass(c, "gallerySouth", "Gallery balcony door", -2.6f, -0.8f, F1 + 0.03f, C2 - 0.06f, 5.8f, 1.75f, "Gallery & corridor");
    slidingGlass(c, "bed2Slider", "Bedroom 2 balcony door", 6.6f, 7.9f, F1 + 0.03f, C2 - 0.06f, 5.8f, 1.25f, "Bedroom 2");
    // Master bedroom curtains (SCALING about the anchor at each end of the glazing)
    auto curtain = [&](const char* key, const char* name, float anchorX, float x0, float width) {
        SceneNode* n = c.scene.root.addChild(name);
        n->transform.position = {anchorX, 0.0f, 0.0f};
        MeshBuilder mb;
        mb.addPleatedCurtain(x0, width, F1 + 0.02f, C2 - 0.04f, 5.5f, 0.08f, 0.15f, 6);
        c.v.proceduralTriangles += mb.indices().size() / 3;
        n->addMesh(mb.build(), m.sheer);
        Interactive it;
        it.name = name;
        it.key = key;
        it.node = n;
        it.t = it.target = 1.0f;   // start open (gathered)
        it.duration = 2.4f;
        it.pair = "bedroomCurtains";
        it.room = "Master bedroom";
        it.apply = [](SceneNode& node, float e) { node.transform.scale.x = glm::mix(1.0f, 0.16f, e); };
        it.pickBox = AABB{{std::min(anchorX, anchorX + x0), F1, 5.2f}, {std::max(anchorX + x0 + width, anchorX), C2, 5.65f}};
        anim.add(it);
    };
    curtain("curtainL", "Bedroom curtains", 1.62f, 0.0f, 1.9f);
    curtain("curtainR", "Bedroom curtains", 5.38f, -1.9f, 1.9f);
    {
        Arch t(c.scene, &c.v.proceduralTriangles);
        t.box(m.blackMetal, {1.6f, C2 - 0.045f, 5.45f}, {5.4f, C2 - 0.005f, 5.55f});   // curtain track
        t.flush(root);
    }
}

} // namespace sv::villa
