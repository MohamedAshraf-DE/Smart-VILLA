#pragma once
// Scene container: the node hierarchy plus everything the renderer and the
// application need to know about the world (lights, light probes, colliders,
// camera bookmarks, environment map).
#include "scene/Light.h"
#include "scene/SceneNode.h"

#include <functional>
#include <string>
#include <vector>

namespace sv {

// Box-shaped region lit by its own captured light probe (see IBL / Renderer).
struct ProbeVolume {
    std::string name;
    glm::vec3   capturePosition{0.0f};
    AABB        box;
};

struct Collider {
    std::string name;
    AABB box;
    bool enabled = true;
    float trunkRadius = 0.0f;   // positive for tapered mountain trees
};

struct CameraBookmark {
    std::string name;
    glm::vec3   position{0.0f};
    float       yawDeg = 0.0f, pitchDeg = 0.0f;
    float       fovDeg = 60.0f;
};

struct LightGroup {
    std::string name;
    bool  on = false;
    float level = 0.0f;       // animated towards on ? 1 : 0 (smooth dimming)
    float fadeSpeed = 4.0f;   // 1/s
};

// One HDRI sky used by the time-of-day cycle. All skies are loaded and pre-convolved at
// start-up so switching time of day is a smooth cross-fade instead of a reload.
struct SkySetup {
    std::string name;
    std::string hdriPath;
    float intensity = 1.0f;       // multiplier on this HDRI (sky light + background)
    float sunScale = 1.0f;        // multiplier on the sun extracted from it
    // If set, the HDRI is rotated at load so its sun lies in this horizontal direction (x,z)
    // - lets us aim the sunlight through the glazing deliberately.
    bool alignSun = true;
    glm::vec2 sunTargetXZ{0.6f, 0.8f};
    float yawDeg = 0.0f;          // used when alignSun is false (computed when it is true)
};

// Final colour grade, applied in linear light before the tone curve.
struct ColorGrade {
    glm::vec3 whiteBalance{1.0f}; // per-channel gain (warm evenings, cool blue hour)
    float contrast = 1.0f;        // around middle grey, in log space
    float saturation = 1.0f;
};

struct EnvironmentSettings {
    std::vector<SkySetup> skies;
    int   skyA = 0, skyB = 0;     // cross-fade between two skies
    int   overcastSky = -1;       // Phase 8: sky blended in with the rain (overcast light, no sun)
    float skyBlend = 0.0f;        // 0 = A, 1 = B
    float skyIntensity = 1.0f;    // global multiplier on sky radiance
    glm::vec3 skyTint{1.0f};
    float sunIntensityScale = 1.0f;
    float fogDensity = 0.0f;      // exterior aerial perspective
    float emissiveScale = 1.0f;   // lamp shades, LED strips, screens
    // Auto exposure: limits of the metered log2 luminance + bias in stops. The limits
    // are what keeps a night scene looking like night (the camera may not brighten it
    // to middle grey) and a sunny facade from being pulled down to grey.
    float exposureMinLog2 = -5.0f, exposureMaxLog2 = 5.0f, exposureBias = 0.0f;
    ColorGrade grade;
};

// Phase 6 lawn: turf coverage + ground height map for the procedural blades (and the
// mowing stripes on the ground), level of detail and the objects that bend the grass.
struct GrassField {
    int width = 0, depth = 0;
    glm::vec4 rect{0.0f};                      // x0, z0, 1 / width (m), 1 / depth (m)
    std::vector<glm::vec2> map;                // per texel: turf coverage 0..1, ground height (m)
    glm::vec4 lod{7.0f, 26.0f, 29.0f, 2.0f};   // full density to x, then (x / d)^2; faded out from y to z; width x w when thinned
    glm::vec4 benders[4]{};                    // xyz + radius (player feet, car axles); w = 0: unused
};

// Phase 9: what moves the vegetation besides the wind: the walker's feet, and the wake of the
// vehicle (its path over the last seconds, with strengths that swing back to rest).
struct LocalMist {
    glm::vec3 centre{0.0f};
    float inner = 0.0f, outer = 0.0f;   // full strength within, none beyond (m; outer 0 = off)
    float density = 0.0f;               // extinction at full strength (1 / m)
    float cool = 0.0f;                  // 0..1: how far the light turns cooler and greyer
};

struct VegetationWake {
    static constexpr int N = 8;
    glm::vec4 feet{0.0f};       // xyz, radius (0 = none)
    glm::vec4 node[N]{};        // xyz path point at the road, w push strength (-1..1)
    glm::vec4 draft{0.0f};      // xz direction of travel * airflow strength at the vehicle
};

class Scene {
public:
    VegetationWake wake;
    std::vector<glm::vec4> leafTrees;   // Phase 9: maples that shed leaves (xyz ground, w height)
    LocalMist mist;   // Phase 9: a place where the air itself changes (the sign on the mountain road)
    SceneNode root{"root"};
    DirectionalLight sun;
    std::vector<LocalLight> lights;
    std::vector<LightGroup> groups;
    std::vector<ProbeVolume> probes;
    std::vector<Collider> colliders;
    std::vector<std::vector<glm::vec3>> roadsideHulls;
    std::vector<CameraBookmark> bookmarks;
    EnvironmentSettings environment;
    GrassField grass;
    // Phase 6 hotfix: volumes the chase camera stays out of while the car is outside them
    // (the garage bay: through the open door the camera would sit under the header)
    std::vector<AABB> cameraBlockers;
    AABB shadowBounds;             // fine sun-shadow cascade: house + terrace
    AABB siteBounds;               // coarse cascade: whole site (garden, trees, boundary)
    bool sunOverride = false;      // true: the application sets scene.sun itself

    // First-person walking on several levels: the TOP face of each box is a walkable
    // surface (floor slabs, stair treads, terraces, steps). Outside them the ground is
    // terrainHeight(x, z). groundHeight() returns the highest surface under (x, z) that
    // can be stepped onto from 'feetY' (at most maxStep above the feet).
    std::vector<AABB> walkSurfaces;
    std::vector<AABB> staticBoxes;   // every procedural box (export / layout validation only)
    std::function<float(float, float)> terrainHeight;
    // Phase 8: the mountain road. Static triangle collision (the paved road, its walls, ditches
    // and guardrails, authored in Blender) and a fine terrain height field over a square region
    // (x0, z0, step, samples per side; samples = 0: none) that replaces the coarse fields there.
    std::vector<glm::vec3> collisionTriangles;
    std::vector<glm::vec3> barrierTriangles;   // Phase 8.3: guardrails, walls, houses (low friction: the car slides along them)
    glm::vec4 fineTerrain{0.0f};
    // Phase 10: the bay at the top of the mountain road: xy centre (x, z), z half size, w water level (m); z 0 = none
    glm::vec4 bay{0.0f};
    // Textures bound to fixed units for every frame (the forest-floor / road texture sets of the
    // terrain and road shading, which need more maps than one material carries)
    std::vector<std::pair<int, TexturePtr>> globalTextures;
    // Phase 9: sets of equally sized maps bound as one texture array each (layers in order)
    std::vector<std::pair<int, std::vector<TexturePtr>>> textureArrays;
    float groundHeight(float x, float z, float feetY, float maxStep = 0.45f) const;

    int  addGroup(const std::string& name, bool on);
    int  findGroup(const std::string& name) const;
    void setGroup(int g, bool on);
    void toggleGroup(int g) { setGroup(g, !groups[g].on); }

    // Advances light fades. Returns true while something lighting-relevant is still changing.
    bool update(float dt);

    // Set when lighting/geometry changed so captured light probes must be refreshed.
    bool probesDirty = true;
};

} // namespace sv
