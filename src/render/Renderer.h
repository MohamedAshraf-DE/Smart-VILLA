#pragma once
// Frame pipeline (forward+ style HDR renderer):
//
//   1. Shadow       sun depth map (4096^2, orthographic)                 -> ShadowMap
//   2. Probes       (only when lighting changed) render the room into cube maps from
//                   inside, 2 bounces, convolve -> interior irradiance/reflections
//   3. Prepass      depth + view normals (single sample)                 -> SSAO input
//   4. SSAO         16-sample hemisphere AO + depth-aware blur
//   5. Main pass    4x MSAA RGBA16F: opaque PBR, sky, glass/flame (blended)
//   6. Resolve      MSAA -> single-sample HDR texture
//   7. Exposure     log-luminance mip chain + temporal adaptation
//   8. Bloom        6-level down/up-sample chain
//   9. Tone map     exposure, AgX/ACES curve, sRGB encode, dither       -> LDR target
//  10. Overlay      UI drawn by the application, then blit to the window
#include "diag/Profiler.h"
#include "render/Environment.h"
#include "render/IBL.h"
#include "render/ShadowMap.h"
#include "render/Texture.h"
#include "scene/Camera.h"
#include "scene/Scene.h"

#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace sv {

enum class DebugView { None = 0, Albedo, Normals, Roughness, Metallic, AmbientOcclusion, DirectOnly, IndirectOnly, ShadowFactor, Count };
const char* debugViewName(DebugView v);

enum class ToneMapper { None = 0, Reinhard = 1, ACES = 2, AgX = 3 };
const char* toneMapperName(ToneMapper t);

struct RenderSettings {
    bool shadows = true;
    bool ssao = true;
    bool normalMaps = true;
    bool ibl = true;           // image-based ambient light (off = flat constant ambient)
    bool probes = true;        // interior light probes (off = sky IBL everywhere)
    bool specular = true;
    bool bloom = true;
    bool msaa = true;
    bool autoExposure = true;
    bool fog = true;
    ToneMapper toneMapper = ToneMapper::AgX;
    float exposureEV = 0.0f;
    float manualExposure = 0.35f;
    float bloomStrength = 0.035f;
    float vignette = 0.18f;
    float ssaoRadius = 0.45f;
    float ssaoIntensity = 1.4f;
    float flatAmbient = 0.35f;
    float adaptMin = 0.03f, adaptMax = 30.0f;
    DebugView debugView = DebugView::None;
    int msaaSamples = 4;
};

struct RenderStats {
    int drawCalls = 0;
    size_t triangles = 0;
    int culled = 0;
    double probeCaptureMs = 0.0;
    int probeCaptures = 0;
};

class Renderer {
public:
    ~Renderer();
    bool init(int width, int height);
    void resize(int width, int height);
    bool loadEnvironment(Scene& scene);       // HDRI -> background, sky IBL, extracted sun
    void updateSunFromEnvironment(Scene& scene);
    void render(Scene& scene, const Camera& camera, float dt, float time);
    void beginOverlay();                      // binds the LDR target for UI drawing
    void present();                           // blit to window, end GPU profiling of the frame
    bool saveScreenshot(const std::string& path);
    bool reloadShaders();
    void resetExposure() { m_resetAdaptation = true; }
    float adaptedLuminance();                 // reads back the 1x1 adaptation texture (small sync)
    float currentExposure();                  // exposure the tone mapper is applying right now

    RenderSettings settings;
    const RenderStats& stats() const { return m_stats; }
    GpuProfiler& gpuProfiler() { return m_gpu; }
    TextureCache& textures() { return m_textures; }
    const HdrEnvironment& environment() const { return m_env; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    size_t estimatedTargetBytes() const;

private:
    struct DrawItem {
        const Mesh* mesh;
        const Material* material;
        glm::mat4 model;
        glm::mat3 normalMatrix;
        AABB bounds;
        float distance;
    };
    struct FrameUBO {
        glm::mat4 view, proj, viewProj, invView, invProj;
        glm::vec4 camPos, screen, features, features2, skyRot, skyTint;
        glm::vec4 probeMin[2], probeMax[2], probeCenter[2];
        glm::vec4 fogColor, extra;
    };
    struct LightUBO {
        glm::vec4 sunDir, sunColor;
        glm::mat4 sunViewProj;
        glm::vec4 shadowParams;
        glm::ivec4 lightCount;
        glm::vec4 pos[32], color[32], spot[32], spot2[32];
    };
    enum class PassKind { Main, Capture };

    void createTargets();
    void destroyTargets();
    void buildDrawList(Scene& scene, const glm::vec3& eye);
    void uploadLights(const Scene& scene, float time);
    void uploadFrame(const Scene& scene, const glm::mat4& view, const glm::mat4& proj, const glm::vec3& eye,
                     int w, int h, float time, bool capture, int probeBounce);
    void bindMaterial(Shader& s, const Material& m, const Scene& scene);
    void bindLightingTextures();
    void drawItems(Shader& s, const Scene& scene, const glm::mat4& viewProj, bool transparent, bool skipGlass);
    void renderShadow(const Scene& scene);
    void renderSky();
    void renderPrepassAndSSAO(const Scene& scene, const glm::mat4& viewProj, const Camera& camera);
    void captureProbes(Scene& scene, float time);
    void computeExposure(float dt);
    void computeBloom();
    void toneMap();

    int m_width = 0, m_height = 0;
    TextureCache m_textures;
    HdrEnvironment m_env;
    IBL m_ibl;
    ShadowMap m_shadow;
    GpuProfiler m_gpu;
    RenderStats m_stats;

    Shader m_pbr, m_prepass, m_shadowShader, m_sky, m_ssao, m_ssaoBlur, m_bloomDown, m_bloomUp, m_luminance, m_adapt, m_tonemap;

    GLuint m_frameUBO = 0, m_lightUBO = 0, m_emptyVAO = 0;
    GLuint m_skyCube = 0;
    EnvMaps m_skyMaps;
    EnvMaps m_probeMaps[2];
    bool m_probeValid[2] = {false, false};

    // targets
    GLuint m_msaaFBO = 0, m_msaaColor = 0, m_msaaDepth = 0;
    GLuint m_hdrFBO = 0, m_hdrColor = 0, m_hdrDepth = 0;
    GLuint m_preFBO = 0, m_preNormal = 0, m_preDepth = 0;
    GLuint m_aoFBO = 0, m_aoRaw = 0, m_aoBlurFBO = 0, m_aoBlur = 0, m_noiseTex = 0;
    std::vector<GLuint> m_bloomTex, m_bloomFBO;
    std::vector<glm::ivec2> m_bloomSize;
    GLuint m_lumFBO = 0, m_lumTex = 0, m_adaptFBO[2] = {0, 0}, m_adaptTex[2] = {0, 0};
    int m_adaptIndex = 0, m_lumLevels = 1;
    bool m_resetAdaptation = true;
    GLuint m_ldrFBO = 0, m_ldrColor = 0;
    GLuint m_captureFBO = 0, m_captureCube = 0, m_captureDepth = 0;
    int m_captureSize = 256;
    std::vector<glm::vec3> m_ssaoKernel;

    std::vector<DrawItem> m_items;
    glm::mat4 m_lastViewProj{1.0f};
};

} // namespace sv
