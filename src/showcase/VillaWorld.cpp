// Phase 5: the world around the estate - coastal landscape, the sea, the road loop, the
// estate boundary with its gates, street lighting, landscape planting and the
// neighbouring villas.
//
// Height of the ground (GRAPHICS_MATH.md section 21) is one function, used by the render
// meshes, the physics height fields, the walker and every placement:
//
//   h = mix(landscape, estate, wE)        wE = 1 - smoothstep(0, 8, distance outside the estate)
//   h = mix(h, road(z), wR)               wR = 1 - smoothstep(4.5, 12, |sdf_road|)   (outside only)
//   h = mix(h, -0.02, wD)                 driveway corridor
//
//   landscape = coastal profile(distance to the shoreline)    -> beach, sea floor, plateau
//             + hills(north) * (0.5 + 0.5 n) + relief * n     n = FastNoise2 FBm (OpenSimplex2)
//
// The road centreline is a rounded rectangle; its signed distance field (Inigo Quilez's
// rounded-box SDF) gives every point's distance to the road, so the terrain is flattened
// exactly under the asphalt and blends into the landscape on embankments.
#include "showcase/VillaInternal.h"

#include "audio/Audio.h"
#include "core/Log.h"
#include "core/Timer.h"

#include <FastNoise/FastNoise_C.h>   // C API: no FastSIMD headers needed

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace sv::villa {

namespace {

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float hash2(float x, float z) {
    float h = std::sin(x * 127.1f + z * 311.7f) * 43758.5453f;
    return h - std::floor(h);
}

// ---- FastNoise2 landscape noise, sampled once into a 4 m grid ---------------------------
constexpr int kN = 1024;
constexpr float kStep = 4.0f, kOrigin = -2048.0f;
std::vector<float> g_noise;
std::vector<float> g_noiseSmooth;   // the same field without its short wavelengths (drivable surroundings)

// Refinement pass: bicubic Catmull-Rom instead of bilinear. Bilinear interpolation is only
// C0: the slope jumped at every 4 m grid line (up to ~4 %), invisible on the 4 m render mesh
// but a kick of v * 4 % to every wheel - a continuous 3-4 Hz bounce off road. Catmull-Rom
// passes through the same samples (the hills are unchanged) and is C1: the slope is
// continuous, so the ground under the wheels is as smooth as it looks.
float sampleGrid(const std::vector<float>& g, float x, float z) {
    float fx = std::clamp((x - kOrigin) / kStep, 1.0f, kN - 2.001f), fz = std::clamp((z - kOrigin) / kStep, 1.0f, kN - 2.001f);
    int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    float tx = fx - ix, tz = fz - iz;
    auto cr = [](float p0, float p1, float p2, float p3, float t) {
        return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    };
    float row[4];
    for (int j = 0; j < 4; ++j) {
        const float* r = &g[static_cast<size_t>(iz - 1 + j) * kN + ix - 1];
        row[j] = cr(r[0], r[1], r[2], r[3], tx);
    }
    return cr(row[0], row[1], row[2], row[3], tz);
}

// Refinement pass: within ~140 m of the estate (the ground a car can reach) the relief comes
// from the field low-passed by a Gaussian of sigma 6 m. FBm's top octaves (13 and 28 m
// wavelengths) made hummocks of 10-30 cm that read as flat lawn under the grass but, at
// 12-15 m/s, drove the body at v^2 h'' ~ 7 m/s^2 and over the crests off its springs. The
// filter keeps 82 % of the 59 m octave and 95 % of the longer ones (hills and natural slopes
// stay), 40 % of the 28 m octave and 1.5 % of the 13 m one; full detail returns by 260 m,
// beyond the drivable ground, where the hills and the coast are seen from afar.
float noiseAt(float x, float z) {
    if (g_noise.empty()) return 0.0f;
    float w = smoothstep(140.0f, 260.0f, std::sqrt(x * x + z * z));
    if (w >= 1.0f || g_noiseSmooth.empty()) return sampleGrid(g_noise, x, z);
    float sm = sampleGrid(g_noiseSmooth, x, z);
    return w <= 0.0f ? sm : sm + (sampleGrid(g_noise, x, z) - sm) * w;
}

// ---- road loop: rounded rectangle centreline --------------------------------------------
constexpr float RCX = 0.0f, RCZ = 2.0f, RHX = 31.5f, RHZ = 48.0f, RR = 12.0f, ROAD_HALF = 3.5f;
float roadSdf(float x, float z) {   // signed distance to the centreline (> 0 outside the loop)
    float qx = std::abs(x - RCX) - (RHX - RR), qz = std::abs(z - RCZ) - (RHZ - RR);
    float ox = std::max(qx, 0.0f), oz = std::max(qz, 0.0f);
    return std::sqrt(ox * ox + oz * oz) + std::min(std::max(qx, qz), 0.0f) - RR;
}
float roadHeight(float z) { return -0.02f - 3.98f * smoothstep(-40.0f, 55.0f, z); }

float coastZ(float x) { return 118.0f + 22.0f * std::sin(x * 0.0062f + 0.9f) + 9.0f * std::sin(x * 0.019f + 2.0f) + 4.0f * std::sin(x * 0.047f); }

float landscape(float x, float z) {
    float d = coastZ(x) - z;   // > 0 inland
    float n = noiseAt(x, z);
    float base = -2.5f - 17.5f * (1.0f - smoothstep(4.0f, 75.0f, d));
    if (d < 4.0f) base = std::max(-70.0f, -20.0f - 0.12f * (4.0f - d));   // the sea floor falls away offshore
    base += 3.0f * smoothstep(-20.0f, -80.0f, z);                         // the plateau rises inland
    float r = std::sqrt(x * x + z * z);
    float hills = (34.0f + 26.0f * n) * smoothstep(70.0f, 420.0f, -z) + (10.0f + 10.0f * n) * smoothstep(160.0f, 500.0f, std::abs(x)) * smoothstep(-10.0f, 40.0f, d);
    float relief = n * (1.5f + 7.0f * smoothstep(80.0f, 320.0f, r)) * smoothstep(-6.0f, 14.0f, d);
    return base + hills + relief;
}

const MaterialPtr& matOr(const MaterialPtr& a, const MaterialPtr& b) { return a ? a : b; }

} // namespace

// Phase 10.2: the road loop, the driveway with its forecourt, and the garage (where a crashed car may be put back)
bool onEstateRoad(float x, float z) {
    return std::abs(roadSdf(x, z)) < ROAD_HALF || (x > 10.8f && x < GX1 && z > -43.4f && z < -14.0f) || (x > 3.5f && x < GX1 && z > -14.4f && z < Z0) ||
           (x > GX0 && x < GX1 && z >= Z0 && z < GZ1);
}

// FastNoise2 node graph built through its C API by metadata name (FBm over OpenSimplex2).
namespace {
std::string squash(const char* t) {
    std::string r;
    for (; t && *t; ++t)
        if (*t != ' ' && *t != '_') r += static_cast<char>(std::tolower(static_cast<unsigned char>(*t)));
    return r;
}
int fnNode(const char* name) {
    for (int i = 0; i < fnGetMetadataCount(); ++i)
        if (squash(fnGetMetadataName(i)) == squash(name)) return i;
    return -1;
}
void fnFloat(void* node, int id, const char* var, float v) {
    for (int i = 0; i < fnGetMetadataVariableCount(id); ++i)
        if (squash(fnGetMetadataVariableName(id, i)) == squash(var)) { fnSetVariableFloat(node, i, v); return; }
    // "hybrid" inputs (e.g. FBm Gain) take a constant or a generator node
    for (int i = 0; i < fnGetMetadataHybridCount(id); ++i)
        if (squash(fnGetMetadataHybridName(id, i)) == squash(var)) { fnSetHybridFloat(node, i, v); return; }
    LOG_WARN("FastNoise2: %s has no variable '%s'", fnGetMetadataName(id), var);
}
void fnInt(void* node, int id, const char* var, int v) {
    for (int i = 0; i < fnGetMetadataVariableCount(id); ++i)
        if (squash(fnGetMetadataVariableName(id, i)) == squash(var)) { fnSetVariableIntEnum(node, i, v); return; }
    LOG_WARN("FastNoise2: %s has no variable '%s'", fnGetMetadataName(id), var);
}
} // namespace

void initLandscape() {
    if (!g_noise.empty()) return;
    Timer t;
    int idS = fnNode("Simplex"), idF = fnNode("FractalFBm");   // v1.1: "Simplex" is OpenSimplex2
    if (idS < 0 || idF < 0) {
        std::string names;
        for (int i = 0; i < fnGetMetadataCount(); ++i) names += std::string(fnGetMetadataName(i)) + ", ";
        LOG_WARN("FastNoise2: nodes not found (OpenSimplex2 %d, FractalFBm %d) - flat landscape. Nodes: %s", idS, idF, names.c_str());
        return;
    }
    void* simplex = fnNewFromMetadata(idS, ~0u);
    void* fbm = fnNewFromMetadata(idF, ~0u);
    fnFloat(simplex, idS, "Feature Scale", 260.0f);   // hills ~260 m across
    fnInt(fbm, idF, "Octaves", 5);
    fnFloat(fbm, idF, "Gain", 0.5f);
    fnFloat(fbm, idF, "Lacunarity", 2.1f);
    bool linked = false;
    for (int i = 0; i < fnGetMetadataNodeLookupCount(idF); ++i)
        if (squash(fnGetMetadataNodeLookupName(idF, i)) == "source") linked = fnSetNodeLookup(fbm, i, simplex);
    g_noise.resize(static_cast<size_t>(kN) * kN);
    float mm[2] = {0, 0};
    fnGenUniformGrid2D(linked ? fbm : simplex, g_noise.data(), kOrigin, kOrigin, kN, kN, kStep, kStep, 1337, mm);
    const float norm = 1.0f / std::max({std::abs(mm[0]), std::abs(mm[1]), 1.0f});   // FBm sums octaves: back to -1..1
    for (float& v : g_noise) v *= norm;
    fnDeleteNodeRef(fbm);
    fnDeleteNodeRef(simplex);
    {   // separable Gaussian, sigma 1.5 cells (6 m), radius 5 cells
        float k[11], ks = 0.0f;
        for (int i = -5; i <= 5; ++i) ks += k[i + 5] = std::exp(-0.5f * (i / 1.5f) * (i / 1.5f));
        for (float& v : k) v /= ks;
        std::vector<float> tmp(g_noise.size());
        g_noiseSmooth.resize(g_noise.size());
        for (int z = 0; z < kN; ++z)
            for (int x = 0; x < kN; ++x) {
                float a = 0.0f;
                for (int i = -5; i <= 5; ++i) a += k[i + 5] * g_noise[static_cast<size_t>(z) * kN + std::clamp(x + i, 0, kN - 1)];
                tmp[static_cast<size_t>(z) * kN + x] = a;
            }
        for (int z = 0; z < kN; ++z)
            for (int x = 0; x < kN; ++x) {
                float a = 0.0f;
                for (int i = -5; i <= 5; ++i) a += k[i + 5] * tmp[static_cast<size_t>(std::clamp(z + i, 0, kN - 1)) * kN + x];
                g_noiseSmooth[static_cast<size_t>(z) * kN + x] = a;
            }
    }
    LOG_INFO("landscape: FastNoise2 FBm(OpenSimplex2) %dx%d grid at %.0f m in %.1f ms (range %.2f..%.2f, SIMD level %u)", kN, kN, kStep,
             t.elapsed() * 1000.0, mm[0], mm[1], 0u);
    initMountain();   // Phase 8: the mountain road's terrain is part of the height function
}

// Phase 6 hotfix: the lawn meets the paving flush. The paving (entrance court, forecourt,
// driveway) is laid at y = 0 while the estate lawn lies at -0.15, which left a 15-18 cm
// vertical step along the paving edges: hidden by the grass, but a wheel running off it
// hung in the air (8.6 cm of droop) and the car dropped hard. Like a laid turf edge the
// ground now sits 1.5 cm below the paving within 0.3 m of it and eases back to the lawn
// level over the next 2.5 m (a 6 % grade, which the suspension absorbs).
namespace {
float pavingDistance(float x, float z) {
    auto rect = [&](float x0, float x1, float z0, float z1) {
        float dx = std::max({x0 - x, x - x1, 0.0f}), dz = std::max({z0 - z, z - z1, 0.0f});
        return std::sqrt(dx * dx + dz * dz);
    };
    return std::min({rect(-4.2f, 3.0f, -9.6f, -6.0f),       // entrance court
                     rect(3.0f, 16.5f, -14.4f, -6.0f),      // forecourt
                     rect(10.6f, 16.5f, -42.6f, -14.4f)});  // driveway to the gate
}
float flushWithPaving(float x, float z, float h) {
    if (x < -8.0f || x > 21.0f || z < -46.0f || z > -5.9f) return h;
    float w = 1.0f - smoothstep(0.3f, 2.8f, pavingDistance(x, z));
    return h + (-0.015f - h) * w;
}
} // namespace

float worldHeight(float x, float z) {
    float est = flushWithPaving(x, z, estateTerrain(x, z));
    float dOut = std::max({std::abs(x) - 23.5f, -38.0f - z, z - 35.5f, 0.0f});
    if (dOut <= 0.0f && !(std::abs(x - 13.55f) < 6.0f && z < -12.0f)) return est;
    float h = dOut > 8.0f ? landscape(x, z) : est + (landscape(x, z) - est) * smoothstep(0.0f, 8.0f, dOut);
    float sdf = std::abs(roadSdf(x, z));
    float wR = (1.0f - smoothstep(4.5f, 12.0f, sdf)) * smoothstep(0.0f, 1.5f, dOut);
    h += (roadHeight(z) - h) * wR;
    float wD = (1.0f - smoothstep(3.6f, 6.0f, std::abs(x - 13.55f))) * smoothstep(-48.0f, -45.0f, z) * (1.0f - smoothstep(-16.0f, -12.0f, z));
    h += (-0.02f - h) * wD;
    return mountainHeight(x, z, flushWithPaving(x, z, h));
}

// ------------------------------------------------------------------------------------------
namespace {

// Smooth-shaded terrain patch: vertices shared per grid point, normals from the height
// function's central differences; optional skirts hide the T-junction cracks where a
// finer ring meets a coarser one. Only patch edges on the ring's outer boundary (|x| or |z|
// = ringHalf) need them: neighbouring patches of one ring share their edge vertices exactly.
std::shared_ptr<Mesh> terrainPatch(float x0, float z0, int nx, int nz, float step, const std::function<bool(float, float)>& skip,
                                   bool skirts, size_t& tris, float ringHalf) {
    std::vector<Vertex> v;
    std::vector<uint32_t> idx;
    v.reserve(static_cast<size_t>(nx + 1) * (nz + 1));
    const float e = std::max(step * 0.5f, 0.4f);
    for (int iz = 0; iz <= nz; ++iz)
        for (int ix = 0; ix <= nx; ++ix) {
            float x = x0 + ix * step, z = z0 + iz * step;
            Vertex q;
            q.position = {x, worldHeight(x, z), z};
            // Phase 10: the hills' outer edge follows the straight edges of the 120 m ring beyond it; where
            // the far ridges curve the two parted and the sky showed through
            if (step == 24.0f) {
                const bool ex = std::abs(std::abs(x) - ringHalf) < 0.1f, ez = std::abs(std::abs(z) - ringHalf) < 0.1f;
                if (ex != ez) {
                    const float s = ex ? z : x, s0 = std::floor(s / 120.0f) * 120.0f, t = (s - s0) / 120.0f;
                    auto h = [&](float q) { return ex ? worldHeight(x, q) : worldHeight(q, z); };
                    q.position.y = h(s0) + (h(s0 + 120.0f) - h(s0)) * t;
                }
            }
            glm::vec3 n(worldHeight(x - e, z) - worldHeight(x + e, z), 2.0f * e, worldHeight(x, z - e) - worldHeight(x, z + e));
            q.normal = glm::normalize(n);
            q.uv = {x, -z};
            q.tangent = {1, 0, 0, 1};
            v.push_back(q);
        }
    auto at = [&](int ix, int iz) { return static_cast<uint32_t>(iz * (nx + 1) + ix); };
    for (int iz = 0; iz < nz; ++iz)
        for (int ix = 0; ix < nx; ++ix) {
            if (skip && skip(x0 + (ix + 0.5f) * step, z0 + (iz + 0.5f) * step)) continue;
            uint32_t a = at(ix, iz), b = at(ix + 1, iz), c = at(ix + 1, iz + 1), d = at(ix, iz + 1);
            idx.insert(idx.end(), {a, d, c, a, c, b});
        }
    if (skirts) {
        auto skirt = [&](int ax, int az, int bx, int bz) {   // both windings: visible from either side
            Vertex A = v[at(ax, az)], B = v[at(bx, bz)];
            Vertex A2 = A, B2 = B;
            A2.position.y -= step * 1.5f;
            B2.position.y -= step * 1.5f;
            uint32_t base = static_cast<uint32_t>(v.size());
            v.insert(v.end(), {A, B, B2, A2});
            idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3, base, base + 2, base + 1, base, base + 3, base + 2});
        };
        auto outer = [&](float c) { return std::abs(std::abs(c) - ringHalf) < step * 0.25f; };
        const float x1 = x0 + nx * step, z1 = z0 + nz * step;
        for (int i = 0; i < nx; ++i) {
            if (outer(z0)) skirt(i, 0, i + 1, 0);
            if (outer(z1)) skirt(i, nz, i + 1, nz);
        }
        for (int i = 0; i < nz; ++i) {
            if (outer(x0)) skirt(0, i, 0, i + 1);
            if (outer(x1)) skirt(nx, i, nx, i + 1);
        }
    }
    if (idx.empty()) return nullptr;
    tris += idx.size() / 3;
    auto m = std::make_shared<Mesh>();
    m->upload(v, idx);
    return m;
}

} // namespace

void buildWorld(Ctx& c, SceneNode* root) {
    Mats& m = c.m;
    Scene& s = c.scene;
    Timer timer;

    // ======================================================= materials
    auto terrainMat = std::make_shared<Material>(*m.grass);
    terrainMat->name = "landscape (grass / meadow / rock / sand)";
    terrainMat->shading = ShadingModel::Terrain;
    terrainMat->waterLevel = SEA_LEVEL;
    terrainMat->caustics = 0.0f;
    terrainMat->lawnStripes = true;   // Phase 6: mowing stripes where the turf map says lawn

    auto sea = std::make_shared<Material>(*m.water);
    sea->name = "sea";
    sea->shading = ShadingModel::Sea;
    sea->waterLevel = SEA_LEVEL;
    sea->caustics = 0.0f;
    sea->waterAbsorption = vec3(0.32f, 0.075f, 0.045f);   // clear Mediterranean water: red goes first
    sea->waterScatter = vec3(0.006f, 0.045f, 0.06f);
    sea->waterGlowGroup = -1;
    sea->waterGlow = vec3(0.0f);

    // asphalt: a fine-aggregate scan (Poly Haven clean_pebbles at 0.5 m) darkened to bitumen grey
    auto asphalt = c.mf.polyHaven("clean_pebbles", 0.5f);
    asphalt->name = "asphalt";
    asphalt->baseColor = glm::vec4(0.26f, 0.26f, 0.27f, 1.0f);
    asphalt->roughness = 1.0f;
    asphalt->normalScale = 0.35f;
    asphalt->macroVariation = 0.5f;
    auto paint = c.mf.plain("road paint", vec3(0.75f, 0.74f, 0.70f), 0.6f);
    auto kerb = matOr(m.limestone, m.concrete);
    auto streetLens = std::make_shared<Material>(*m.ledExterior);
    streetLens->name = "street lamp lens";
    streetLens->lightGroup = c.v.groupStreet;
    streetLens->emissiveIntensity = 40.0f;
    auto distantGlass = c.mf.plain("distant glazing", vec3(0.02f, 0.025f, 0.03f), 0.06f);

    // ======================================================= terrain rings
    {
        SceneNode* tn = root->addChild("terrain (FastNoise2 landscape)");
        size_t tris = 0;
        int patches = 0;
        auto ring = [&](float half, float step, float holeHalf, int chunkCells, bool skirts, const std::function<bool(float, float)>& extra) {
            int cells = static_cast<int>(std::lround(2.0f * half / step));
            for (int cz = 0; cz < cells; cz += chunkCells)
                for (int cx = 0; cx < cells; cx += chunkCells) {
                    float x0 = -half + cx * step, z0 = -half + cz * step;
                    int nx = std::min(chunkCells, cells - cx), nz = std::min(chunkCells, cells - cz);
                    float x1 = x0 + nx * step, z1 = z0 + nz * step;
                    if (holeHalf > 0 && x0 >= -holeHalf && x1 <= holeHalf && z0 >= -holeHalf && z1 <= holeHalf) continue;
                    auto skip = [&](float x, float z) { return (holeHalf > 0 && std::abs(x) < holeHalf && std::abs(z) < holeHalf) || (extra && extra(x, z)); };
                    auto mesh = terrainPatch(x0, z0, nx, nz, step, skip, skirts, tris, half);
                    if (mesh) { tn->addMesh(mesh, terrainMat); ++patches; }
                }
        };
        auto platform = [](float x, float z) { return (x > TX0 - 1e-3f && x < TX1 + 1e-3f && z > TZ0 - 1e-3f && z < TZ1 + 1e-3f) || inMountainRegion(x, z); };
        auto mountain = [](float x, float z) { return inMountainRegion(x, z); };   // Phase 8: its own mesh (MountainWorld.cpp)
        ring(72.0f, 1.2f, 0.0f, 30, true, platform);      // the estate and the road: fine
        ring(408.0f, 4.0f, 72.0f, 34, true, mountain);    // landscape
        ring(2400.0f, 24.0f, 408.0f, 25, true, mountain); // hills and coast to the horizon
        ring(7200.0f, 120.0f, 2400.0f, 20, false, nullptr);
        LOG_INFO("terrain: %d patches, %.0fk triangles (1.2 / 4 / 24 / 120 m rings)", patches, tris / 1000.0);
    }
    buildMountain(c, root, terrainMat);   // Phase 8: the mountain road and its terrain

    // ======================================================= the sea
    {
        Arch a(s, &c.v.proceduralTriangles);
        MeshBuilder& g = a.of(sea);
        const float R = 9000.0f, step = 600.0f;
        for (float z = -R; z < R; z += step)
            for (float x = -R; x < R; x += step) {
                if (x + step < -2400.0f && z + step < 60.0f) continue;   // far inland (north-west) - never visible
                g.addQuad({x, SEA_LEVEL, z + step}, {x + step, SEA_LEVEL, z + step}, {x + step, SEA_LEVEL, z}, {x, SEA_LEVEL, z},
                          {x, -z - step}, {x + step, -z - step}, {x + step, -z}, {x, -z});
            }
        a.flush(root->addChild("sea"));
    }

    // ======================================================= road loop
    Arch a(s, &c.v.proceduralTriangles);
    struct RP { vec2 p, n; };   // centreline point + outward normal
    std::vector<RP> path;
    {
        const float sx = RHX - RR, sz = RHZ - RR;
        auto straight = [&](vec2 from, vec2 to, vec2 n) {
            float L = glm::length(to - from);
            int k = std::max(1, static_cast<int>(L / 3.0f));
            for (int i = 0; i < k; ++i) path.push_back({from + (to - from) * (static_cast<float>(i) / k), n});
        };
        auto arc = [&](vec2 cen, float a0, float a1) {
            int k = 12;
            for (int i = 0; i < k; ++i) {
                float t = glm::radians(a0 + (a1 - a0) * i / k);
                vec2 n{std::cos(t), std::sin(t)};
                path.push_back({cen + n * RR, n});
            }
        };
        vec2 C{RCX, RCZ};
        straight(C + vec2(-sx, -RHZ), C + vec2(sx, -RHZ), {0, -1});
        arc(C + vec2(sx, -sz), -90.0f, 0.0f);
        straight(C + vec2(RHX, -sz), C + vec2(RHX, sz), {1, 0});
        arc(C + vec2(sx, sz), 0.0f, 90.0f);
        straight(C + vec2(sx, RHZ), C + vec2(-sx, RHZ), {0, 1});
        arc(C + vec2(-sx, sz), 90.0f, 180.0f);
        straight(C + vec2(-RHX, sz), C + vec2(-RHX, -sz), {-1, 0});
        arc(C + vec2(-sx, -sz), 180.0f, 270.0f);
    }
    {
        MeshBuilder& road = a.of(asphalt);
        MeshBuilder& lines = a.of(paint);
        MeshBuilder& kb = a.of(kerb);
        // horizontal quads: the path runs anticlockwise seen from above, so the corner order is reversed
        auto up = [](MeshBuilder& b, vec3 p0, vec3 p1, vec3 p2, vec3 p3, vec2 t0, vec2 t1, vec2 t2, vec2 t3) { b.addQuad(p0, p3, p2, p1, t0, t3, t2, t1); };
        float along = 0.0f;
        for (size_t i = 0; i < path.size(); ++i) {
            const RP& A = path[i];
            const RP& B = path[(i + 1) % path.size()];
            float seg = glm::length(B.p - A.p);
            auto P = [&](const RP& r, float off, float lift) {
                vec2 q = r.p + r.n * off;
                return vec3(q.x, roadHeight(q.y) + lift, q.y);
            };
            // asphalt (counter-clockwise from above: the path runs clockwise seen from +Y with outward normals)
            up(road, P(A, -ROAD_HALF, 0.02f), P(A, ROAD_HALF, 0.02f), P(B, ROAD_HALF, 0.02f), P(B, -ROAD_HALF, 0.02f),
                         {along, -ROAD_HALF}, {along, ROAD_HALF}, {along + seg, ROAD_HALF}, {along + seg, -ROAD_HALF});
            // edge lines and a dashed centre line (3 m dash, 6 m gap)
            for (float off : {-ROAD_HALF + 0.25f, ROAD_HALF - 0.37f})
                up(lines, P(A, off, 0.035f), P(A, off + 0.12f, 0.035f), P(B, off + 0.12f, 0.035f), P(B, off, 0.035f), {0, 0}, {0, 0}, {0, 0}, {0, 0});
            if (std::fmod(along, 9.0f) < 3.0f)
                up(lines, P(A, -0.06f, 0.035f), P(A, 0.06f, 0.035f), P(B, 0.06f, 0.035f), P(B, -0.06f, 0.035f), {0, 0}, {0, 0}, {0, 0}, {0, 0});
            // kerbs: 15 cm upstand both sides (top + the face towards the road)
            for (float sgn : {-1.0f, 1.0f}) {
                if (sgn < 0 && A.n.y < -0.9f && A.p.x > 9.8f && A.p.x < 17.2f) continue;   // dropped kerb at the driveway
                if (sgn > 0 && A.n.y < -0.9f && A.p.x > 4.0f && A.p.x < 23.1f && inMountainRegion(13.55f, -60.0f)) continue;   // Phase 8: the mountain road junction
                float o0 = sgn * ROAD_HALF, o1 = sgn * (ROAD_HALF + 0.18f);
                if (sgn < 0) std::swap(o0, o1);
                up(kb, P(A, o0, 0.15f), P(A, o1, 0.15f), P(B, o1, 0.15f), P(B, o0, 0.15f), {along, o0}, {along, o1}, {along + seg, o1}, {along + seg, o0});
                float of = sgn * ROAD_HALF;
                if (sgn > 0) kb.addQuad(P(A, of, 0.0f), P(B, of, 0.0f), P(B, of, 0.15f), P(A, of, 0.15f), {along, 0}, {along + seg, 0}, {along + seg, 0.15f}, {along, 0.15f});
                else kb.addQuad(P(B, of, 0.0f), P(A, of, 0.0f), P(A, of, 0.15f), P(B, of, 0.15f), {along + seg, 0}, {along, 0}, {along, 0.15f}, {along + seg, 0.15f});
            }
            along += seg;
        }
        // the driveway crosses the inner kerb: a dropped kerb (flush) where it joins
        a.box(m.driveway, {10.6f, roadHeight(-42.5f), -43.4f}, {16.5f, roadHeight(-42.5f) + 0.03f, -42.4f}, arch::None, MeshBuilder::PosY);
        LOG_INFO("road loop: %.0f m, 7 m wide, %zu sections", along, path.size());
    }
    // street lights on the outer verge, every ~26 m, plus the driveway
    {
        float along = 0.0f, next = 6.0f;
        int n = 0;
        auto lamp = [&](vec3 base, vec2 towards, const char* name) {
            a.of(m.blackMetal).addCylinder(base - vec3(0, 0.3f, 0), 0.075f, 6.3f, 12, true);
            vec3 head = base + vec3(towards.x * 1.3f, 6.0f, towards.y * 1.3f);
            vec3 h0 = glm::min(base + vec3(0, 5.92f, 0), head - vec3(0.05f)), h1 = glm::max(base + vec3(0, 6.02f, 0), head + vec3(0.05f));
            a.box(m.blackMetal, {std::min(h0.x, h1.x) - 0.04f, h0.y, std::min(h0.z, h1.z) - 0.04f}, {std::max(h0.x, h1.x) + 0.04f, h1.y + 0.04f, std::max(h0.z, h1.z) + 0.04f});
            a.box(m.blackMetal, head + vec3(-0.28f, -0.06f, -0.14f), head + vec3(0.28f, 0.06f, 0.14f));
            a.box(streetLens, head + vec3(-0.24f, -0.075f, -0.1f), head + vec3(0.24f, -0.06f, 0.1f));
            c.spot(name, head - vec3(0, 0.1f, 0), {towards.x * 0.25f, -1.0f, towards.y * 0.25f}, 3200.0f, 10.0f, 30.0f, 66.0f, 18.0f, c.v.groupStreet);
            a.collider("lamp post", base - vec3(0.12f, 0.3f, 0.12f), base + vec3(0.12f, 6.0f, 0.12f));
            ++n;
        };
        for (size_t i = 0; i < path.size(); ++i) {
            const RP& A = path[i];
            const RP& B = path[(i + 1) % path.size()];
            float seg = glm::length(B.p - A.p);
            if (along >= next) {
                vec2 q = A.p + A.n * (ROAD_HALF + 0.9f);
                if (inMountainRegion(q.x, q.y) && std::abs(q.x - 13.55f) < 11.0f) { next += 26.0f; along += seg; continue; }   // the junction
                lamp({q.x, roadHeight(q.y), q.y}, -A.n, "street light");
                next += 26.0f;
            }
            along += seg;
        }
        for (float z : {-31.0f, -22.0f}) lamp({17.3f, worldHeight(17.3f, z), z}, {-1, 0}, "driveway light");
        LOG_INFO("street lighting: %d lamps", n);
    }

    // ======================================================= estate boundary + gates
    // North: a white-render wall with a travertine coping (hedge behind it), the sliding
    // vehicle gate (7.6 m, slides west along the outside face) and a pedestrian gate.
    const float WZ0 = -38.0f, WZ1 = -37.72f, TOP = 1.35f;
    auto wallRun = [&](float x0, float x1) {
        for (float x = x0; x < x1 - 1e-3f; x += 2.0f) {
            float xb = std::min(x + 2.0f, x1);
            float g = std::min(worldHeight(x, -37.86f), worldHeight(xb, -37.86f));
            a.box(m.render, {x, g - 0.4f, WZ0}, {xb, TOP - 0.05f, WZ1}, arch::Collide);
        }
        a.box(m.deck, {x0 - 0.02f, TOP - 0.05f, WZ0 - 0.04f}, {x1 + 0.02f, TOP, WZ1 + 0.04f});
    };
    auto pillar = [&](float x0, float x1, bool lantern) {
        float g = worldHeight((x0 + x1) * 0.5f, -37.86f);
        a.box(m.render, {x0, g - 0.4f, WZ0 - 0.12f}, {x1, 2.05f, WZ1 + 0.12f}, arch::Collide);
        a.box(m.deck, {x0 - 0.04f, 2.05f, WZ0 - 0.16f}, {x1 + 0.04f, 2.12f, WZ1 + 0.16f});
        if (lantern) {   // a low lantern on the cap, and a down-light washing the pillar face
            vec3 p{(x0 + x1) * 0.5f, 2.12f, (WZ0 + WZ1) * 0.5f};
            a.box(m.bronze, p + vec3(-0.11f, 0.0f, -0.11f), p + vec3(0.11f, 0.34f, 0.11f));
            a.box(m.ledExterior, p + vec3(-0.085f, 0.06f, -0.115f), p + vec3(0.085f, 0.28f, 0.115f));
            c.point("gate lantern", p + vec3(0, 0.2f, 0), 2700.0f, 0.5f, 6.0f, c.v.groupExterior);
            c.spot("gate pillar wash", {p.x, 1.95f, WZ0 - 0.3f}, {0, -1, 0.05f}, 2700.0f, 1.6f, 15.0f, 40.0f, 4.0f, c.v.groupExterior);
        }
    };
    wallRun(-23.75f, 9.2f);
    pillar(9.2f, 9.8f, true);
    pillar(17.4f, 18.0f, true);
    pillar(19.1f, 19.6f, false);
    wallRun(19.6f, 23.75f);
    a.box(m.bronze, {19.15f, 1.1f, WZ0 - 0.14f}, {19.4f, 1.45f, WZ0 - 0.12f});   // intercom / keypad panel
    // boundary hedge rows block walking out (the hedges themselves have no colliders)
    a.collider("west boundary", {-24.2f, -2.0f, -38.0f}, {-22.9f, 3.0f, 35.6f});
    a.collider("east boundary", {22.9f, -2.0f, -38.0f}, {24.2f, 3.0f, 35.6f});
    a.collider("south boundary", {-24.2f, -2.0f, 34.4f}, {24.2f, 3.0f, 35.6f});
    {   // sliding gate: bronze frame + vertical slats; slides west behind the wall's outside face
        SceneNode* gate = root->addChild("main gate");
        const float gx0 = 9.8f, gw = 7.6f, gh = 1.85f, gz = WZ0 - 0.16f;
        float g0 = worldHeight(13.6f, -38.0f);
        gate->transform.position = {gx0, g0 + 0.04f, gz};
        Arch ga(s, &c.v.proceduralTriangles);
        ga.box(m.bronze, {0, 0, -0.04f}, {gw, 0.08f, 0.04f});
        ga.box(m.bronze, {0, gh - 0.08f, -0.04f}, {gw, gh, 0.04f});
        ga.box(m.bronze, {0, 0, -0.04f}, {0.08f, gh, 0.04f});
        ga.box(m.bronze, {gw - 0.08f, 0, -0.04f}, {gw, gh, 0.04f});
        for (float x = 0.16f; x < gw - 0.1f; x += 0.13f) ga.box(m.bronze, {x, 0.08f, -0.025f}, {x + 0.07f, gh - 0.08f, 0.025f});
        ga.flush(gate);
        s.colliders.push_back({"main gate", AABB{{gx0, g0, gz - 0.05f}, {gx0 + gw, g0 + gh, gz + 0.05f}}});
        Interactive it;
        it.name = "Main gate";
        it.key = "gate";
        it.node = gate;
        it.duration = 7.0f;
        it.room = "Estate";
        it.apply = [gx0, gw](SceneNode& n, float e) { n.transform.position.x = gx0 - (gw - 0.25f) * e; };
        it.pickBox = AABB{{gx0, g0, gz - 1.5f}, {gx0 + gw, g0 + 2.4f, gz + 2.0f}};
        it.colliderIndex = static_cast<int>(s.colliders.size()) - 1;
        it.colliderOpenThreshold = 0.92f;
        it.hasCollisionBox = true;
        it.localCollision = AABB{{0.0f, 0.0f, -0.05f}, {gw, gh, 0.05f}};
        it.onSwitch = [](Interactive&, bool) { audio::play(audio::Sfx::GateMotor, 0.9f); };
        c.animator.add(it);
    }
    {   // pedestrian gate (hinged, opens inwards)
        float g = worldHeight(18.5f, -37.86f);
        HingeSpec hs{"wicket", "Pedestrian gate", {18.03f, g, -37.86f}, 1.04f, 1.95f, 0.05f, 0.0f, -95.0f, m.bronze, 1.3f, "Estate"};
        hingedDoor(c, hs);
    }
    // the garage door is controlled from the panel / remote as well
    if (Interactive* gd = c.animator.find("garage")) gd->room = "Garage";

    // ======================================================= landscape planting
    {
        int trees = 0, shrubs = 0, rocks = 0;
        const std::vector<float> bands{0.0f, 10.0f, 22.0f, 55.0f, 1e9f};
        auto lodTree = [&](const char* id, vec3 p, float yaw, float sc) {
            std::string b = std::string(id).rfind("tree_small", 0) == 0 ? std::string("models/") + id + "_lod/" + id + "_lod"
                                                                         : std::string("models/prepared/") + id + "_lod";
            if (c.placeLod({b + "0.glb", b + "1.glb", b + "2.glb", b + "2.glb#far"}, bands, p, yaw, sc, "tree")) ++trees;
        };
        auto slopeAt = [](float x, float z) {
            float dx = worldHeight(x + 2, z) - worldHeight(x - 2, z), dz = worldHeight(x, z + 2) - worldHeight(x, z - 2);
            return std::sqrt(dx * dx + dz * dz) / 4.0f;
        };
        for (float z = -520.0f; z < 260.0f; z += 11.0f)
            for (float x = -520.0f; x < 520.0f; x += 11.0f) {
                float px = x + (hash2(x, z) - 0.5f) * 10.0f, pz = z + (hash2(z, x + 1.7f) - 0.5f) * 10.0f;
                float r = std::sqrt(px * px + pz * pz);
                if (r > 520.0f) continue;
                float dOut = std::max({std::abs(px) - 23.5f, -38.0f - pz, pz - 35.5f});
                if (dOut < 6.0f || std::abs(roadSdf(px, pz)) < 8.0f) continue;
                if (std::abs(px - 13.55f) < 8.0f && pz < -36.0f && pz > -50.0f) continue;   // keep the gate approach open
                if (inMountainRegion(px, pz)) continue;   // Phase 8: the mountain forest is planted from its own scatter
                float h = worldHeight(px, pz);
                if (h < SEA_LEVEL + 2.2f || slopeAt(px, pz) > 0.45f) continue;
                float n = noiseAt(px * 2.3f, pz * 2.3f);
                float dens = 0.34f + 0.55f * n - 0.1f * smoothstep(150.0f, 520.0f, r);
                if (hash2(px * 1.3f, pz * 0.7f) > dens) continue;
                float coast = coastZ(px) - pz;
                float pick = hash2(pz, px);
                // coastal pines; inland pines and multi-stem trees (olives stay garden specimens)
                if (coast < 70.0f || pick < 0.6f) lodTree("tree_pine", {px, h - 0.05f, pz}, pick * 720.0f, 0.9f + 0.5f * hash2(px, 7.0f));
                else lodTree("tree_small_02", {px, h - 0.05f, pz}, pick * 720.0f, 1.0f + 0.4f * hash2(px, 9.0f));
                if (r < 220.0f && hash2(px, pz * 3.1f) < 0.6f) {   // an understorey shrub beside it
                    float sx = px + 2.5f, sz = pz + 1.5f;
                    if (c.placeLod({"models/prepared/shrub_green.glb", "models/prepared/shrub_green.glb#far"}, {0.0f, 30.0f, 1e9f}, {sx, worldHeight(sx, sz) - 0.05f, sz}, px * 31.0f, 1.2f, "plant")) ++shrubs;
                }
            }
        // verge planting along the road loop (both sides, outside the kerb)
        for (size_t i = 0; i < path.size(); i += 2) {
            for (float side : {-1.0f, 1.0f}) {
                vec2 q = path[i].p + path[i].n * side * (ROAD_HALF + 2.6f + 0.8f * hash2(path[i].p.x, side));
                if (side < 0 && std::max({std::abs(q.x) - 23.5f, -38.0f - q.y, q.y - 35.5f}) < 1.0f) continue;
                if (std::abs(q.x - 13.55f) < 6.0f && q.y < -36.0f) continue;
                if (inMountainRegion(q.x, q.y)) continue;
                if (hash2(q.x, q.y) < 0.55f) continue;
                if (c.placeLod({"models/prepared/shrub_green.glb", "models/prepared/shrub_green.glb#far"}, {0.0f, 30.0f, 1e9f}, {q.x, worldHeight(q.x, q.y) - 0.05f, q.y}, q.x * 17.0f, 1.1f, "plant")) ++shrubs;
            }
        }
        // rocks along the shoreline
        for (float x = -700.0f; x < 700.0f; x += 23.0f) {
            float px = x + hash2(x, 1.0f) * 12.0f;
            float pz = coastZ(px) - 17.0f + hash2(px, 2.0f) * 14.0f;
            float h = worldHeight(px, pz);
            float sc = 2.2f + 3.5f * hash2(px, 3.0f);
            if (c.placeLod({"models/boulder_01_lod/boulder_01_lod0.glb", "models/boulder_01_lod/boulder_01_lod0.glb#far"}, {0.0f, 40.0f, 1e9f}, {px, h - 0.4f * sc, pz}, px * 13.0f, sc, "landscape")) ++rocks;
        }
        LOG_INFO("landscape planting: %d trees, %d shrubs, %d shoreline rocks", trees, shrubs, rocks);
    }

    // ======================================================= neighbouring villas
    {
        struct NV { float x, z, yaw, w, d; };
        int n = 0;
        for (const NV& v : {NV{-150, -150, 10, 18, 11}, NV{-310, -95, -20, 15, 10}, NV{140, -175, 15, 20, 12}, NV{300, -60, -8, 16, 11},
                            NV{-90, -330, 0, 22, 12}, NV{230, -380, 25, 18, 12}, NV{-420, -260, -30, 16, 10}, NV{440, -230, 12, 20, 12},
                            NV{-260, 30, 5, 14, 9}, NV{270, 25, -5, 15, 10}, NV{-520, 60, 15, 18, 11}, NV{560, 40, -12, 17, 11}}) {
            float g = worldHeight(v.x, v.z);
            if (g < SEA_LEVEL + 4.0f || inMountainRegion(v.x, v.z)) continue;
            SceneNode* node = root->addChild("neighbouring villa");
            node->transform.position = {v.x, g, v.z};
            node->transform.rotation = arch::yawQuat(v.yaw);
            Arch b(s, &c.v.proceduralTriangles);
            float w = v.w, d = v.d;
            b.box(m.render, {-w * 0.5f, -2.0f, -d * 0.5f}, {w * 0.5f, 3.4f, d * 0.5f});
            b.box(distantGlass, {-w * 0.45f, 0.4f, d * 0.5f}, {w * 0.3f, 3.0f, d * 0.5f + 0.05f});
            b.box(m.render, {-w * 0.35f, 3.4f, -d * 0.45f}, {w * 0.42f, 6.6f, d * 0.3f});
            b.box(distantGlass, {-w * 0.3f, 3.8f, d * 0.3f}, {w * 0.35f, 6.2f, d * 0.3f + 0.05f});
            b.box(m.render, {-w * 0.4f, 6.6f, -d * 0.5f}, {w * 0.47f, 6.9f, d * 0.42f});
            b.box(m.deck, {-w * 0.7f, -0.2f, d * 0.5f}, {w * 0.7f, 0.05f, d * 0.5f + 6.0f});
            b.box(m.water, {-w * 0.3f, -0.05f, d * 0.5f + 1.5f}, {w * 0.3f, 0.02f, d * 0.5f + 4.5f}, arch::None, MeshBuilder::PosY);
            b.flush(node);
            ++n;
        }
        LOG_INFO("neighbouring villas: %d", n);
    }

    a.flush(root);
    LOG_INFO("world built in %.2f s", timer.elapsed());
}

// ------------------------------------------------------------------------------------------
// Roof terrace (Phase 5): reached by the second stair flight in the gallery and the glass
// door of the stair pavilion. A cedar pergola shades the lounge facing the sea, a small bar
// stands against the pavilion, loungers and a dining table take the west half; planters
// line the north parapet. Architecture is procedural, furniture comes from the asset set.
void buildRooftop(Ctx& c, SceneNode* root) {
    Mats& m = c.m;
    const float R = ROOF + 0.06f;
    const int gR = c.v.groupRoof;
    Arch a(c.scene, &c.v.proceduralTriangles);
    auto led = std::make_shared<Material>(*m.ledExterior);
    led->name = "roof LED";
    led->lightGroup = gR;

    // pergola over the lounge: four slim black-steel posts, cedar beams and a slatted roof
    const float px0 = 2.6f, px1 = 8.2f, pz0 = 1.4f, pz1 = 6.6f, ph = R + 2.75f;
    for (float x : {px0, px1})
        for (float z : {pz0, pz1}) a.box(m.blackMetal, {x - 0.06f, R, z - 0.06f}, {x + 0.06f, ph, z + 0.06f}, arch::Collide);
    for (float z : {pz0, pz1}) a.box(m.cedar, {px0 - 0.25f, ph, z - 0.09f}, {px1 + 0.25f, ph + 0.24f, z + 0.09f});
    for (float x = px0 - 0.1f; x <= px1 + 0.11f; x += 0.32f) a.box(m.cedar, {x - 0.03f, ph + 0.24f, pz0 - 0.3f}, {x + 0.03f, ph + 0.36f, pz1 + 0.3f});
    for (float z : {pz0, pz1}) a.box(led, {px0, ph - 0.012f, z - 0.02f}, {px1, ph, z + 0.02f});
    for (float x : {4.0f, 6.8f}) c.spot("pergola", {x, ph - 0.05f, 4.0f}, {0, -1, 0}, 2700.0f, 2.2f, 30.0f, 60.0f, 7.0f, gR);
    c.place("models/authored/outdoor_sofa.glb", {5.4f, R, 3.0f}, 0.0f, 1.0f, true);
    c.place("models/authored/outdoor_coffee_table.glb", {5.4f, R, 4.2f}, 0.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {3.35f, R, 4.35f}, 65.0f, 1.0f, true);
    c.place("models/authored/outdoor_armchair.glb", {7.45f, R, 4.35f}, -65.0f, 1.0f, true);
    c.place("models/GlassVaseFlowers/GlassVaseFlowers.glb", {5.4f, R + 0.38f, 4.2f}, 0.0f, 1.2f, false, -1, "decor");

    // bar against the pavilion: travertine top on a bronze-clad counter, LED kick line,
    // a back shelf on the pavilion wall, three stools
    const float bx0 = 0.75f, bx1 = 1.35f, bz0 = 0.9f, bz1 = 3.7f;
    a.box(m.bronze, {bx0, R, bz0}, {bx1, R + 1.0f, bz1}, arch::Collide);
    a.box(m.travertineBench ? m.travertineBench : m.deck, {bx0 - 0.04f, R + 1.0f, bz0 - 0.04f}, {bx1 + 0.12f, R + 1.06f, bz1 + 0.04f});
    a.box(led, {bx1 + 0.002f, R + 0.06f, bz0}, {bx1 + 0.01f, R + 0.075f, bz1});
    a.box(m.walnut, {0.1f, R + 1.25f, bz0}, {0.32f, R + 1.29f, bz1});
    a.box(m.walnut, {0.1f, R + 1.7f, bz0}, {0.32f, R + 1.74f, bz1});
    a.box(led, {0.1f, R + 1.244f, bz0}, {0.3f, R + 1.25f, bz1});
    for (float z : {1.5f, 2.3f, 3.1f}) c.place("models/authored/bar_stool.glb", {1.85f, R, z}, -90.0f, 1.0f, true);
    c.place("models/prepared/fruit_bowl.glb", {1.05f, R + 1.06f, 3.2f}, 0.0f, 1.0f, false, -1, "decor");
    c.point("bar", {0.9f, R + 2.3f, 2.3f}, 2700.0f, 0.4f, 4.0f, gR);

    // sun loungers facing the sea, west of the pavilion
    for (float x : {-8.4f, -6.9f, -5.4f}) c.place("models/authored/sun_lounger.glb", {x, R, 5.3f}, 0.0f, 1.0f, true);
    c.place("models/authored/side_table.glb", {-7.65f, R, 6.6f}, 0.0f, 0.8f, false);
    c.place("models/authored/side_table.glb", {-6.15f, R, 6.6f}, 0.0f, 0.8f, false);
    // dining for six
    c.place("models/authored/outdoor_dining_table.glb", {-5.6f, R, 0.2f}, 0.0f, 1.0f, true);
    for (float x : {-6.4f, -5.6f, -4.8f}) {
        c.place("models/authored/outdoor_dining_chair.glb", {x, R, -0.55f}, 0.0f, 1.0f, false);
        c.place("models/authored/outdoor_dining_chair.glb", {x, R, 0.95f}, 180.0f, 1.0f, false);
    }
    for (float x : {-7.3f, -3.9f}) {   // two bronze lanterns on the deck light the table at night
        a.box(m.bronze, {x - 0.12f, R, 0.08f}, {x + 0.12f, R + 0.55f, 0.32f});
        a.box(led, {x - 0.1f, R + 0.12f, 0.06f}, {x + 0.1f, R + 0.45f, 0.34f});
        c.point("roof lantern", {x, R + 0.35f, 0.2f}, 2400.0f, 0.35f, 4.5f, gR);
    }

    // planters along the north parapet and at the corners (they also soften the glass line)
    for (float x : {-8.6f, -4.6f, 3.2f, 7.2f}) c.place("models/authored/planter_trough.glb", {x, R, -5.55f}, 0.0f, 1.0f, true, -1, "plant");
    for (vec3 p : {vec3(-10.4f, R, 7.5f), vec3(9.4f, R, 7.5f), vec3(-10.4f, R, -5.4f), vec3(9.4f, R, -5.4f), vec3(-1.95f, R, 5.6f)})
        c.place("models/authored/topiary_ball_planter.glb", p, 0.0f, 1.0f, true, -1, "plant");
    // low deck lights in the parapet upstand, every 3 m (south and sides)
    for (float x = -9.5f; x <= 9.0f; x += 3.0f) {
        a.box(led, {x - 0.08f, R + 0.06f, CANT - 0.2f}, {x + 0.08f, R + 0.1f, CANT - 0.19f});
        c.point("roof deck light", {x, R + 0.15f, CANT - 0.45f}, 2700.0f, 0.12f, 2.5f, gR);
    }
    a.flush(root);
}

} // namespace sv::villa

// ------------------------------------------------------------------------------------------
// Phase 8: the base landscape as a raw float grid (row-major, z rows of nx samples), with a
// small JSON header next to it. The Blender world pipeline (world/scripts) designs the
// mountain road on these exact heights, so its cut and fill blend back into this terrain.
namespace sv::villa {
void exportHeights(const std::string& path, float x0, float z0, int nx, int nz, float step) {
    initLandscape();
    setMountainEnabled(false);   // the base landscape the road is designed on
    std::vector<float> h(static_cast<size_t>(nx) * nz);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) h[static_cast<size_t>(j) * nx + i] = worldHeight(x0 + i * step, z0 + j * step);
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(h.data(), sizeof(float), h.size(), f);
        std::fclose(f);
    }
    if (FILE* f = std::fopen((path + ".json").c_str(), "w")) {
        std::fprintf(f, "{\"x0\": %g, \"z0\": %g, \"nx\": %d, \"nz\": %d, \"step\": %g, \"format\": \"float32 row-major, rows along +z\", "
                        "\"axes\": \"OpenGL: +X east, +Y up, +Z south\"}\n", x0, z0, nx, nz, step);
        std::fclose(f);
    }
    LOG_INFO("exported %dx%d heights at %.2f m to %s", nx, nz, step, path.c_str());
}
} // namespace sv::villa
