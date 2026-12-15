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

    // Phase 5: independent lighting circuits. setRoom() makes 'name' the current circuit
    // (created on first use); lens() / led() return the downlight-lens / LED-strip
    // materials whose emission follows the current circuit.
    int room = -1;
    int setRoom(const std::string& name);
    MaterialPtr lens();
    MaterialPtr led();
    std::map<int, MaterialPtr> lensByGroup, ledByGroup;
};

// ---- Phase 5 interactive builders (VillaInteractive.cpp) -----------------------------
struct HingeSpec {
    const char* key;
    const char* name;
    vec3 hinge;                  // bottom of the hinge line (world)
    float width = 0.96f, height = 2.49f, thick = 0.05f;
    float closedYaw = 0.0f;      // leaf direction from the hinge (degrees, arch::yawQuat)
    float openDeg = 92.0f;       // swing (sign = direction)
    MaterialPtr leaf;            // default oak
    float duration = 1.4f;
    std::string room;            // Smart Home panel section
    bool glassLeaf = false;
    // cabinet / appliance door (fridge, pantry): front faces world +Z when closedYaw = 0
    // (-Z when 180), a vertical bronze pull on the front only, a soft sound, optional light
    // group switched with the door (fridge light) and a pair id (French doors open together)
    bool cabinet = false;
    const char* pair = "";
    int lightGroup = -1;
};
void hingedDoor(Ctx& c, const HingeSpec& s);
// kitchen and bath appliances (VillaInteractive.cpp)
void drawer(Ctx& c, const char* key, vec3 front, float y0, float y1, float z0, float z1, float depth, const std::string& room);
void waterStream(Ctx& c, const char* key, const char* name, vec3 outlet, float length, float spread, const AABB& pick,
                 const std::string& room, float gain);
void slidingGlass(Ctx& c, const char* key, const char* name, float x0, float x1, float y0, float y1, float z, float travel,
                  const std::string& room);
void groupSwitch(Ctx& c, const std::string& key, const std::string& name, int group, const AABB& pick, const std::string& room,
                 bool pickable);
void wallSwitch(Ctx& c, Arch& a, const std::string& room, int group, vec3 p, vec3 normal);
// Wall switches for every room circuit, appliance and outdoor circuits (Smart Home panel).
void buildSmartHome(Ctx& c, SceneNode* root);
glm::vec3 lampColor(float kelvin);   // lamp colour relative to a 3400 K white point (VillaScene.cpp)

void buildMaterials(Ctx& c);
void buildArchitecture(Ctx& c, SceneNode* root);
void buildInterior(Ctx& c, SceneNode* root);
void buildSite(Ctx& c, SceneNode* root);
// Phase 5 world (VillaWorld.cpp): one height function for the estate, road and coast.
constexpr float SEA_LEVEL = -18.0f;
float estateTerrain(float x, float z);   // the Phase 4 garden terrain (VillaSite.cpp)
float worldHeight(float x, float z);
void initLandscape();                    // FastNoise2 noise grid (once)
void buildWorld(Ctx& c, SceneNode* root);
void buildRooftop(Ctx& c, SceneNode* root);   // roof terrace furnishing (VillaWorld.cpp)

// Phase 8: the mountain road north of the estate (MountainWorld.cpp; data from world/export)
constexpr float MOUNTAIN_X0 = -120.0f, MOUNTAIN_X1 = 336.0f, MOUNTAIN_Z0 = -624.0f, MOUNTAIN_Z1 = -48.0f;
bool  initMountain();                          // loads the exported terrain / route (once); false if missing
bool  inMountainRegion(float x, float z);      // inside the mountain terrain mesh (rings skip their cells there)
float mountainHeight(float x, float z, float h);   // base height -> with the mountain relief and the graded road
void  setMountainEnabled(bool on);             // off while exporting the base landscape for the design scripts
void  buildMountain(Ctx& c, SceneNode* root, const MaterialPtr& terrainMat);

} // namespace sv::villa
