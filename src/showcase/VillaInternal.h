#pragma once
// Shared state of the villa builder (split over VillaScene / VillaArchitecture /
// VillaInterior / VillaSite .cpp). Not part of the public interface.
#include "anim/Animator.h"
#include "assets/ModelLoader.h"
#include "showcase/ArchKit.h"
#include "showcase/VillaScene.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sv::villa {

using glm::vec2;
using glm::vec3;
using arch::Arch;

// ---------------------------------------------------------------------- key dimensions
// Units: metres. +X east, +Y up, +Z south (garden, pool, view). Origin: hall centre line.
constexpr float GF = 0.0f;          // ground-floor finished floor
constexpr float C1 = 3.2f;          // ground-floor ceiling (underside of the first-floor slab)
constexpr float F1 = 3.6f;          // first-floor finished floor
constexpr float C2 = 6.6f;          // first-floor ceiling / living-room ceiling (double height)
constexpr float ROOF = 7.0f;        // top of roof slab
constexpr float X0 = -11.0f, X1 = 10.0f, Z0 = -6.0f, Z1 = 6.0f;   // main block, outside faces
constexpr float WT = 0.3f;          // exterior wall (100 mm render skin + 200 mm inner leaf)
constexpr float PT = 0.15f;         // interior partitions
constexpr float CANT = 8.4f;        // south cantilever edge (balcony / canopy)
// Garage volume
constexpr float GX0 = 10.0f, GX1 = 16.5f, GZ0 = -6.0f, GZ1 = 1.5f, GH = 3.2f;
// Terrace platform and pool on the 1.2 x 0.6 m paving grid (origin x -8.4, z 6.0)
constexpr float TX0 = -12.0f, TX1 = 12.0f, TZ0 = 6.0f, TZ1 = 19.2f;
// Phase 4: 15.6 x 6.0 m pool (was 12 x 4.8) with a vanishing (infinity) edge on the south
// side, spilling into a catch channel; edges on paving joints (x -10.8 / 4.8, z 12.6 / 18.6)
constexpr float PX0 = -10.8f, PX1 = 4.8f, PZ0 = 12.6f, PZ1 = 18.6f;
constexpr float SPILL = PZ1 + 0.2f;   // outer face of the vanishing-edge wall
constexpr float CATCH_WATER = -0.34f; // catch channel water level
constexpr float WATER = -0.08f, POOL_FLOOR = -1.55f;
const vec2 kPaveOrigin{-8.4f, 6.0f};

struct Mats {
    // structure / exterior
    MaterialPtr render, renderSoffit, cedar, limestone, concrete, slabEdge, glass, frame, blackMetal, steel, brass, bronze;
    MaterialPtr deck, deckGrout, driveway, gravel, grass, poolTile, water, spill, coping, ledStrip, ledExterior, ledPool, soilBed;
    // interior
    MaterialPtr floorStone, floorGrout, plaster, ceiling, oak, oakSlat, walnut, marbleWhite, marbleDark, travertineBench;
    MaterialPtr parquet, rug, rugBed, felt, mirror, ovenGlass, fireBox, flame, tvGlass, cabinetLight, downLens, downLensExt;
    MaterialPtr sheer, curtainHeavy, bathTile, garageFloor;
};

struct Ctx {
    Scene& scene;
    Animator& animator;
    TextureCache& textures;
    VillaScene& v;
    arch::MatFactory mf;
    Mats m;
    std::map<std::string, MaterialPtr> library;            // SV_* names used by the authored GLBs
    std::map<std::string, std::unique_ptr<SceneNode>> modelCache;
    std::vector<VillaScene::Placement>& placements;

    // Imported model placement. yaw in degrees about +Y; returns the instance node.
    SceneNode* place(const std::string& rel, vec3 pos, float yawDeg, float scale = 1.0f, bool collide = true,
                     int lightGroup = -1, const char* category = "furniture");
    // Same with LOD levels: files[i] is drawn between bands[i] and bands[i+1] metres.
    SceneNode* placeLod(const std::vector<std::string>& files, const std::vector<float>& bands, vec3 pos, float yawDeg,
                        float scale, const char* category);
    std::unique_ptr<SceneNode> load(const std::string& rel, int lightGroup);
    // Replaces every draw of material 'name' under n (e.g. the screen of an imported TV).
    int swapMaterial(SceneNode* n, const std::string& name, const MaterialPtr& with);

    // Lights
    LocalLight& spot(const char* name, vec3 pos, vec3 dir, float kelvin, float intensity, float innerDeg, float outerDeg,
                     float range, int group, bool shadow = false);
    LocalLight& point(const char* name, vec3 pos, float kelvin, float intensity, float range, int group);
    void downlight(Arch& a, vec3 ceilingPoint, const MaterialPtr& lens, float radius = 0.045f);
};

void buildMaterials(Ctx& c);
void buildArchitecture(Ctx& c, SceneNode* root);
void buildInterior(Ctx& c, SceneNode* root);
void buildSite(Ctx& c, SceneNode* root);

} // namespace sv::villa
