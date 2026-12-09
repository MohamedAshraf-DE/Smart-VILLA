#pragma once
// Frame pipeline (clustered forward HDR renderer):
//
//   1. Draw list    scene graph -> world matrices, LOD selection, bounds
//   2. Sun shadows  2 fixed cascades (4096^2 array), re-rendered only when the sun or a
//                   shadow caster changed (hash of the casters' transforms)
//   3. Spot shadows perspective depth maps in a 4096^2 atlas (16 tiles), cached the same way
//   4. Probes       per-room cube-map probes, updated incrementally (a few faces per
//                   frame) and blended over time -> no frame-time spikes, smooth changes
//   5. Clusters     compute shader assigns local lights to view-space froxels
//   6. Prepass      depth + view normals -> SSAO, contact shadows, SSR, water depth
//   7. SSAO         hemisphere AO + depth-aware blur
//   8. Main pass    4x MSAA RGBA16F: opaque PBR (instanced draws) -> sky -> copy of the
//                   opaque image (refraction) -> glass / water / flames (dual-source blending)
//   9. Resolve      MSAA -> HDR texture; copy kept for next frame's reflections
//  10. Exposure     luminance histogram (compute) -> trimmed mean -> EV-space adaptation
//  11. Bloom        6-level down/up-sample chain
//  12. Tone map     exposure, colour grade, AgX, sRGB encode, dither -> LDR target
//  13. Overlay      UI drawn by the application, then blit to the window
#include "diag/Profiler.h"
#include "render/Environment.h"
#include "render/GpuTypes.h"
#include "render/IBL.h"
#include "render/ShadowMap.h"
#include "render/Texture.h"
#include "scene/Camera.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace sv {

enum class DebugView { None = 0, Albedo, Normals, Roughness, Metallic, AmbientOcclusion, DirectOnly, IndirectOnly, ShadowFactor,
                       Reflections, LightComplexity, Count };
const char* debugViewName(DebugView v);

enum class ToneMapper { None = 0, Reinhard = 1, ACES = 2, AgX = 3 };
const char* toneMapperName(ToneMapper t);


struct RenderSettings {
    bool shadows = true;
    bool spotShadows = true;
    bool contactShadows = true;
    bool ssao = true;
    bool ssr = true;
    bool normalMaps = true;
    bool ibl = true;           // image-based ambient light (off = flat constant ambient)
    bool probes = true;        // interior light probes (off = sky IBL everywhere)
    bool specular = true;
    bool bloom = true;
    bool msaa = true;
    bool autoExposure = true;
    bool fog = true;
    bool wind = true;
    ToneMapper toneMapper = ToneMapper::AgX;
    float exposureEV = 0.0f;           // user compensation (stops)
    float manualExposure = 0.35f;
    float bloomStrength = 0.03f;
    float vignette = 0.15f;
    float ssaoRadius = 0.45f;
    float ssaoIntensity = 1.3f;
    float flatAmbient = 0.35f;
    // Auto exposure: adaptation speed (1/s) and maximum rate (EV per second)
    float adaptSpeedUp = 1.6f, adaptSpeedDown = 1.1f, adaptMaxRate = 2.5f;
    float meterLowPercent = 0.40f, meterHighPercent = 0.95f;   // histogram range used for the mean
    // Phase 7: Ultra is the only quality (the Phase 6 Ultra preset: SSR, contact and spot
    // shadows, SSAO, MSAA 4x, 6 probe faces per frame, LOD distances x 1.5)
    int   probeFacesPerFrame = 6;      // incremental probe update budget
    float probeBlend = 0.5f;           // weight of a new probe capture (temporal smoothing)
    float lodBias = 1.5f;              // multiplies LOD switch distances
    DebugView debugView = DebugView::None;
    int msaaSamples = 4;
    // Phase 7: per-frame effects (not quality settings)
    float wakeLids = 0.0f, wakeDim = 0.0f, wakeBlur = 0.0f;   // eyelid closure 0..1, dim 0..1, blur radius (px)
};

struct RenderStats {
    int drawCalls = 0;           // instanced draw calls issued this frame
    int instances = 0;           // object instances drawn this frame
    size_t triangles = 0;
    int culled = 0;
    int lights = 0;
    int shadowRenders = 0;       // cascade / tile re-renders this frame
    double probeCaptureMs = 0.0; // last full (start-up) probe capture
    int probeCaptures = 0;
    int probeFacesThisFrame = 0;
    int probeUpdates = 0;        // incremental probe convolutions since start
};

class Renderer {
public:
    ~Renderer();
    bool init(int width, int height);
    void resize(int width, int height);
    bool loadEnvironment(Scene& scene);       // all HDRI skies -> background, IBL, extracted sun
    void updateSunFromEnvironment(Scene& scene);
    void render(Scene& scene, const Camera& camera, float dt, float time);
    void beginOverlay();                      // binds the LDR target for UI drawing
    void present();                           // blit to window, end GPU profiling of the frame
    void blitToWindow();   // LDR target -> window (loading screen: no frame profiling)
    bool saveScreenshot(const std::string& path);
    bool reloadShaders();
    void resetExposure() { m_resetAdaptation = true; }
    // Phase 6 hotfix: the next frame is a camera cut (getting in / out of the car, cockpit
    // toggle): screen-space reflections must not reuse the previous viewpoint's image.
    void cameraCut() { m_cameraCut = true; m_resetAdaptation = true; }   // + exposure settles at once, as in a film cut
    bool m_cameraCut = false;
    float adaptedLuminance();                 // reads back the adapted luminance (small sync)
    float currentExposure();                  // exposure the tone mapper is applying right now
    void invalidateShadows() { m_sunShadowHash[0] = m_sunShadowHash[1] = 0; m_sunDynHash[0] = m_sunDynHash[1] = 1; m_spotTileHash.clear(); }
    // Light probes: full synchronous multi-bounce capture (start-up / scene change).
    void requestFullProbeCapture() { m_probesNeedFull = true; }

    RenderSettings settings;
    // Phase 7: rain. Set by the app each frame; all zero = the clear-weather image, unchanged.
    struct Weather {
        float rain = 0.0f;               // falling rain 0..1 (drops, sky, light, fog)
        float wetness = 0.0f;            // surface water 0..1 (lags the rain: wets and dries)
        glm::vec3 cameraVelocity{0.0f};  // m/s: streaks are drawn relative to the camera
        glm::mat4 carInv{1.0f};          // world -> car body frame: no drops in the car, a dry cabin
        bool car = false;
    } weather;
    // height of the highest static surface above (x, z) from the rain cover map (-1e9 if none
    // or the map is not built yet): the app's indoor / outdoor test for the rain sound
    float rainCoverHeight(float x, float z) const;
    const RenderStats& stats() const { return m_stats; }
    GpuProfiler& gpuProfiler() { return m_gpu; }
    TextureCache& textures() { return m_textures; }
    const HdrEnvironment& environment(int i = 0) const { return m_skies[i]->env; }
    int skyCount() const { return static_cast<int>(m_skies.size()); }
    int width() const { return m_width; }
    int height() const { return m_height; }
    size_t estimatedTargetBytes() const;

private:
    struct DrawItem {
        const Mesh* mesh;
        const Material* material;
        glm::mat4 model;
        AABB bounds;
        float distance;
        bool dynamic;
        float lodFade = 1.0f;   // dithered LOD cross-fade code, see shaders/common/lodfade.glsl
    };
    struct Batch {
        const Mesh* mesh;
        const Material* material;
        int firstInstance, count;
    };
    enum class Filter { Opaque, Transparent, ShadowCasters };
    struct Sky {
        HdrEnvironment env;
        EnvMaps maps;
        float yawDeg = 0.0f;
        glm::vec3 sunDir{0, 1, 0}, sunIrradiance{0.0f}, avgRadiance{0.0f};
    };

    void createTargets();
    void destroyTargets();
    void buildDrawList(Scene& scene, const glm::vec3& eye);
    void collect(const glm::mat4& viewProj, Filter f, bool skipGlass, const glm::vec3& eye, std::vector<Batch>& out);
    void drawBatches(Shader& s, const std::vector<Batch>& batches, const Scene& scene, bool bindMaterials, bool skipGroundCover = false);
    void uploadLights(const Scene& scene, float time);
    void uploadLightData(const Scene& scene);
    void uploadProbes(const Scene& scene, bool capture);
    void uploadFrame(const Scene& scene, const glm::mat4& view, const glm::mat4& proj, const glm::vec3& eye,
                     int w, int h, float time, bool capture);
    void bindMaterial(Shader& s, const Material& m, const Scene& scene);
    void bindLightingTextures(bool capture);
    void bindGrass(const Scene& scene);   // Phase 6: lawn blade map + uniforms
    GLuint m_grassTex = 0;
    const void* m_grassData = nullptr;
    void renderSunShadows(const Scene& scene);
    void renderSpotShadows(const Scene& scene);
    void renderSky();
    void cullLights(const Camera& camera);
    void renderPrepassAndSSAO(const Scene& scene, const Camera& camera);
    void renderProbeFace(Scene& scene, int probe, int face, float time);
    void captureAllProbes(Scene& scene, float time);
    void updateProbesIncremental(Scene& scene, float time);
    void computeExposure(const Scene& scene, float dt);
    void computeBloom();
    void toneMap(const Scene& scene);
    // hash of the shadow casters whose bounds touch 'region' (meshes + transforms): a cached
    // shadow map (sun cascade or spot tile) is re-rendered only when its own hash changes, so a
    // moving car re-renders the cascades / spot tiles it is in, not every shadow in the villa
    // dynamic: 0 = static casters only, 1 = dynamic casters only (the driven car)
    unsigned long long casterHash(const AABB& region, int dynamic = 0) const;
    int m_casterFilter = 0;   // collect(ShadowCasters): 0 all, 1 static only, 2 dynamic only

    int m_width = 0, m_height = 0;
    TextureCache m_textures;
    std::vector<std::unique_ptr<Sky>> m_skies;
    IBL m_ibl;
    ShadowMap m_shadow;
    GpuProfiler m_gpu;
    RenderStats m_stats;

    Shader m_pbr, m_prepass, m_shadowShader, m_sky, m_ssao, m_ssaoBlur, m_bloomDown, m_bloomUp, m_tonemap;
    Shader m_clusterCull, m_histogram, m_exposure;
    // Phase 7: rain cover map (built once, the first time it rains) and the drops
    Shader m_rain;
    GLuint m_rainMap = 0, m_rainFBO = 0;
    glm::mat4 m_rainVP{1.0f};
    float m_rainTop = 0.0f, m_rainRange = 1.0f;
    bool m_rainMapReady = false;
    std::vector<float> m_rainDepth;     // CPU copy for rainCoverHeight()
    static constexpr int kRainMapSize = 2048;
    void buildRainMap(const Scene& scene);
    void renderRain();

    GLuint m_frameUBO = 0, m_lightUBO = 0, m_probeUBO = 0, m_emptyVAO = 0;
    GLuint m_instanceSSBO = 0, m_lightSSBO = 0, m_spotMatrixSSBO = 0, m_clusterCountSSBO = 0, m_clusterLightSSBO = 0;
    GLuint m_histogramSSBO = 0, m_exposureSSBO = 0;
    int m_instanceCapacity = 65536, m_instanceOffset = 0;
    std::vector<gpu::Instance> m_instanceScratch;

    // light probes (cube-map arrays: one layer of 6 faces per probe)
    GLuint m_probeIrr = 0, m_probePre = 0;
    int m_probeIrrSize = 32, m_probePreSize = 128, m_probePreMips = 6;
    GLuint m_captureFBO = 0, m_captureCube = 0, m_captureDepth = 0;
    int m_captureSize = 256;
    bool m_probesNeedFull = true;
    int m_probeCursor = 0, m_probeFace = 0, m_probeCycles = 0;

    // spot-light shadow atlas
    GLuint m_spotAtlas = 0, m_spotFBO = 0, m_spotCompare = 0;
    int m_spotAtlasSize = 4096, m_spotTile = 1024;
    std::vector<int> m_spotLights;          // scene light index per tile
    std::vector<glm::mat4> m_spotMatrices;
    unsigned long long m_sunShadowHash[2] = {0, 0}, m_sunDynHash[2] = {0, 0};
    std::vector<unsigned long long> m_spotTileHash;

    // targets
    GLuint m_msaaFBO = 0, m_msaaColor = 0, m_msaaDepth = 0;
    GLuint m_hdrFBO = 0, m_hdrColor = 0, m_hdrDepth = 0;
    GLuint m_opaqueFBO = 0, m_opaqueColor = 0;         // copy of the opaque image (refraction)
    GLuint m_prevColor = 0; int m_prevMips = 1;        // last frame's HDR image (SSR)
    GLuint m_preFBO = 0, m_preNormal = 0, m_preDepth = 0;
    GLuint m_aoFBO = 0, m_aoRaw = 0, m_aoBlurFBO = 0, m_aoBlur = 0, m_noiseTex = 0;
    std::vector<GLuint> m_bloomTex, m_bloomFBO;
    std::vector<glm::ivec2> m_bloomSize;
    bool m_resetAdaptation = true;
    GLuint m_ldrFBO = 0, m_ldrColor = 0;
    glm::ivec3 m_clusterDims{1};
    std::vector<glm::vec3> m_ssaoKernel;

    std::vector<DrawItem> m_items;
    std::vector<int> m_scratchIdx;
    std::vector<Batch> m_viewOpaque, m_viewTransparent, m_tmpBatches;
    glm::mat4 m_prevViewProj{1.0f};
    bool m_a2cPass = false;          // alpha-to-coverage allowed in the current pass
    bool m_capturePass = false;
    bool m_shadowPass = false;       // depth-only light views: both faces cast
    bool m_hasPrevFrame = false;
    float m_time = 0.0f;
};

} // namespace sv
