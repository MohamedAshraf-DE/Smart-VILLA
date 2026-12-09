#include "render/Renderer.h"

#include "core/Log.h"
#include "core/Progress.h"
#include "core/Paths.h"
#include "core/Timer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <random>
#include <stb_image_write.h>

namespace sv {

const char* debugViewName(DebugView v) {
    static const char* names[] = {"Final", "Base colour", "Normals", "Roughness", "Metallic", "Ambient occlusion",
                                  "Direct light only", "Indirect light only", "Sun shadow", "Reflections", "Light complexity"};
    return names[static_cast<int>(v)];
}

const char* toneMapperName(ToneMapper t) {
    static const char* names[] = {"None (clamp)", "Reinhard", "ACES (fitted)", "AgX"};
    return names[static_cast<int>(t)];
}

// ----------------------------------------------------------------------------------
// Frustum culling: the 6 planes of a view-projection matrix (Gribb & Hartmann) and a
// conservative AABB test using the box corner furthest along each plane normal.
// ----------------------------------------------------------------------------------
struct Frustum {
    glm::vec4 planes[6];
    explicit Frustum(const glm::mat4& m) {
        glm::mat4 t = glm::transpose(m);
        planes[0] = t[3] + t[0]; planes[1] = t[3] - t[0];
        planes[2] = t[3] + t[1]; planes[3] = t[3] - t[1];
        planes[4] = t[3] + t[2]; planes[5] = t[3] - t[2];
    }
    bool visible(const AABB& b) const {
        for (const glm::vec4& p : planes) {
            glm::vec3 v(p.x > 0 ? b.max.x : b.min.x, p.y > 0 ? b.max.y : b.min.y, p.z > 0 ? b.max.z : b.min.z);
            if (glm::dot(glm::vec3(p), v) + p.w < 0.0f) return false;
        }
        return true;
    }
};

static GLuint makeTexture2D(GLenum internal, int w, int h, int levels = 1, GLenum filter = GL_LINEAR) {
    GLuint t;
    glCreateTextures(GL_TEXTURE_2D, 1, &t);
    glTextureStorage2D(t, levels, internal, w, h);
    glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : filter);
    glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
    glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static GLuint makeFBO(GLuint color, GLuint depthTex = 0, GLuint depthRbo = 0) {
    GLuint f;
    glCreateFramebuffers(1, &f);
    if (color) glNamedFramebufferTexture(f, GL_COLOR_ATTACHMENT0, color, 0);
    else { glNamedFramebufferDrawBuffer(f, GL_NONE); glNamedFramebufferReadBuffer(f, GL_NONE); }
    if (depthTex) glNamedFramebufferTexture(f, GL_DEPTH_ATTACHMENT, depthTex, 0);
    if (depthRbo) glNamedFramebufferRenderbuffer(f, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRbo);
    if (glCheckNamedFramebufferStatus(f, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        LOG_ERROR("framebuffer %u incomplete", f);
    return f;
}

static GLuint makeBuffer(size_t bytes, GLenum usage = GL_DYNAMIC_DRAW) {
    GLuint b;
    glCreateBuffers(1, &b);
    glNamedBufferData(b, static_cast<GLsizeiptr>(bytes), nullptr, usage);
    return b;
}

static float sceneGroupLevel(const Scene& scene, int g) {
    return (g >= 0 && g < static_cast<int>(scene.groups.size())) ? scene.groups[g].level : 1.0f;
}

Renderer::~Renderer() {
    destroyTargets();
    for (auto& s : m_skies) { s->maps.destroy(); s->env.destroy(); }
    auto delTex = [](GLuint& t) { if (t) glDeleteTextures(1, &t); t = 0; };
    auto delBuf = [](GLuint& b) { if (b) glDeleteBuffers(1, &b); b = 0; };
    delTex(m_grassTex);
    delTex(m_probeIrr); delTex(m_probePre); delTex(m_captureCube); delTex(m_noiseTex); delTex(m_spotAtlas);
    if (m_captureFBO) glDeleteFramebuffers(1, &m_captureFBO);
    if (m_spotFBO) glDeleteFramebuffers(1, &m_spotFBO);
    if (m_captureDepth) glDeleteRenderbuffers(1, &m_captureDepth);
    if (m_spotCompare) glDeleteSamplers(1, &m_spotCompare);
    delBuf(m_frameUBO); delBuf(m_lightUBO); delBuf(m_probeUBO); delBuf(m_instanceSSBO); delBuf(m_lightSSBO);
    delBuf(m_spotMatrixSSBO); delBuf(m_histogramSSBO); delBuf(m_exposureSSBO);
    if (m_emptyVAO) glDeleteVertexArrays(1, &m_emptyVAO);
    m_textures.clear();
}

bool Renderer::reloadShaders() {
    bool ok = true;
    ok &= m_pbr.load("pbr", "pbr.vert", "pbr.frag");
    ok &= m_prepass.load("prepass", "pbr.vert", "prepass.frag");
    ok &= m_shadowShader.load("shadow", "shadow.vert", "shadow.frag");
    ok &= m_sky.load("sky", "sky.vert", "sky.frag");
    ok &= m_ssao.load("ssao", "fullscreen.vert", "ssao.frag");
    ok &= m_ssaoBlur.load("ssao_blur", "fullscreen.vert", "ssao_blur.frag");
    ok &= m_bloomDown.load("bloom_down", "fullscreen.vert", "bloom_down.frag");
    ok &= m_bloomUp.load("bloom_up", "fullscreen.vert", "bloom_up.frag");
    ok &= m_tonemap.load("tonemap", "fullscreen.vert", "tonemap.frag");
    ok &= m_rain.load("rain", "rain.vert", "rain.frag");
    ok &= m_clusterCull.loadCompute("cluster_cull", "cluster_cull.comp", "CLUSTER_WRITE");
    ok &= m_histogram.loadCompute("histogram", "histogram.comp");
    ok &= m_exposure.loadCompute("exposure", "exposure.comp");
    ok &= m_ibl.reloadShaders();
    return ok;
}

bool Renderer::init(int width, int height) {
    m_width = std::max(1, width);
    m_height = std::max(1, height);
    if (!reloadShaders()) return false;
    if (!m_ibl.init()) return false;
    if (!m_shadow.init(4096)) return false;
    m_gpu.init();
    m_textures.cacheDir = paths::asset("cache/textures/");

    m_frameUBO = makeBuffer(sizeof(gpu::FrameData));
    m_lightUBO = makeBuffer(sizeof(gpu::LightData));
    m_probeUBO = makeBuffer(sizeof(gpu::ProbeData));
    m_instanceSSBO = makeBuffer(sizeof(gpu::Instance) * m_instanceCapacity, GL_STREAM_DRAW);
    m_lightSSBO = makeBuffer(sizeof(gpu::Light) * gpu::kMaxLights);
    m_spotMatrixSSBO = makeBuffer(sizeof(glm::mat4) * gpu::kMaxSpotShadows);
    m_histogramSSBO = makeBuffer(sizeof(unsigned) * 128);
    glClearNamedBufferData(m_histogramSSBO, GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    m_exposureSSBO = makeBuffer(sizeof(gpu::Exposure));
    gpu::Exposure e0{0.0f, 0.0f, 0.18f, 0.0f};
    glNamedBufferSubData(m_exposureSSBO, 0, sizeof(e0), &e0);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_frameUBO);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, m_lightUBO);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, m_probeUBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, m_instanceSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, m_lightSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, m_spotMatrixSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, m_histogramSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 8, m_exposureSSBO);
    glCreateVertexArrays(1, &m_emptyVAO);

    // SSAO kernel: random points in the +Z hemisphere, denser near the centre
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    for (int i = 0; i < 16; ++i) {
        glm::vec3 s(u01(rng) * 2 - 1, u01(rng) * 2 - 1, u01(rng));
        s = glm::normalize(s) * u01(rng);
        float scale = static_cast<float>(i) / 16.0f;
        s *= glm::mix(0.1f, 1.0f, scale * scale);
        m_ssaoKernel.push_back(s);
    }
    std::vector<float> noise(16 * 2);
    for (float& n : noise) n = u01(rng);
    glCreateTextures(GL_TEXTURE_2D, 1, &m_noiseTex);
    glTextureStorage2D(m_noiseTex, 1, GL_RG16F, 4, 4);
    glTextureSubImage2D(m_noiseTex, 0, 0, 0, 4, 4, GL_RG, GL_FLOAT, noise.data());
    glTextureParameteri(m_noiseTex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(m_noiseTex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(m_noiseTex, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(m_noiseTex, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // light probes: capture target + cube-map arrays (cleared to black = "no bounce yet")
    m_captureCube = createCubeMap(m_captureSize, 1 + static_cast<int>(std::log2(m_captureSize)), GL_RGBA16F);
    glCreateRenderbuffers(1, &m_captureDepth);
    glNamedRenderbufferStorage(m_captureDepth, GL_DEPTH_COMPONENT32F, m_captureSize, m_captureSize);
    glCreateFramebuffers(1, &m_captureFBO);
    glNamedFramebufferRenderbuffer(m_captureFBO, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_captureDepth);
    m_probeIrr = createCubeMapArray(m_probeIrrSize, 1, gpu::kMaxProbes, GL_RGBA16F);
    m_probePre = createCubeMapArray(m_probePreSize, m_probePreMips, gpu::kMaxProbes, GL_RGBA16F);
    const float zero[4] = {0, 0, 0, 0};
    glClearTexImage(m_probeIrr, 0, GL_RGBA, GL_FLOAT, zero);
    for (int m = 0; m < m_probePreMips; ++m) glClearTexImage(m_probePre, m, GL_RGBA, GL_FLOAT, zero);

    // spot-light shadow atlas
    m_spotAtlas = makeTexture2D(GL_DEPTH_COMPONENT32F, m_spotAtlasSize, m_spotAtlasSize, 1, GL_NEAREST);
    m_spotFBO = makeFBO(0, m_spotAtlas);
    m_spotCompare = makeShadowSampler(true);
    m_spotMatrices.assign(gpu::kMaxSpotShadows, glm::mat4(1.0f));

    createTargets();
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);   // filter across cube faces (no seams in rough reflections)
    return checkGLErrors("Renderer::init") == 0;
}

void Renderer::createTargets() {
    const int w = m_width, h = m_height;
    // MSAA main target
    glCreateTextures(GL_TEXTURE_2D_MULTISAMPLE, 1, &m_msaaColor);
    glTextureStorage2DMultisample(m_msaaColor, settings.msaaSamples, GL_RGBA16F, w, h, GL_TRUE);
    glCreateRenderbuffers(1, &m_msaaDepth);
    glNamedRenderbufferStorageMultisample(m_msaaDepth, settings.msaaSamples, GL_DEPTH_COMPONENT32F, w, h);
    glCreateFramebuffers(1, &m_msaaFBO);
    glNamedFramebufferTexture(m_msaaFBO, GL_COLOR_ATTACHMENT0, m_msaaColor, 0);
    glNamedFramebufferRenderbuffer(m_msaaFBO, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_msaaDepth);
    if (glCheckNamedFramebufferStatus(m_msaaFBO, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LOG_ERROR("MSAA FBO incomplete");

    // single-sample HDR (resolve target, or render target when MSAA is off)
    m_hdrColor = makeTexture2D(GL_RGBA16F, w, h);
    glCreateRenderbuffers(1, &m_hdrDepth);
    glNamedRenderbufferStorage(m_hdrDepth, GL_DEPTH_COMPONENT32F, w, h);
    m_hdrFBO = makeFBO(m_hdrColor, 0, m_hdrDepth);
    m_opaqueColor = makeTexture2D(GL_RGBA16F, w, h);
    m_opaqueFBO = makeFBO(m_opaqueColor);
    m_prevMips = std::min(7, 1 + static_cast<int>(std::floor(std::log2(std::max(w, h)))));
    m_prevColor = makeTexture2D(GL_RGBA16F, w, h, m_prevMips);
    m_hasPrevFrame = false;

    // prepass
    m_preNormal = makeTexture2D(GL_RGBA16F, w, h, 1, GL_NEAREST);
    m_preDepth = makeTexture2D(GL_DEPTH_COMPONENT32F, w, h, 1, GL_NEAREST);
    m_preFBO = makeFBO(m_preNormal, m_preDepth);

    m_aoRaw = makeTexture2D(GL_R8, w, h);
    m_aoFBO = makeFBO(m_aoRaw);
    m_aoBlur = makeTexture2D(GL_R8, w, h);
    m_aoBlurFBO = makeFBO(m_aoBlur);

    // bloom chain
    int bw = w / 2, bh = h / 2;
    for (int i = 0; i < 6 && bw >= 2 && bh >= 2; ++i) {
        GLuint t = makeTexture2D(GL_R11F_G11F_B10F, bw, bh);
        m_bloomTex.push_back(t);
        m_bloomFBO.push_back(makeFBO(t));
        m_bloomSize.push_back({bw, bh});
        bw /= 2; bh /= 2;
    }
    m_resetAdaptation = true;

    m_ldrColor = makeTexture2D(GL_RGBA8, w, h);
    m_ldrFBO = makeFBO(m_ldrColor);

    // clustered lighting grid: 64 px tiles x 24 exponential depth slices
    m_clusterDims = glm::ivec3((w + gpu::kClusterTilePx - 1) / gpu::kClusterTilePx,
                               (h + gpu::kClusterTilePx - 1) / gpu::kClusterTilePx, gpu::kClusterSlices);
    size_t clusters = static_cast<size_t>(m_clusterDims.x) * m_clusterDims.y * m_clusterDims.z;
    m_clusterCountSSBO = makeBuffer(clusters * sizeof(unsigned));
    m_clusterLightSSBO = makeBuffer(clusters * gpu::kClusterMaxLights * sizeof(unsigned));
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, m_clusterCountSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, m_clusterLightSSBO);
}

void Renderer::destroyTargets() {
    auto delTex = [](GLuint& t) { if (t) glDeleteTextures(1, &t); t = 0; };
    auto delFbo = [](GLuint& f) { if (f) glDeleteFramebuffers(1, &f); f = 0; };
    auto delRbo = [](GLuint& r) { if (r) glDeleteRenderbuffers(1, &r); r = 0; };
    auto delBuf = [](GLuint& b) { if (b) glDeleteBuffers(1, &b); b = 0; };
    delFbo(m_msaaFBO); delTex(m_msaaColor); delRbo(m_msaaDepth);
    delFbo(m_hdrFBO); delTex(m_hdrColor); delRbo(m_hdrDepth);
    delFbo(m_opaqueFBO); delTex(m_opaqueColor); delTex(m_prevColor);
    delFbo(m_preFBO); delTex(m_preNormal); delTex(m_preDepth);
    delFbo(m_aoFBO); delTex(m_aoRaw); delFbo(m_aoBlurFBO); delTex(m_aoBlur);
    for (GLuint& t : m_bloomTex) delTex(t);
    for (GLuint& f : m_bloomFBO) delFbo(f);
    m_bloomTex.clear(); m_bloomFBO.clear(); m_bloomSize.clear();
    delFbo(m_ldrFBO); delTex(m_ldrColor);
    delBuf(m_clusterCountSSBO); delBuf(m_clusterLightSSBO);
}

size_t Renderer::estimatedTargetBytes() const {
    size_t px = static_cast<size_t>(m_width) * m_height;
    size_t b = px * settings.msaaSamples * (8 + 4);        // MSAA colour + depth
    b += px * (8 + 4) + px * 8 + px * 8 * 4 / 3;           // hdr, opaque copy, previous frame (mips)
    b += px * (8 + 4) + px * 2 + px * 4;                   // prepass, ao x2, ldr
    b += px * 4 / 3;                                       // bloom chain (approx)
    b += m_shadow.gpuBytes();                              // sun cascades
    b += static_cast<size_t>(m_spotAtlasSize) * m_spotAtlasSize * 4;
    b += static_cast<size_t>(gpu::kMaxProbes) * 6 * 8 * (m_probeIrrSize * m_probeIrrSize + m_probePreSize * m_probePreSize * 4 / 3);
    return b;
}

void Renderer::resize(int width, int height) {
    if (width <= 0 || height <= 0 || (width == m_width && height == m_height)) return;
    m_width = width; m_height = height;
    destroyTargets();
    createTargets();
}

// ----------------------------------------------------------------------------------
// Environment: every sky of the time-of-day cycle is loaded once, its sun extracted and
// its irradiance / pre-filtered maps computed, so changing time of day is a cross-fade.
// ----------------------------------------------------------------------------------
void Renderer::updateSunFromEnvironment(Scene& scene) {
    if (m_skies.empty() || scene.sunOverride) return;
    const EnvironmentSettings& e = scene.environment;
    int a = std::clamp(e.skyA, 0, skyCount() - 1), b = std::clamp(e.skyB, 0, skyCount() - 1);
    float t = std::clamp(e.skyBlend, 0.0f, 1.0f);
    const Sky& A = *m_skies[a];
    const Sky& B = *m_skies[b];
    glm::vec3 irrA = A.sunIrradiance * e.skies[a].sunScale, irrB = B.sunIrradiance * e.skies[b].sunScale;
    glm::vec3 dir = glm::mix(A.sunDir, B.sunDir, t);
    scene.sun.direction = glm::length(dir) > 1e-3f ? glm::normalize(dir) : B.sunDir;
    glm::vec3 irr = glm::mix(irrA, irrB, t) * e.sunIntensityScale;
    float m = std::max(irr.r, std::max(irr.g, irr.b));
    scene.sun.color = m > 0 ? irr / m : glm::vec3(1.0f);
    scene.sun.intensity = m;
}

bool Renderer::loadEnvironment(Scene& scene) {
    Timer t;
    for (auto& s : m_skies) { s->maps.destroy(); s->env.destroy(); }
    m_skies.clear();
    for (SkySetup& setup : scene.environment.skies) {
        loading::report(0.72f + 0.05f * static_cast<float>(&setup - scene.environment.skies.data()), "Sky: " + setup.name);
        auto sky = std::make_unique<Sky>();
        if (!sky->env.load(setup.hdriPath)) return false;
        if (setup.alignSun) {
            // world = rotateY(yaw) * hdri rotates horizontal angles by -yaw (angle = atan2(z, x))
            glm::vec2 tgt = glm::normalize(setup.sunTargetXZ);
            float hdriAngle = std::atan2(sky->env.sunDirection.z, sky->env.sunDirection.x);
            float targetAngle = std::atan2(tgt.y, tgt.x);
            setup.yawDeg = glm::degrees(hdriAngle - targetAngle);
        }
        sky->yawDeg = setup.yawDeg;
        float yaw = glm::radians(setup.yawDeg);
        glm::vec3 d = sky->env.sunDirection;
        sky->sunDir = glm::normalize(glm::vec3(std::cos(yaw) * d.x + std::sin(yaw) * d.z, d.y,
                                               -std::sin(yaw) * d.x + std::cos(yaw) * d.z));
        sky->sunIrradiance = sky->env.sunIrradiance;
        sky->avgRadiance = sky->env.averageSkyRadiance;
        GLuint cube = m_ibl.equirectToCube(sky->env.equirect, 1024, yaw, sky->env.clampLuminance);
        m_ibl.convolve(cube, 1024, sky->maps, 32, 512, 6);
        size_t bad = IBL::countNonFinite(sky->maps.irradiance, 0);
        for (int m = 0; m < sky->maps.prefilterMips; ++m) bad += IBL::countNonFinite(sky->maps.prefiltered, m);
        glDeleteTextures(1, &cube);   // only the convolved maps (lighting) and the equirect (background) are kept
        if (bad) LOG_ERROR("sky '%s' IBL maps contain %zu non-finite values", setup.name.c_str(), bad);
        LOG_INFO("sky '%s': yaw %.1f deg, sun elevation %.1f deg, sun irradiance %.1f", setup.name.c_str(), setup.yawDeg,
                 glm::degrees(std::asin(std::clamp(sky->sunDir.y, -1.0f, 1.0f))),
                 std::max(sky->sunIrradiance.r, std::max(sky->sunIrradiance.g, sky->sunIrradiance.b)));
        m_skies.push_back(std::move(sky));
    }
    glFinish();
    LOG_INFO("%zu skies loaded and convolved in %.2f s", m_skies.size(), t.elapsed());
    updateSunFromEnvironment(scene);
    m_probesNeedFull = true;
    invalidateShadows();
    return !m_skies.empty();
}

// ----------------------------------------------------------------------------------
// Draw list, culling and instancing
// ----------------------------------------------------------------------------------
void Renderer::buildDrawList(Scene& scene, const glm::vec3& eye) {
    m_items.clear();
    scene.root.updateWorld(glm::mat4(1.0f));
    struct Entry { const SceneNode* node; bool dynamic; float fade; };
    std::vector<Entry> stack{{&scene.root, false, 1.0f}};
    while (!stack.empty()) {
        Entry e = stack.back();
        stack.pop_back();
        const SceneNode* n = e.node;
        if (!n->visible) continue;
        const bool dyn = e.dynamic || n->dynamic;
        float fade = e.fade;
        if (n->hasLod()) {   // distance band of this LOD level, measured to the node origin
            // Refinement pass: instead of a hard switch at each band edge B, both levels are drawn
            // over a fade zone of width w(B) = clamp(0.15 B, 1.5, 8) m centred on B, with
            // complementary screen-space dither (incoming fraction f = (d - B + w/2) / w), so the
            // silhouette, density and shading of trees and hedges blend instead of popping.
            float d = glm::length(glm::vec3(n->world()[3]) - eye) / std::max(settings.lodBias, 0.1f);
            auto width = [](float b) { return std::clamp(0.15f * b, 1.5f, 8.0f); };
            const bool hasIn = n->lodMin > 0.0f, hasOut = n->lodMax < 1e8f;
            float wIn = hasIn ? width(n->lodMin) : 0.0f, wOut = hasOut ? width(n->lodMax) : 0.0f;
            if (d < n->lodMin - 0.5f * wIn || d >= n->lodMax + 0.5f * wOut) continue;
            if (hasOut && d > n->lodMax - 0.5f * wOut) {                 // fading out: keeps the pixels the next level leaves
                float f = std::clamp((d - (n->lodMax - 0.5f * wOut)) / wOut, 0.0f, 1.0f);
                fade = -1.0f - f;
            } else if (hasIn && d < n->lodMin + 0.5f * wIn) {          // fading in
                float f = std::clamp((d - (n->lodMin - 0.5f * wIn)) / wIn, 0.0f, 0.999f);
                fade = f;
            }
        }
        for (const MeshDraw& d : n->draws()) {
            DrawItem it;
            it.mesh = d.mesh.get();
            it.material = d.material.get();
            it.model = n->world();
            it.bounds = d.mesh->bounds().transformed(it.model);
            it.distance = glm::length(it.bounds.center() - eye);
            it.dynamic = dyn;
            it.lodFade = fade;
            m_items.push_back(it);
        }
        for (auto& c : n->children()) stack.push_back({c.get(), dyn, fade});
    }
}

static bool isTransparent(const Material& m) {
    return m.alphaMode == AlphaMode::Glass || m.alphaMode == AlphaMode::Additive || m.shading == ShadingModel::Flame ||
           m.shading == ShadingModel::Water || m.shading == ShadingModel::Sea;
}

// Culls the draw list against a frustum, sorts it and merges consecutive identical
// (mesh, material) pairs into instanced batches. Their transforms are appended to the
// per-frame instance buffer.
void Renderer::collect(const glm::mat4& viewProj, Filter f, bool skipGlass, const glm::vec3& eye, std::vector<Batch>& out) {
    out.clear();
    Frustum fr(viewProj);
    m_scratchIdx.clear();
    for (int i = 0; i < static_cast<int>(m_items.size()); ++i) {
        const DrawItem& it = m_items[i];
        const Material& m = *it.material;
        bool transparent = isTransparent(m);
        if (f == Filter::Opaque && transparent) continue;
        if (f == Filter::Transparent && !transparent) continue;
        if (f == Filter::ShadowCasters && (transparent || !m.castShadow)) continue;
        if (f == Filter::ShadowCasters && m_casterFilter != 0 && it.dynamic != (m_casterFilter == 2)) continue;
        if (skipGlass && m.alphaMode == AlphaMode::Glass) continue;
        if (!fr.visible(it.bounds)) { ++m_stats.culled; continue; }
        m_scratchIdx.push_back(i);
    }
    if (f == Filter::Transparent) {   // back to front so blending composes correctly
        for (int i : m_scratchIdx) m_items[i].distance = glm::length(m_items[i].bounds.center() - eye);
        std::sort(m_scratchIdx.begin(), m_scratchIdx.end(), [&](int a, int b) { return m_items[a].distance > m_items[b].distance; });
    } else {                          // group by material, then mesh -> state changes minimised, instancing maximised
        std::sort(m_scratchIdx.begin(), m_scratchIdx.end(), [&](int a, int b) {
            const DrawItem& A = m_items[a];
            const DrawItem& B = m_items[b];
            if (A.material != B.material) return A.material < B.material;
            return A.mesh < B.mesh;
        });
    }
    if (m_scratchIdx.empty()) return;
    int n = static_cast<int>(m_scratchIdx.size());
    if (m_instanceOffset + n > m_instanceCapacity) {
        if (n > m_instanceCapacity) {
            m_instanceCapacity = n * 2;
            LOG_WARN("instance buffer grown to %d", m_instanceCapacity);
        }
        // orphan: the driver gives us fresh storage while earlier draws keep the old one
        glNamedBufferData(m_instanceSSBO, sizeof(gpu::Instance) * m_instanceCapacity, nullptr, GL_STREAM_DRAW);
        m_instanceOffset = 0;
    }
    m_instanceScratch.resize(n);
    for (int k = 0; k < n; ++k) {
        const DrawItem& it = m_items[m_scratchIdx[k]];
        m_instanceScratch[k].model = it.model;
        m_instanceScratch[k].normalMat = glm::mat4(glm::inverseTranspose(glm::mat3(it.model)));
        m_instanceScratch[k].normalMat[3][3] = it.lodFade;   // LOD cross-fade code (unused element of the 3x3 normal matrix)
        const DrawItem* prev = k > 0 ? &m_items[m_scratchIdx[k - 1]] : nullptr;
        if (prev && prev->mesh == it.mesh && prev->material == it.material && f != Filter::Transparent) {
            out.back().count++;
        } else {
            out.push_back({it.mesh, it.material, m_instanceOffset + k, 1});
        }
    }
    glNamedBufferSubData(m_instanceSSBO, sizeof(gpu::Instance) * m_instanceOffset, sizeof(gpu::Instance) * n, m_instanceScratch.data());
    m_instanceOffset += n;
}

void Renderer::drawBatches(Shader& s, const std::vector<Batch>& batches, const Scene& scene, bool bindMaterials,
                           bool skipGroundCover) {
    const Material* last = nullptr;
    GLint baseLoc = s.loc("uInstanceBase");
    for (const Batch& b : batches) {
        if (skipGroundCover && b.material->groundNormal > 0.0f) continue;
        if (bindMaterials && b.material != last) { bindMaterial(s, *b.material, scene); last = b.material; }
        glUniform1i(baseLoc, b.firstInstance);
        b.mesh->drawInstanced(b.count);
        ++m_stats.drawCalls;
        m_stats.instances += b.count;
        m_stats.triangles += static_cast<size_t>(b.mesh->indexCount() / 3) * b.count;
    }
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
}

// ----------------------------------------------------------------------------------
// Lights
// ----------------------------------------------------------------------------------
void Renderer::uploadLights(const Scene& scene, float time) {
    static std::vector<gpu::Light> L;
    L.clear();
    m_spotLights.clear();
    for (size_t i = 0; i < scene.lights.size(); ++i) {
        const LocalLight& l = scene.lights[i];
        float level = sceneGroupLevel(scene, l.group);
        int tile = -1;
        // shadow tiles are assigned whether the light is on or off: switching a lamp
        // then never forces a shadow re-render
        bool spot = l.cosOuter > -1.5f;
        if (l.castShadow && spot && settings.spotShadows && static_cast<int>(m_spotLights.size()) < gpu::kMaxSpotShadows) {
            tile = static_cast<int>(m_spotLights.size());
            m_spotLights.push_back(static_cast<int>(i));
        }
        if (level <= 0.001f || static_cast<int>(L.size()) >= gpu::kMaxLights) continue;
        float flick = 1.0f;
        if (l.flicker > 0.0f) {
            float s = std::sin(time * 7.3f) * 0.5f + std::sin(time * 13.1f + 1.3f) * 0.3f + std::sin(time * 23.7f + 2.1f) * 0.2f;
            flick = 1.0f + l.flicker * s;
        }
        gpu::Light g;
        g.posRange = glm::vec4(l.position, l.range);
        g.color = glm::vec4(l.color * l.intensity * level * flick, l.sourceRadius);
        g.dirCosOuter = glm::vec4(glm::normalize(l.direction), l.cosOuter);
        g.params = glm::vec4(l.cosInner, static_cast<float>(tile), l.contactShadow ? 1.0f : 0.0f, 0.0f);
        L.push_back(g);
    }
    m_stats.lights = static_cast<int>(L.size());
    if (!L.empty()) glNamedBufferSubData(m_lightSSBO, 0, sizeof(gpu::Light) * L.size(), L.data());
}

void Renderer::uploadLightData(const Scene& scene) {
    gpu::LightData D{};
    const bool sunOn = scene.sun.enabled && scene.sun.direction.y > 0.0f && scene.sun.intensity > 0.0f;
    D.sunDir = glm::vec4(scene.sun.direction, sunOn ? 1.0f : 0.0f);
    // Phase 7: under rain clouds the direct sun is almost gone (x 0.08 in full rain)
    const float sunVeil = 1.0f - 0.92f * std::clamp(weather.rain, 0.0f, 1.0f);
    D.sunColor = glm::vec4(scene.sun.color * scene.sun.intensity * sunVeil, std::tan(scene.sun.angularRadius));
    for (int c = 0; c < ShadowMap::kCascades; ++c) {
        D.sunViewProj[c] = m_shadow.viewProj(c);
        D.sunShadow[c] = glm::vec4(m_shadow.texelWorldSize(c), m_shadow.depthRange(c), 0, 0);
    }
    D.lightCount = glm::ivec4(m_stats.lights, static_cast<int>(m_spotLights.size()), 0, 0);
    const float tiles = static_cast<float>(m_spotAtlasSize / m_spotTile);
    D.atlas = glm::vec4(1.0f / tiles, 1.0f / m_spotAtlasSize, tiles, 0.0f);
    glNamedBufferSubData(m_lightUBO, 0, sizeof(D), &D);
}

// Hash of the shadow casters inside a region: meshes + transforms of every opaque caster
// whose world bounds overlap it. Comparing with the last rendered value decides whether a
// cached shadow map is still valid.
unsigned long long Renderer::casterHash(const AABB& region, int dynamic) const {
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&h](const void* p, size_t n) {
        const uint32_t* w = static_cast<const uint32_t*>(p);
        for (size_t i = 0; i < n / 4; ++i) { h ^= w[i]; h *= 1099511628211ull; h ^= h >> 29; }
    };
    for (const DrawItem& it : m_items) {
        if (!it.material->castShadow || isTransparent(*it.material) || it.dynamic != (dynamic == 1)) continue;
        const AABB& b = it.bounds;
        if (b.valid() && (b.max.x < region.min.x || b.min.x > region.max.x || b.max.y < region.min.y || b.min.y > region.max.y ||
                          b.max.z < region.min.z || b.min.z > region.max.z))
            continue;
        uintptr_t p = reinterpret_cast<uintptr_t>(it.mesh);
        mix(&p, sizeof(p));
        // position (0.1 mm) and rotation / scale columns (1e-5), quantised: float noise far
        // below anything a shadow map can resolve must not force a re-render
        int32_t q[9];
        for (int k = 0; k < 3; ++k) {
            q[k] = static_cast<int32_t>(std::lround(it.model[3][k] * 1e4f));
            q[3 + k] = static_cast<int32_t>(std::lround(it.model[0][k] * 1e5f));
            q[6 + k] = static_cast<int32_t>(std::lround(it.model[2][k] * 1e5f));
        }
        mix(q, sizeof(q));
    }
    return h;
}

// ----------------------------------------------------------------------------------
// Frame constants
// ----------------------------------------------------------------------------------
void Renderer::uploadProbes(const Scene& scene, bool capture) {
    gpu::ProbeData P{};
    for (int i = 0; i < gpu::kMaxProbes; ++i) {
        if (i < static_cast<int>(scene.probes.size())) {
            const ProbeVolume& p = scene.probes[i];
            bool use = settings.probes || capture;
            P.probeMin[i] = glm::vec4(p.box.min, use ? 1.0f : 0.0f);
            P.probeMax[i] = glm::vec4(p.box.max, 1.0f);
            P.probeCenter[i] = glm::vec4(p.capturePosition, static_cast<float>(m_probePreMips - 1));
        } else {
            P.probeCenter[i] = glm::vec4(0, 0, 0, 1);
        }
    }
    glNamedBufferSubData(m_probeUBO, 0, sizeof(P), &P);
}

void Renderer::uploadFrame(const Scene& scene, const glm::mat4& view, const glm::mat4& proj, const glm::vec3& eye,
                           int w, int h, float time, bool capture) {
    const EnvironmentSettings& e = scene.environment;
    gpu::FrameData f{};
    f.view = view;
    f.proj = proj;
    f.viewProj = proj * view;
    f.invView = glm::inverse(view);
    f.invProj = glm::inverse(proj);
    f.prevViewProj = m_prevViewProj;
    if (m_cameraCut) {   // every point projects off screen (x = 10) -> SSR finds no history this frame
        f.prevViewProj = glm::mat4(0.0f);
        f.prevViewProj[3] = glm::vec4(10.0f, 0.0f, 0.0f, 1.0f);
        if (!capture) m_cameraCut = false;
    }
    f.camPos = glm::vec4(eye, time);
    f.screen = glm::vec4(w, h, 1.0f / w, 1.0f / h);
    f.features = glm::vec4(settings.shadows, settings.ssao && !capture, settings.normalMaps, settings.ibl);
    int dbg = capture ? 0 : static_cast<int>(settings.debugView);
    float fog = settings.fog ? e.fogDensity : 0.0f;
    f.features2 = glm::vec4(static_cast<float>(dbg), settings.specular ? 1.0f : 0.0f, fog, capture ? 1.0f : 0.0f);
    f.features3 = glm::vec4(settings.ssr && m_hasPrevFrame && !capture ? 1.0f : 0.0f, settings.contactShadows ? 1.0f : 0.0f,
                            settings.spotShadows ? 1.0f : 0.0f, static_cast<float>(std::min<size_t>(scene.probes.size(), gpu::kMaxProbes)));
    glm::vec3 fogCol(0.0f);
    if (!m_skies.empty()) {
        int a = std::clamp(e.skyA, 0, skyCount() - 1), b = std::clamp(e.skyB, 0, skyCount() - 1);
        const Sky& A = *m_skies[a];
        const Sky& B = *m_skies[b];
        float ia = e.skies[a].intensity * e.skyIntensity, ib = e.skies[b].intensity * e.skyIntensity;
        f.skyA = glm::vec4(std::cos(glm::radians(A.yawDeg)), std::sin(glm::radians(A.yawDeg)), static_cast<float>(A.maps.prefilterMips - 1), ia);
        f.skyB = glm::vec4(std::cos(glm::radians(B.yawDeg)), std::sin(glm::radians(B.yawDeg)), static_cast<float>(B.maps.prefilterMips - 1), ib);
        f.skyMix = glm::vec4(a == b ? 0.0f : std::clamp(e.skyBlend, 0.0f, 1.0f), 1.0f, settings.flatAmbient * e.skyIntensity, e.emissiveScale);
        fogCol = glm::mix(A.avgRadiance * ia, B.avgRadiance * ib, f.skyMix.x) * e.skyTint;
    }
    // Phase 7: rain. Overcast light: the sky (and its image-based light) ~30 % darker, fog
    // denser and greyer; at rain = 0 every value is exactly the clear-weather one.
    const float rain = std::clamp(weather.rain, 0.0f, 1.0f);
    if (rain > 0.0f) {
        f.skyA.w *= 1.0f - 0.3f * rain;
        f.skyB.w *= 1.0f - 0.3f * rain;
        f.features2.z *= 1.0f + 2.5f * rain;
        float l = glm::dot(fogCol, glm::vec3(0.2126f, 0.7152f, 0.0722f));
        fogCol = glm::mix(fogCol, glm::vec3(l) * glm::vec3(0.93f, 0.96f, 1.0f) * 0.8f, 0.7f * rain);
    }
    f.rainViewProj = m_rainVP;
    f.weather = glm::vec4(rain, std::clamp(weather.wetness, 0.0f, 1.0f), m_rainMapReady ? 1.0f : 0.0f, time);
    f.weather2 = glm::vec4(weather.cameraVelocity, m_rainRange);
    f.carFrame = weather.carInv;
    f.carInfo = glm::vec4(weather.car ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    f.skyTint = glm::vec4(e.skyTint, 0.0f);
    f.fogColor = glm::vec4(fogCol, 30.0f);
    // clusters: slice = log(z) * scale + bias  (exponential depth distribution)
    const float nearZ = 0.05f, farZ = 250.0f;
    float S = static_cast<float>(m_clusterDims.z);
    f.cluster = glm::vec4(m_clusterDims.x, m_clusterDims.y, S, S / std::log(farZ / nearZ));
    f.cluster2 = glm::vec4(-S * std::log(nearZ) / std::log(farZ / nearZ), nearZ, farZ, static_cast<float>(gpu::kClusterTilePx));
    glNamedBufferSubData(m_frameUBO, 0, sizeof(f), &f);
}

void Renderer::bindLightingTextures(bool capture) {
    glBindTextureUnit(6, m_shadow.depthTexture());
    glBindSampler(6, m_shadow.compareSampler());
    glBindTextureUnit(7, m_shadow.depthTexture());
    glBindSampler(7, m_shadow.rawSampler());
    glBindTextureUnit(8, settings.ssao && !capture ? m_aoBlur : m_textures.white()->id);
    glBindTextureUnit(9, m_ibl.brdfLUT());
    glBindTextureUnit(14, m_probeIrr);
    glBindTextureUnit(15, m_probePre);
    glBindTextureUnit(16, m_spotAtlas);
    glBindSampler(16, m_spotCompare);
    glBindTextureUnit(17, m_preDepth);
    glBindTextureUnit(18, m_prevColor);
    glBindTextureUnit(19, m_opaqueColor);
}

// Phase 6 lawn: upload the turf / height map once (RG32F, bilinear, zero outside), then
// set the blade uniforms on both programs built from pbr.vert (depth pre-pass + shading).
void Renderer::bindGrass(const Scene& scene) {
    const GrassField& g = scene.grass;
    if (g.width <= 0 || g.map.empty()) return;
    if (!m_grassTex || m_grassData != g.map.data()) {
        if (m_grassTex) glDeleteTextures(1, &m_grassTex);
        glCreateTextures(GL_TEXTURE_2D, 1, &m_grassTex);
        glTextureStorage2D(m_grassTex, 1, GL_RG32F, g.width, g.depth);
        glTextureSubImage2D(m_grassTex, 0, 0, 0, g.width, g.depth, GL_RG, GL_FLOAT, g.map.data());
        glTextureParameteri(m_grassTex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(m_grassTex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(m_grassTex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTextureParameteri(m_grassTex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        const float border[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        glTextureParameterfv(m_grassTex, GL_TEXTURE_BORDER_COLOR, border);
        m_grassData = g.map.data();
    }
    glBindTextureUnit(22, m_grassTex);
    for (Shader* s : {&m_pbr, &m_prepass}) {
        s->use();
        s->set("uGrassRect", g.rect);
        s->set("uGrassLod", g.lod);
        for (int i = 0; i < 4; ++i) {
            char n[24];
            std::snprintf(n, sizeof(n), "uGrassBend[%d]", i);
            s->set(n, g.benders[i]);
        }
    }
}

void Renderer::bindMaterial(Shader& s, const Material& m, const Scene& scene) {
    float level = sceneGroupLevel(scene, m.lightGroup);
    s.set("uBaseColor", m.baseColor);
    s.set("uEmissive", m.emissive * m.emissiveIntensity * level);
    s.set("uPBR", glm::vec4(m.metallic, m.roughness, m.normalMap ? m.normalScale : 0.0f, m.occlusionMap ? m.occlusionStrength : 0.0f));
    s.set("uUV", glm::vec4(m.uvScale, m.uvOffset));
    s.set("uUV2", glm::vec4(m.uvRotation, m.macroVariation, m.normalUVScale));
    s.set("uChannels", glm::ivec4(m.roughnessChannel, m.metallicChannel, m.occlusionChannel, static_cast<int>(m.shading)));
    const bool a2c = m_a2cPass && m.alphaMode == AlphaMode::Mask && m.alphaToCoverage;
    s.set("uModes", glm::ivec4(static_cast<int>(m.alphaMode), m.doubleSided ? 1 : 0, a2c ? 1 : 0, 0));
    if (a2c) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE); else glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    s.set("uAlphaCutoff", m.alphaCutoff);
    s.set("uTransmission", m.transmission);
    s.set("uClearcoat", glm::vec4(m.clearcoat, m.clearcoatRoughness, 0, 0));
    s.set("uSheen", glm::vec4(m.sheenColor, m.sheenRoughness));
    s.set("uWater", glm::vec4(m.waterLevel, m.caustics, 0, 0));
    s.set("uWaterAbsorb", glm::vec4(m.waterAbsorption, 0));
    s.set("uWaterScatter", glm::vec4(m.waterScatter, 0));
    s.set("uWaterGlow", glm::vec4(m.waterGlow * (m.waterGlowGroup >= 0 ? sceneGroupLevel(scene, m.waterGlowGroup) : 0.0f), 0));
    s.set("uWind", settings.wind ? m.wind : glm::vec4(0.0f));
    s.set("uFade", glm::vec4(m.distanceFade, m.groundNormal, m.grassBlades ? 1.0f : m.lawnStripes ? 2.0f : 0.0f));
    TexturePtr white = m_textures.white();
    auto id = [&](const TexturePtr& t, const TexturePtr& fallback) { return t && t->id ? t->id : fallback->id; };
    glBindTextureUnit(0, id(m.albedoMap, white));
    glBindTextureUnit(1, id(m.normalMap, m_textures.flatNormal()));
    glBindTextureUnit(2, id(m.roughnessMap, white));
    glBindTextureUnit(3, id(m.metallicMap, white));
    glBindTextureUnit(4, id(m.occlusionMap, white));
    glBindTextureUnit(5, id(m.emissiveMap, white));
    if (m.doubleSided || m_shadowPass) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
}

// ----------------------------------------------------------------------------------
// Shadow passes (cached)
// ----------------------------------------------------------------------------------
void Renderer::renderSunShadows(const Scene& scene) {
    if (!settings.shadows || !scene.sun.enabled || scene.sun.direction.y <= 0.0f || scene.sun.intensity <= 0.0f) return;
    // Per cascade, two caches: the STATIC casters (everything but the driven car) are
    // rendered into a static layer only when they or the sun change; the live layer is
    // that copy (glCopyImageSubData, ~0.2 ms) plus the DYNAMIC casters drawn on top,
    // refreshed only while a dynamic caster is in (or has just left) the cascade.
    glm::vec3 sd = glm::round(scene.sun.direction * 20000.0f);   // ignore sub-0.003 deg changes
    unsigned long long sunKey = static_cast<unsigned long long>(static_cast<long long>(sd.x * 3.0f + sd.y * 7.0f + sd.z * 13.0f)) * 0x9E3779B97F4A7C15ull;
    bool started = false;
    auto begin = [&] {
        if (started) return;
        started = true;
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        // slope-scaled depth bias pushes depth away proportional to the surface slope (fights acne)
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 2.0f);
        m_shadowShader.use();
        m_shadowPass = true;
    };
    for (int c = 0; c < ShadowMap::kCascades; ++c) {
        const AABB& bounds = c == 0 || !scene.siteBounds.valid() ? scene.shadowBounds : scene.siteBounds;
        AABB r = bounds;
        r.min -= glm::vec3(4.0f);
        r.max += glm::vec3(4.0f, 30.0f, 4.0f);
        unsigned long long hs = casterHash(r, 0) ^ sunKey, hd = casterHash(r, 1) ^ sunKey;
        const unsigned long long emptyDyn = casterHash(AABB{glm::vec3(1e9f), glm::vec3(1e9f)}, 1) ^ sunKey;
        bool staticDirty = hs != m_sunShadowHash[c], dynDirty = hd != m_sunDynHash[c];
        if (!staticDirty && !dynDirty) continue;
        begin();
        m_shadow.fit(c, scene.sun.direction, bounds);
        m_shadowShader.set("uLightViewProj", m_shadow.viewProj(c));
        glViewport(0, 0, m_shadow.size(), m_shadow.size());
        if (staticDirty) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_shadow.staticFbo(c));
            glClear(GL_DEPTH_BUFFER_BIT);
            m_casterFilter = 1;
            collect(m_shadow.viewProj(c), Filter::ShadowCasters, true, glm::vec3(0.0f), m_tmpBatches);
            drawBatches(m_shadowShader, m_tmpBatches, scene, true);   // culling off: open meshes cast too
            m_sunShadowHash[c] = hs;
            ++m_stats.shadowRenders;
        }
        m_shadow.restoreStatic(c);
        if (hd != emptyDyn) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_shadow.fbo(c));
            m_casterFilter = 2;
            collect(m_shadow.viewProj(c), Filter::ShadowCasters, true, glm::vec3(0.0f), m_tmpBatches);
            drawBatches(m_shadowShader, m_tmpBatches, scene, true);
        }
        m_casterFilter = 0;
        m_sunDynHash[c] = hd;
    }
    if (!started) return;
    m_shadowPass = false;
    glDisable(GL_POLYGON_OFFSET_FILL);
}

void Renderer::renderSpotShadows(const Scene& scene) {
    if (!settings.shadows || !settings.spotShadows || m_spotLights.empty()) return;
    // per tile: the casters inside the light's range + the light itself; only changed tiles
    // are cleared (scissored) and re-rendered
    m_spotTileHash.resize(m_spotLights.size(), 0);
    std::vector<unsigned long long> th(m_spotLights.size());
    bool any = false;
    for (size_t t = 0; t < m_spotLights.size(); ++t) {
        const LocalLight& l = scene.lights[m_spotLights[t]];
        const AABB lr{l.position - glm::vec3(l.range), l.position + glm::vec3(l.range)};
        unsigned long long h = casterHash(lr, 0) ^ (casterHash(lr, 1) * 0x9E3779B97F4A7C15ull);   // static + the car
        const float* f[] = {&l.position.x, &l.position.y, &l.position.z, &l.direction.x, &l.direction.y, &l.direction.z, &l.cosOuter, &l.range};
        for (const float* v : f) { uint32_t w; std::memcpy(&w, v, 4); h ^= w; h *= 1099511628211ull; }
        th[t] = h;
        any |= h != m_spotTileHash[t];
    }
    if (!any) return;
    const int perRow = m_spotAtlasSize / m_spotTile;
    glBindFramebuffer(GL_FRAMEBUFFER, m_spotFBO);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.2f, 2.0f);
    m_shadowShader.use();
    m_shadowPass = true;
    for (size_t t = 0; t < m_spotLights.size(); ++t) {
        const LocalLight& l = scene.lights[m_spotLights[t]];
        glm::vec3 dir = glm::normalize(l.direction);
        glm::vec3 up = std::abs(dir.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
        float fov = 2.0f * std::acos(std::clamp(l.cosOuter, -0.99f, 0.999f)) + glm::radians(6.0f);
        glm::mat4 vp = glm::perspective(std::min(fov, glm::radians(170.0f)), 1.0f, 0.05f, l.range) *
                       glm::lookAt(l.position, l.position + dir, up);
        m_spotMatrices[t] = vp;
        if (th[t] == m_spotTileHash[t]) continue;
        m_spotTileHash[t] = th[t];
        int x = static_cast<int>(t) % perRow, y = static_cast<int>(t) / perRow;
        glViewport(x * m_spotTile, y * m_spotTile, m_spotTile, m_spotTile);
        glScissor(x * m_spotTile, y * m_spotTile, m_spotTile, m_spotTile);
        glClear(GL_DEPTH_BUFFER_BIT);
        m_shadowShader.set("uLightViewProj", vp);
        collect(vp, Filter::ShadowCasters, true, l.position, m_tmpBatches);
        drawBatches(m_shadowShader, m_tmpBatches, scene, true);
        ++m_stats.shadowRenders;
    }
    m_shadowPass = false;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glNamedBufferSubData(m_spotMatrixSSBO, 0, sizeof(glm::mat4) * m_spotLights.size(), m_spotMatrices.data());
}

// ----------------------------------------------------------------------------------
// Phase 7: rain
// ----------------------------------------------------------------------------------
// Cover map: the static scene seen from straight above through a 120 x 120 m orthographic
// box around the villa (2048^2 depth, ~6 cm texels), drawn with the shadow shader (alpha-
// tested leaves included, glass excluded). Depth is linear in an orthographic view, so a
// stored depth d means "the topmost surface is at y = top - d * range". Built once, the
// first time it rains (~2 ms), then read back once for the CPU-side indoor test.
void Renderer::buildRainMap(const Scene& scene) {
    Timer t;
    const glm::vec2 c(0.0f, 2.0f);
    const float half = 60.0f;
    m_rainTop = 60.0f;
    m_rainRange = 90.0f;   // y from +60 down to -30 m
    glm::mat4 view = glm::lookAt(glm::vec3(c.x, m_rainTop, c.y), glm::vec3(c.x, m_rainTop - 1.0f, c.y), glm::vec3(0.0f, 0.0f, -1.0f));
    glm::mat4 proj = glm::ortho(-half, half, -half, half, 0.0f, m_rainRange);
    m_rainVP = proj * view;
    if (!m_rainMap) {
        m_rainMap = makeTexture2D(GL_DEPTH_COMPONENT32F, kRainMapSize, kRainMapSize, 1, GL_NEAREST);
        glTextureParameteri(m_rainMap, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(m_rainMap, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_rainFBO = makeFBO(0, m_rainMap);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_rainFBO);
    glViewport(0, 0, kRainMapSize, kRainMapSize);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glClear(GL_DEPTH_BUFFER_BIT);
    m_shadowShader.use();
    m_shadowShader.set("uLightViewProj", m_rainVP);
    m_shadowPass = true;
    m_casterFilter = 1;   // static casters only (the car is handled by the drop shader)
    collect(m_rainVP, Filter::ShadowCasters, true, glm::vec3(0.0f), m_tmpBatches);
    drawBatches(m_shadowShader, m_tmpBatches, scene, true);
    m_casterFilter = 0;
    m_shadowPass = false;
    m_rainDepth.resize(static_cast<size_t>(kRainMapSize) * kRainMapSize);
    glGetTextureImage(m_rainMap, 0, GL_DEPTH_COMPONENT, GL_FLOAT, static_cast<GLsizei>(m_rainDepth.size() * sizeof(float)), m_rainDepth.data());
    m_rainMapReady = true;
    LOG_INFO("rain cover map %dx%d built in %.1f ms", kRainMapSize, kRainMapSize, t.elapsed() * 1000.0);
}

float Renderer::rainCoverHeight(float x, float z) const {
    if (!m_rainMapReady) return -1e9f;
    glm::vec4 c = m_rainVP * glm::vec4(x, 0.0f, z, 1.0f);
    glm::vec2 uv = glm::vec2(c) * 0.5f + 0.5f;
    if (uv.x < 0.0f || uv.y < 0.0f || uv.x >= 1.0f || uv.y >= 1.0f) return -1e9f;
    int ix = static_cast<int>(uv.x * kRainMapSize), iy = static_cast<int>(uv.y * kRainMapSize);
    float d = m_rainDepth[static_cast<size_t>(iy) * kRainMapSize + ix];
    return d >= 1.0f ? -1e9f : m_rainTop - d * m_rainRange;
}

// Drops: 22 000 streaks at full rain (fewer in light rain), alpha-blended over the lit
// scene with depth test (hidden behind walls, glass and the car), no depth writes.
void Renderer::renderRain() {
    if (weather.rain <= 0.001f) return;
    const float drops = 22000.0f;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    m_rain.use();
    m_rain.set("uBox", glm::vec3(40.0f, 24.0f, 40.0f));
    m_rain.set("uDrops", drops);
    glBindVertexArray(m_emptyVAO);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(drops * weather.rain) + 1);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void Renderer::renderSky() {
    if (m_skies.empty()) return;
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    m_sky.use();
    glBindVertexArray(m_emptyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

// ----------------------------------------------------------------------------------
// Clustered light culling (compute): each thread = one froxel, tests every light's
// bounding sphere against the froxel's view-space box and writes its light list.
// ----------------------------------------------------------------------------------
void Renderer::cullLights(const Camera& camera) {
    (void)camera;
    m_clusterCull.use();
    m_clusterCull.set("uLightCountIn", m_stats.lights);
    int total = m_clusterDims.x * m_clusterDims.y * m_clusterDims.z;
    glDispatchCompute((total + 63) / 64, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
}

void Renderer::renderPrepassAndSSAO(const Scene& scene, const Camera& camera) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_preFBO);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glClearColor(0, 0, 1, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    m_prepass.use();
    m_a2cPass = false;
    // Lawn grass (ground-normal materials) stays out of this depth: it is shaded as part of
    // the turf, so it must neither occlude the ground in SSAO nor cast screen-space contact
    // shadows (thousands of 14 cm clumps would otherwise darken the lawn in blotches).
    drawBatches(m_prepass, m_viewOpaque, scene, true, true);
    if (!settings.ssao) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(m_emptyVAO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_aoFBO);
    m_ssao.use();
    glUniform3fv(m_ssao.loc("uKernel"), 16, &m_ssaoKernel[0].x);
    m_ssao.set("uRadius", settings.ssaoRadius);
    m_ssao.set("uIntensity", settings.ssaoIntensity);
    glBindTextureUnit(0, m_preDepth);
    glBindTextureUnit(1, m_preNormal);
    glBindTextureUnit(2, m_noiseTex);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindFramebuffer(GL_FRAMEBUFFER, m_aoBlurFBO);
    m_ssaoBlur.use();
    m_ssaoBlur.set("uScreenInfo", glm::vec4(1.0f / m_width, 1.0f / m_height, camera.nearPlane, camera.farPlane));
    glBindTextureUnit(0, m_aoRaw);
    glBindTextureUnit(1, m_preDepth);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

// ----------------------------------------------------------------------------------
// Light probes. A probe = the room rendered into a cube map from inside, convolved into
// irradiance (diffuse) and GGX-prefiltered (specular) maps. Updates are spread over
// frames (a few faces per frame) and blended, which removes the frame-time spikes of
// a full re-capture and makes lighting changes fade instead of pop. Every capture sees
// the previous probes as ambient light, so repeated updates add light bounces.
// ----------------------------------------------------------------------------------
void Renderer::renderProbeFace(Scene& scene, int probe, int face, float time) {
    const glm::mat4 proj = IBL::faceProjection(0.05f, 300.0f);
    const glm::vec3 eye = scene.probes[probe].capturePosition;
    const glm::mat4 view = IBL::faceView(face, eye);
    m_capturePass = true;
    uploadFrame(scene, view, proj, eye, m_captureSize, m_captureSize, time, true);
    glBindFramebuffer(GL_FRAMEBUFFER, m_captureFBO);
    glNamedFramebufferTextureLayer(m_captureFBO, GL_COLOR_ATTACHMENT0, m_captureCube, 0, face);
    glViewport(0, 0, m_captureSize, m_captureSize);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    m_pbr.use();
    bindLightingTextures(true);
    m_a2cPass = false;
    collect(proj * view, Filter::Opaque, true, eye, m_tmpBatches);
    drawBatches(m_pbr, m_tmpBatches, scene, true);
    renderSky();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    glDepthMask(GL_FALSE);
    m_pbr.use();
    collect(proj * view, Filter::Transparent, true, eye, m_tmpBatches);
    drawBatches(m_pbr, m_tmpBatches, scene, true);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    m_capturePass = false;
    ++m_stats.probeFacesThisFrame;
}

void Renderer::captureAllProbes(Scene& scene, float time) {
    const int count = std::min<int>(gpu::kMaxProbes, static_cast<int>(scene.probes.size()));
    if (count == 0) return;
    Timer t;
    uploadProbes(scene, true);
    const float zero[4] = {0, 0, 0, 0};
    glClearTexImage(m_probeIrr, 0, GL_RGBA, GL_FLOAT, zero);
    for (int m = 0; m < m_probePreMips; ++m) glClearTexImage(m_probePre, m, GL_RGBA, GL_FLOAT, zero);
    // bounce 0: direct light + sky through the openings; bounces 1, 2: light reflected
    // by floors and walls, read from the previous pass
    for (int bounce = 0; bounce < 3; ++bounce) {
        for (int i = 0; i < count; ++i) {
            for (int face = 0; face < 6; ++face) renderProbeFace(scene, i, face, time);
            glGenerateTextureMipmap(m_captureCube);
            m_ibl.convolveIntoArray(m_captureCube, m_captureSize, m_probeIrr, m_probeIrrSize, m_probePre, m_probePreSize,
                                    m_probePreMips, i, 1.0f);
        }
    }
    glFinish();
    m_stats.probeCaptureMs = t.elapsed() * 1000.0;
    m_stats.probeCaptures++;
    LOG_INFO("light probes: %d probes x 3 bounces captured in %.1f ms", count, m_stats.probeCaptureMs);
    if (m_stats.probeCaptures == 1) {   // validation: mean irradiance per probe, non-finite texels
        const int n = m_probeIrrSize * m_probeIrrSize * 6;
        std::vector<float> data(static_cast<size_t>(n) * 4 * gpu::kMaxProbes);
        glGetTextureImage(m_probeIrr, 0, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(data.size() * sizeof(float)), data.data());
        for (int i = 0; i < count; ++i) {
            double sum = 0; size_t bad = 0;
            for (int k = 0; k < n * 4; ++k) {
                float v = data[static_cast<size_t>(i) * n * 4 + k];
                if (!std::isfinite(v)) ++bad; else if (k % 4 != 3) sum += v;
            }
            if (bad) LOG_ERROR("probe '%s': %zu non-finite irradiance values", scene.probes[i].name.c_str(), bad);
            else LOG_INFO("probe '%s': mean irradiance %.4f", scene.probes[i].name.c_str(), sum / (n * 3.0));
        }
    }
}

void Renderer::updateProbesIncremental(Scene& scene, float time) {
    const int count = std::min<int>(gpu::kMaxProbes, static_cast<int>(scene.probes.size()));
    if (count == 0 || m_probeCycles <= 0) return;
    uploadProbes(scene, true);
    int budget = std::max(1, settings.probeFacesPerFrame);
    while (budget > 0 && m_probeCycles > 0) {
        if (m_probeFace < 6) {
            renderProbeFace(scene, m_probeCursor, m_probeFace, time);
            ++m_probeFace;
            --budget;
            continue;
        }
        glGenerateTextureMipmap(m_captureCube);
        m_ibl.convolveIntoArray(m_captureCube, m_captureSize, m_probeIrr, m_probeIrrSize, m_probePre, m_probePreSize,
                                m_probePreMips, m_probeCursor, settings.probeBlend);
        m_stats.probeUpdates++;
        budget -= 2;   // convolution costs about two faces
        m_probeFace = 0;
        if (++m_probeCursor >= count) { m_probeCursor = 0; --m_probeCycles; }
    }
}

// ----------------------------------------------------------------------------------
// Auto exposure (histogram based, EV space). A compute pass builds a 128-bin histogram
// of log2 luminance (centre weighted); a second pass takes the mean of the bins between
// the low and high percentiles - ignoring the darkest pixels and tiny very bright ones
// such as the sun or lamp filaments - clamps it to the time-of-day limits and moves the
// adapted value towards it in stops, with a maximum rate: no flashes or sudden jumps.
// ----------------------------------------------------------------------------------
void Renderer::computeExposure(const Scene& scene, float dt) {
    const float minLog = -12.0f, rangeLog = 26.0f;
    m_histogram.use();
    m_histogram.set("uParams", glm::vec4(minLog, 1.0f / rangeLog, static_cast<float>(m_width), static_cast<float>(m_height)));
    glBindImageTexture(0, m_hdrColor, 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA16F);
    glDispatchCompute((m_width + 15) / 16, (m_height + 15) / 16, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    const EnvironmentSettings& e = scene.environment;
    m_exposure.use();
    m_exposure.set("uParams", glm::vec4(minLog, rangeLog, std::min(dt, 0.25f), m_resetAdaptation ? 1.0f : 0.0f));
    m_exposure.set("uClamp", glm::vec4(e.exposureMinLog2, e.exposureMaxLog2, e.exposureBias, 0.0f));
    m_exposure.set("uSpeed", glm::vec4(settings.adaptSpeedUp, settings.adaptSpeedDown, settings.adaptMaxRate, 0.0f));
    m_exposure.set("uPercent", glm::vec4(settings.meterLowPercent, settings.meterHighPercent, static_cast<float>(m_width) * m_height, 0.0f));
    glDispatchCompute(1, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_UNIFORM_BARRIER_BIT);
    m_resetAdaptation = false;
}

void Renderer::computeBloom() {
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(m_emptyVAO);
    glDisable(GL_BLEND);
    m_bloomDown.use();
    GLuint src = m_hdrColor;
    glm::vec2 srcTexel(1.0f / m_width, 1.0f / m_height);
    for (size_t i = 0; i < m_bloomTex.size(); ++i) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFBO[i]);
        glViewport(0, 0, m_bloomSize[i].x, m_bloomSize[i].y);
        m_bloomDown.set("uSrcTexel", srcTexel);
        m_bloomDown.set("uKarisAverage", i == 0 ? 1 : 0);
        glBindTextureUnit(0, src);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = m_bloomTex[i];
        srcTexel = glm::vec2(1.0f / m_bloomSize[i].x, 1.0f / m_bloomSize[i].y);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    m_bloomUp.use();
    for (size_t i = m_bloomTex.size() - 1; i > 0; --i) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFBO[i - 1]);
        glViewport(0, 0, m_bloomSize[i - 1].x, m_bloomSize[i - 1].y);
        m_bloomUp.set("uRadius", glm::vec2(1.0f / m_bloomSize[i].x, 1.0f / m_bloomSize[i].y));
        glBindTextureUnit(0, m_bloomTex[i]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);
}

void Renderer::toneMap(const Scene& scene) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_ldrFBO);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(m_emptyVAO);
    m_tonemap.use();
    const ColorGrade& g = scene.environment.grade;
    m_tonemap.set("uBloomStrength", settings.bloom && !m_bloomTex.empty() ? settings.bloomStrength : 0.0f);
    m_tonemap.set("uExposureEV", settings.exposureEV);
    m_tonemap.set("uAutoExposure", settings.autoExposure ? 1 : 0);
    m_tonemap.set("uManualExposure", settings.manualExposure);
    m_tonemap.set("uOperator", static_cast<int>(settings.toneMapper));
    m_tonemap.set("uRawDebug", settings.debugView != DebugView::None ? 1 : 0);
    m_tonemap.set("uVignette", settings.vignette);
    m_tonemap.set("uWake", glm::vec3(settings.wakeLids, settings.wakeDim, settings.wakeBlur));
    m_tonemap.set("uWhiteBalance", g.whiteBalance);
    m_tonemap.set("uGrade", glm::vec4(g.contrast, g.saturation, 0.0f, 0.0f));
    glBindTextureUnit(0, m_hdrColor);
    glBindTextureUnit(1, m_bloomTex.empty() ? m_hdrColor : m_bloomTex[0]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

// ----------------------------------------------------------------------------------
void Renderer::render(Scene& scene, const Camera& camera, float dt, float time) {
    m_stats.drawCalls = 0;
    m_stats.instances = 0;
    m_stats.triangles = 0;
    m_stats.culled = 0;
    m_stats.shadowRenders = 0;
    m_stats.probeFacesThisFrame = 0;
    m_time = time;
    m_gpu.beginFrame();
    // new frame: fresh instance storage (orphaning), no wait for last frame's draws
    glNamedBufferData(m_instanceSSBO, sizeof(gpu::Instance) * m_instanceCapacity, nullptr, GL_STREAM_DRAW);
    m_instanceOffset = 0;

    const glm::vec3 eye = camera.position();
    updateSunFromEnvironment(scene);
    buildDrawList(scene, eye);
    uploadLights(scene, time);
    if ((weather.rain > 0.0f || weather.wetness > 0.0f) && !m_rainMapReady) buildRainMap(scene);
    glBindTextureUnit(24, m_rainMap);

    // sky maps of the current time-of-day cross-fade
    if (!m_skies.empty()) {
        int a = std::clamp(scene.environment.skyA, 0, skyCount() - 1), b = std::clamp(scene.environment.skyB, 0, skyCount() - 1);
        glBindTextureUnit(10, m_skies[a]->maps.irradiance);
        glBindTextureUnit(11, m_skies[a]->maps.prefiltered);
        glBindTextureUnit(12, m_skies[b]->maps.irradiance);
        glBindTextureUnit(13, m_skies[b]->maps.prefiltered);
        glBindTextureUnit(20, m_skies[a]->env.equirect);
        glBindTextureUnit(21, m_skies[b]->env.equirect);
    }

    { GpuScope s(m_gpu, "Shadows"); renderSunShadows(scene); renderSpotShadows(scene); }
    uploadLightData(scene);
    bindGrass(scene);

    {
        GpuScope s(m_gpu, "Probes");
        if (m_probesNeedFull) {
            captureAllProbes(scene, time);
            m_probesNeedFull = false;
            scene.probesDirty = false;
            m_probeCycles = 0;
        } else if (scene.probesDirty) {
            // restart the round-robin: two full cycles converge the blended result
            m_probeCycles = 2;
            scene.probesDirty = false;
        }
        updateProbesIncremental(scene, time);
        uploadProbes(scene, false);
    }

    const float aspect = static_cast<float>(m_width) / m_height;
    const glm::mat4 view = camera.view();
    const glm::mat4 proj = camera.projection(aspect);
    const glm::mat4 viewProj = proj * view;
    uploadFrame(scene, view, proj, eye, m_width, m_height, time, false);
    collect(viewProj, Filter::Opaque, false, eye, m_viewOpaque);
    collect(viewProj, Filter::Transparent, false, eye, m_viewTransparent);

    { GpuScope s(m_gpu, "Light culling"); cullLights(camera); }
    { GpuScope s(m_gpu, "Prepass + SSAO"); renderPrepassAndSSAO(scene, camera); }

    {
        GpuScope s(m_gpu, "Main pass");
        GLuint target = settings.msaa ? m_msaaFBO : m_hdrFBO;
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, m_width, m_height);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        glDisable(GL_BLEND);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        // Depth-only pre-pass into the (MSAA) main target, then shading with LEQUAL and
        // depth writes off: every visible sample runs the full PBR shader once instead of
        // once per overlapping surface. Overdraw is high in this scene (foliage, hedges,
        // furniture behind furniture), and measured main-pass time dropped accordingly.
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        m_prepass.use();
        m_a2cPass = settings.msaa;
        drawBatches(m_prepass, m_viewOpaque, scene, true);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        m_pbr.use();
        bindLightingTextures(false);
        m_a2cPass = settings.msaa;
        drawBatches(m_pbr, m_viewOpaque, scene, true);
        m_a2cPass = false;
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        renderSky();
        // copy of the opaque image: refraction source for water (and frosted glass)
        if (!m_viewTransparent.empty()) {
            glBlitNamedFramebuffer(target, m_opaqueFBO, 0, 0, m_width, m_height, 0, 0, m_width, m_height,
                                   GL_COLOR_BUFFER_BIT, GL_NEAREST);
            // Transparent surfaces: dual-source blending. Output 0 is the light the
            // surface adds (reflection, emission), output 1 the per-channel fraction of
            // the background that is transmitted (tinted glass, water absorption).
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_SRC1_COLOR);
            glDepthMask(GL_FALSE);
            m_pbr.use();
            drawBatches(m_pbr, m_viewTransparent, scene, true);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
        renderRain();
        if (settings.msaa)
            glBlitNamedFramebuffer(m_msaaFBO, m_hdrFBO, 0, 0, m_width, m_height, 0, 0, m_width, m_height,
                                   GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    {
        GpuScope s(m_gpu, "Reflection history");
        glCopyImageSubData(m_hdrColor, GL_TEXTURE_2D, 0, 0, 0, 0, m_prevColor, GL_TEXTURE_2D, 0, 0, 0, 0, m_width, m_height, 1);
        glGenerateTextureMipmap(m_prevColor);
        m_hasPrevFrame = true;
    }
    { GpuScope s(m_gpu, "Exposure"); computeExposure(scene, dt); }
    if (settings.bloom) { GpuScope s(m_gpu, "Bloom"); computeBloom(); }
    { GpuScope s(m_gpu, "Tone map"); toneMap(scene); }
    m_prevViewProj = viewProj;
}

void Renderer::beginOverlay() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_ldrFBO);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void Renderer::present() {
    blitToWindow();
    m_gpu.endFrame();
}

void Renderer::blitToWindow() {
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBlitNamedFramebuffer(m_ldrFBO, 0, 0, 0, m_width, m_height, 0, 0, m_width, m_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

float Renderer::adaptedLuminance() {
    gpu::Exposure e{};
    glGetNamedBufferSubData(m_exposureSSBO, 0, sizeof(e), &e);
    return std::exp2(e.adaptedLog2);
}

float Renderer::currentExposure() {
    if (!settings.autoExposure) return settings.manualExposure;
    gpu::Exposure e{};
    glGetNamedBufferSubData(m_exposureSSBO, 0, sizeof(e), &e);
    return e.exposure;
}

bool Renderer::saveScreenshot(const std::string& path) {
    std::vector<unsigned char> px(static_cast<size_t>(m_width) * m_height * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTextureImage(m_ldrColor, 0, GL_RGBA, GL_UNSIGNED_BYTE, static_cast<GLsizei>(px.size()), px.data());
    // OpenGL rows start at the bottom; PNG rows start at the top
    std::vector<unsigned char> flipped(px.size());
    const size_t row = static_cast<size_t>(m_width) * 4;
    for (int y = 0; y < m_height; ++y)
        std::memcpy(&flipped[y * row], &px[(m_height - 1 - y) * row], row);
    for (size_t i = 3; i < flipped.size(); i += 4) flipped[i] = 255;
    const bool jpg = path.size() > 4 && path.compare(path.size() - 4, 4, ".jpg") == 0;
    bool ok = jpg ? stbi_write_jpg(path.c_str(), m_width, m_height, 4, flipped.data(), 92) != 0
                  : stbi_write_png(path.c_str(), m_width, m_height, 4, flipped.data(), static_cast<int>(row)) != 0;
    if (!ok) LOG_ERROR("screenshot failed: %s", path.c_str());
    else if (!jpg) LOG_INFO("screenshot saved: %s", path.c_str());   // (video frames are not logged)
    return ok;
}

} // namespace sv
