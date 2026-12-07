#include "render/Renderer.h"

#include "core/Log.h"
#include "core/Paths.h"
#include "core/Timer.h"

#include <algorithm>
#include <cstring>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <random>
#include <stb_image_write.h>

namespace sv {

const char* debugViewName(DebugView v) {
    static const char* names[] = {"Final", "Base colour", "Normals", "Roughness", "Metallic",
                                  "Ambient occlusion", "Direct light only", "Indirect light only", "Sun shadow"};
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

Renderer::~Renderer() {
    destroyTargets();
    m_skyMaps.destroy();
    for (EnvMaps& p : m_probeMaps) p.destroy();
    if (m_skyCube) glDeleteTextures(1, &m_skyCube);
    if (m_captureFBO) glDeleteFramebuffers(1, &m_captureFBO);
    if (m_captureCube) glDeleteTextures(1, &m_captureCube);
    if (m_captureDepth) glDeleteRenderbuffers(1, &m_captureDepth);
    if (m_noiseTex) glDeleteTextures(1, &m_noiseTex);
    if (m_frameUBO) glDeleteBuffers(1, &m_frameUBO);
    if (m_lightUBO) glDeleteBuffers(1, &m_lightUBO);
    if (m_emptyVAO) glDeleteVertexArrays(1, &m_emptyVAO);
    m_env.destroy();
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
    ok &= m_luminance.load("luminance", "fullscreen.vert", "luminance.frag");
    ok &= m_adapt.load("adapt", "fullscreen.vert", "adapt.frag");
    ok &= m_tonemap.load("tonemap", "fullscreen.vert", "tonemap.frag");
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

    glCreateBuffers(1, &m_frameUBO);
    glNamedBufferData(m_frameUBO, sizeof(FrameUBO), nullptr, GL_DYNAMIC_DRAW);
    glCreateBuffers(1, &m_lightUBO);
    glNamedBufferData(m_lightUBO, sizeof(LightUBO), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_frameUBO);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, m_lightUBO);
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

    // light-probe capture target
    m_captureCube = createCubeMap(m_captureSize, 1 + static_cast<int>(std::log2(m_captureSize)), GL_RGBA16F);
    glCreateRenderbuffers(1, &m_captureDepth);
    glNamedRenderbufferStorage(m_captureDepth, GL_DEPTH_COMPONENT32F, m_captureSize, m_captureSize);
    glCreateFramebuffers(1, &m_captureFBO);
    glNamedFramebufferRenderbuffer(m_captureFBO, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_captureDepth);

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

    // exposure metering
    m_lumLevels = 1 + static_cast<int>(std::log2(256));
    m_lumTex = makeTexture2D(GL_RG16F, 256, 256, m_lumLevels);
    m_lumFBO = makeFBO(m_lumTex);
    for (int i = 0; i < 2; ++i) {
        m_adaptTex[i] = makeTexture2D(GL_R32F, 1, 1, 1, GL_NEAREST);
        m_adaptFBO[i] = makeFBO(m_adaptTex[i]);
    }
    m_resetAdaptation = true;

    m_ldrColor = makeTexture2D(GL_RGBA8, w, h);
    m_ldrFBO = makeFBO(m_ldrColor);
}

void Renderer::destroyTargets() {
    auto delTex = [](GLuint& t) { if (t) glDeleteTextures(1, &t); t = 0; };
    auto delFbo = [](GLuint& f) { if (f) glDeleteFramebuffers(1, &f); f = 0; };
    auto delRbo = [](GLuint& r) { if (r) glDeleteRenderbuffers(1, &r); r = 0; };
    delFbo(m_msaaFBO); delTex(m_msaaColor); delRbo(m_msaaDepth);
    delFbo(m_hdrFBO); delTex(m_hdrColor); delRbo(m_hdrDepth);
    delFbo(m_preFBO); delTex(m_preNormal); delTex(m_preDepth);
    delFbo(m_aoFBO); delTex(m_aoRaw); delFbo(m_aoBlurFBO); delTex(m_aoBlur);
    for (GLuint& t : m_bloomTex) delTex(t);
    for (GLuint& f : m_bloomFBO) delFbo(f);
    m_bloomTex.clear(); m_bloomFBO.clear(); m_bloomSize.clear();
    delFbo(m_lumFBO); delTex(m_lumTex);
    for (int i = 0; i < 2; ++i) { delFbo(m_adaptFBO[i]); delTex(m_adaptTex[i]); }
    delFbo(m_ldrFBO); delTex(m_ldrColor);
}

size_t Renderer::estimatedTargetBytes() const {
    size_t px = static_cast<size_t>(m_width) * m_height;
    size_t b = px * settings.msaaSamples * (8 + 4);   // MSAA colour + depth
    b += px * (8 + 4) + px * (8 + 4) + px * 2 + px * 4;  // hdr, prepass, ao x2, ldr
    b += px * 4 / 3;                                   // bloom chain (approx)
    b += static_cast<size_t>(4096) * 4096 * 4;          // shadow map
    return b;
}

void Renderer::resize(int width, int height) {
    if (width <= 0 || height <= 0 || (width == m_width && height == m_height)) return;
    m_width = width; m_height = height;
    destroyTargets();
    createTargets();
}

// ----------------------------------------------------------------------------------
// Environment
// ----------------------------------------------------------------------------------
void Renderer::updateSunFromEnvironment(Scene& scene) {
    float yaw = glm::radians(scene.environment.yawDeg);
    glm::vec3 d = m_env.sunDirection;
    // world = rotateY(yaw) * hdri
    scene.sun.direction = glm::normalize(glm::vec3(std::cos(yaw) * d.x + std::sin(yaw) * d.z, d.y,
                                                   -std::sin(yaw) * d.x + std::cos(yaw) * d.z));
    float m = std::max(m_env.sunIrradiance.r, std::max(m_env.sunIrradiance.g, m_env.sunIrradiance.b));
    scene.sun.color = m > 0 ? m_env.sunIrradiance / m : glm::vec3(1.0f);
    scene.sun.intensity = m * scene.environment.sunIntensityScale;
}

bool Renderer::loadEnvironment(Scene& scene) {
    Timer t;
    m_env.destroy();
    if (!m_env.load(scene.environment.hdriPath)) return false;
    if (scene.environment.alignSun) {
        // world = rotateY(yaw) * hdri rotates horizontal angles by -yaw (angle = atan2(z, x))
        glm::vec2 tgt = glm::normalize(scene.environment.sunTargetXZ);
        float hdriAngle = std::atan2(m_env.sunDirection.z, m_env.sunDirection.x);
        float targetAngle = std::atan2(tgt.y, tgt.x);
        scene.environment.yawDeg = glm::degrees(hdriAngle - targetAngle);
        LOG_INFO("environment yaw %.1f deg aligns the sun with the scene's main glazing", scene.environment.yawDeg);
    }
    updateSunFromEnvironment(scene);
    if (m_skyCube) glDeleteTextures(1, &m_skyCube);
    m_skyCube = m_ibl.equirectToCube(m_env.equirect, 1024, glm::radians(scene.environment.yawDeg), m_env.clampLuminance);
    m_ibl.convolve(m_skyCube, 1024, m_skyMaps, 32, 512, 6);
    {
        size_t bad = IBL::countNonFinite(m_skyCube, 0) + IBL::countNonFinite(m_skyMaps.irradiance, 0);
        for (int m = 0; m < m_skyMaps.prefilterMips; ++m) bad += IBL::countNonFinite(m_skyMaps.prefiltered, m);
        if (bad) LOG_ERROR("sky IBL maps contain %zu non-finite values", bad);
        else LOG_INFO("sky IBL maps validated: all texels finite");
    }
    glFinish();
    LOG_INFO("sky IBL (cube 1024, irradiance 32, prefiltered 512 x 6 mips) ready in %.2f s (total environment %.2f s)",
             t.elapsed() - m_env.loadSeconds, t.elapsed());
    scene.probesDirty = true;
    return true;
}

// ----------------------------------------------------------------------------------
// Draw list
// ----------------------------------------------------------------------------------
void Renderer::buildDrawList(Scene& scene, const glm::vec3& eye) {
    m_items.clear();
    scene.root.updateWorld(glm::mat4(1.0f));
    std::vector<const SceneNode*> stack{&scene.root};
    while (!stack.empty()) {
        const SceneNode* n = stack.back();
        stack.pop_back();
        if (!n->visible) continue;
        for (const MeshDraw& d : n->draws()) {
            DrawItem it;
            it.mesh = d.mesh.get();
            it.material = d.material.get();
            it.model = n->world();
            it.normalMatrix = glm::inverseTranspose(glm::mat3(it.model));
            it.bounds = d.mesh->bounds().transformed(it.model);
            it.distance = glm::length(it.bounds.center() - eye);
            m_items.push_back(it);
        }
        for (auto& c : n->children()) stack.push_back(c.get());
    }
}

void Renderer::uploadLights(const Scene& scene, float time) {
    LightUBO L{};
    const bool sunOn = scene.sun.enabled && scene.sun.direction.y > 0.0f;
    L.sunDir = glm::vec4(scene.sun.direction, sunOn ? 1.0f : 0.0f);
    L.sunColor = glm::vec4(scene.sun.color * scene.sun.intensity, 0.0f);
    L.sunViewProj = m_shadow.viewProj();
    L.shadowParams = glm::vec4(m_shadow.texelWorldSize(), m_shadow.depthRange(), std::tan(scene.sun.angularRadius), 1.5f);
    int n = 0;
    for (const LocalLight& l : scene.lights) {
        float level = (l.group >= 0 && l.group < static_cast<int>(scene.groups.size())) ? scene.groups[l.group].level : 1.0f;
        if (level <= 0.001f || n >= 32) continue;
        float flick = 1.0f;
        if (l.flicker > 0.0f) {
            float s = std::sin(time * 7.3f) * 0.5f + std::sin(time * 13.1f + 1.3f) * 0.3f + std::sin(time * 23.7f + 2.1f) * 0.2f;
            flick = 1.0f + l.flicker * s;
        }
        L.pos[n] = glm::vec4(l.position, l.range);
        L.color[n] = glm::vec4(l.color * l.intensity * level * flick, 0.0f);
        L.spot[n] = glm::vec4(glm::normalize(l.direction), l.cosOuter);
        L.spot2[n] = glm::vec4(l.cosInner, 0, 0, 0);
        ++n;
    }
    L.lightCount = glm::ivec4(n, 0, 0, 0);
    glNamedBufferSubData(m_lightUBO, 0, sizeof(LightUBO), &L);
}

void Renderer::uploadFrame(const Scene& scene, const glm::mat4& view, const glm::mat4& proj, const glm::vec3& eye,
                           int w, int h, float time, bool capture, int probeBounce) {
    FrameUBO f{};
    f.view = view;
    f.proj = proj;
    f.viewProj = proj * view;
    f.invView = glm::inverse(view);
    f.invProj = glm::inverse(proj);
    f.camPos = glm::vec4(eye, time);
    f.screen = glm::vec4(w, h, 1.0f / w, 1.0f / h);
    f.features = glm::vec4(settings.shadows, settings.ssao, settings.normalMaps, settings.ibl);
    int dbg = capture ? 0 : static_cast<int>(settings.debugView);
    float fog = settings.fog ? scene.environment.fogDensity : 0.0f;
    f.features2 = glm::vec4(static_cast<float>(dbg), settings.specular ? 1.0f : 0.0f, fog, capture ? 1.0f : 0.0f);
    float yaw = glm::radians(scene.environment.yawDeg);
    f.skyRot = glm::vec4(std::cos(yaw), std::sin(yaw), scene.environment.skyIntensity, static_cast<float>(m_skyMaps.prefilterMips - 1));
    f.skyTint = glm::vec4(scene.environment.skyTint, settings.flatAmbient * scene.environment.skyIntensity);
    for (int i = 0; i < 2; ++i) {
        bool exists = i < static_cast<int>(scene.probes.size());
        // bounce 0 of a capture: interior probes contribute nothing (only direct light + sky)
        bool use = exists && settings.probes && m_probeValid[i] && !(capture && probeBounce == 0);
        if (exists) {
            const ProbeVolume& p = scene.probes[i];
            f.probeMin[i] = glm::vec4(p.box.min, use ? 1.0f : 0.0f);
            f.probeMax[i] = glm::vec4(p.box.max, 1.0f);
            f.probeCenter[i] = glm::vec4(p.capturePosition, static_cast<float>(m_probeMaps[i].prefilterMips - 1));
        } else {
            f.probeMin[i] = glm::vec4(0, 0, 0, 0);
            f.probeMax[i] = glm::vec4(0, 0, 0, 0);
            f.probeCenter[i] = glm::vec4(0, 0, 0, 1);
        }
        // during bounce 0, surfaces inside probe volumes get NO ambient (they are indoors)
        if (exists && capture && probeBounce == 0) f.probeMin[i].w = 1.0f, f.probeMax[i].w = 0.0f;
    }
    glm::vec3 fogCol = m_env.averageSkyRadiance * scene.environment.skyIntensity * scene.environment.skyTint;
    f.fogColor = glm::vec4(fogCol, 30.0f);
    f.extra = glm::vec4(scene.environment.skyIntensity, 1.0f, 0, 0);
    glNamedBufferSubData(m_frameUBO, 0, sizeof(FrameUBO), &f);
}

void Renderer::bindLightingTextures() {
    glBindTextureUnit(6, m_shadow.depthTexture());
    glBindSampler(6, m_shadow.compareSampler());
    glBindTextureUnit(7, m_shadow.depthTexture());
    glBindSampler(7, m_shadow.rawSampler());
    glBindTextureUnit(8, settings.ssao ? m_aoBlur : m_textures.white()->id);
    glBindTextureUnit(9, m_ibl.brdfLUT());
    glBindTextureUnit(10, m_skyMaps.irradiance);
    glBindTextureUnit(11, m_skyMaps.prefiltered);
    for (int i = 0; i < 2; ++i) {
        GLuint irr = m_probeMaps[i].irradiance ? m_probeMaps[i].irradiance : m_skyMaps.irradiance;
        GLuint pre = m_probeMaps[i].prefiltered ? m_probeMaps[i].prefiltered : m_skyMaps.prefiltered;
        glBindTextureUnit(12 + 2 * i, irr);
        glBindTextureUnit(13 + 2 * i, pre);
    }
}

void Renderer::bindMaterial(Shader& s, const Material& m, const Scene& scene) {
    float level = (m.lightGroup >= 0 && m.lightGroup < static_cast<int>(scene.groups.size())) ? scene.groups[m.lightGroup].level : 1.0f;
    s.set("uBaseColor", m.baseColor);
    s.set("uEmissive", m.emissive * m.emissiveIntensity * level);
    s.set("uPBR", glm::vec4(m.metallic, m.roughness, m.normalMap ? m.normalScale : 0.0f, m.occlusionMap ? m.occlusionStrength : 0.0f));
    s.set("uUV", glm::vec4(m.uvScale, m.uvOffset));
    s.set("uUV2", glm::vec4(m.uvRotation, m.macroVariation, m.normalUVScale));
    s.set("uChannels", glm::ivec4(m.roughnessChannel, m.metallicChannel, m.occlusionChannel, static_cast<int>(m.shading)));
    s.set("uModes", glm::ivec4(static_cast<int>(m.alphaMode), m.doubleSided ? 1 : 0, 0, 0));
    s.set("uAlphaCutoff", m.alphaCutoff);
    s.set("uTransmission", m.transmission);
    TexturePtr white = m_textures.white();
    auto id = [&](const TexturePtr& t, const TexturePtr& fallback) { return t && t->id ? t->id : fallback->id; };
    glBindTextureUnit(0, id(m.albedoMap, white));
    glBindTextureUnit(1, id(m.normalMap, m_textures.flatNormal()));
    glBindTextureUnit(2, id(m.roughnessMap, white));
    glBindTextureUnit(3, id(m.metallicMap, white));
    glBindTextureUnit(4, id(m.occlusionMap, white));
    glBindTextureUnit(5, id(m.emissiveMap, white));
    if (m.doubleSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
}

void Renderer::drawItems(Shader& s, const Scene& scene, const glm::mat4& viewProj, bool transparent, bool skipGlass) {
    Frustum fr(viewProj);
    std::vector<const DrawItem*> list;
    for (const DrawItem& it : m_items) {
        bool isTransparent = it.material->alphaMode == AlphaMode::Glass || it.material->alphaMode == AlphaMode::Additive ||
                             it.material->shading == ShadingModel::Flame;
        if (isTransparent != transparent) continue;
        if (skipGlass && it.material->alphaMode == AlphaMode::Glass) continue;
        if (!fr.visible(it.bounds)) { ++m_stats.culled; continue; }
        list.push_back(&it);
    }
    if (transparent)   // back to front so blending composes correctly
        std::sort(list.begin(), list.end(), [](const DrawItem* a, const DrawItem* b) { return a->distance > b->distance; });
    else               // group by material to minimise state changes
        std::sort(list.begin(), list.end(), [](const DrawItem* a, const DrawItem* b) { return a->material < b->material; });

    const Material* last = nullptr;
    for (const DrawItem* it : list) {
        if (it->material != last) { bindMaterial(s, *it->material, scene); last = it->material; }
        s.set("uModel", it->model);
        s.set("uNormalMatrix", it->normalMatrix);
        it->mesh->draw();
        ++m_stats.drawCalls;
        m_stats.triangles += it->mesh->indexCount() / 3;
    }
}

// ----------------------------------------------------------------------------------
// Passes
// ----------------------------------------------------------------------------------
void Renderer::renderShadow(const Scene& scene) {
    if (!settings.shadows || !scene.sun.enabled || scene.sun.direction.y <= 0.0f) return;
    m_shadow.fit(scene.sun.direction, scene.shadowBounds);
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadow.fbo());
    glViewport(0, 0, m_shadow.size(), m_shadow.size());
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glClear(GL_DEPTH_BUFFER_BIT);
    // slope-scaled depth bias pushes depth away proportional to the surface slope (fights acne)
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.0f);
    m_shadowShader.use();
    m_shadowShader.set("uLightViewProj", m_shadow.viewProj());
    Frustum fr(m_shadow.viewProj());
    for (const DrawItem& it : m_items) {
        const Material& m = *it.material;
        if (!m.castShadow || m.alphaMode == AlphaMode::Glass || m.alphaMode == AlphaMode::Additive || m.shading == ShadingModel::Flame) continue;
        if (!fr.visible(it.bounds)) continue;
        bindMaterial(m_shadowShader, m, scene);
        glDisable(GL_CULL_FACE);   // closed and open (plane) meshes both cast
        m_shadowShader.set("uModel", it.model);
        it.mesh->draw();
        ++m_stats.drawCalls;
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
}

void Renderer::renderSky() {
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    m_sky.use();
    glBindTextureUnit(0, m_env.equirect);
    glBindVertexArray(m_emptyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

void Renderer::renderPrepassAndSSAO(const Scene& scene, const glm::mat4& viewProj, const Camera& camera) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_preFBO);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glClearColor(0, 0, 1, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    m_prepass.use();
    drawItems(m_prepass, scene, viewProj, false, false);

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

void Renderer::captureProbes(Scene& scene, float time) {
    if (scene.probes.empty()) return;
    Timer t;
    glBindFramebuffer(GL_FRAMEBUFFER, m_captureFBO);
    glViewport(0, 0, m_captureSize, m_captureSize);
    const glm::mat4 proj = IBL::faceProjection(0.05f, 300.0f);
    const int count = std::min<int>(2, static_cast<int>(scene.probes.size()));
    // Bounce 0: direct sun + lights + sky seen through the windows (interiors get no ambient).
    // Bounce 1: re-capture using bounce-0 probes as ambient -> light bounced off floor/walls.
    for (int bounce = 0; bounce < 2; ++bounce) {
        for (int i = 0; i < count; ++i) {
            const glm::vec3 eye = scene.probes[i].capturePosition;
            for (int face = 0; face < 6; ++face) {
                glNamedFramebufferTextureLayer(m_captureFBO, GL_COLOR_ATTACHMENT0, m_captureCube, 0, face);
                glm::mat4 view = IBL::faceView(face, eye);
                uploadFrame(scene, view, proj, eye, m_captureSize, m_captureSize, time, true, bounce);
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                m_pbr.use();
                bindLightingTextures();
                glBindTextureUnit(8, m_textures.white()->id);
                drawItems(m_pbr, scene, proj * view, false, true);
                renderSky();
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
                m_pbr.use();
                drawItems(m_pbr, scene, proj * view, true, true);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
            }
            glGenerateTextureMipmap(m_captureCube);
            m_ibl.convolve(m_captureCube, m_captureSize, m_probeMaps[i], 32, 128, 6);
            m_probeValid[i] = true;
            glBindFramebuffer(GL_FRAMEBUFFER, m_captureFBO);
            glViewport(0, 0, m_captureSize, m_captureSize);
        }
    }
    glFinish();
    m_stats.probeCaptureMs = t.elapsed() * 1000.0;
    m_stats.probeCaptures++;
    LOG_INFO("light probes captured (%d probes x 2 bounces) in %.1f ms", count, m_stats.probeCaptureMs);
}

void Renderer::computeExposure(float dt) {
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(m_emptyVAO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_lumFBO);
    glViewport(0, 0, 256, 256);
    m_luminance.use();
    glBindTextureUnit(0, m_hdrColor);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glGenerateTextureMipmap(m_lumTex);

    int next = 1 - m_adaptIndex;
    glBindFramebuffer(GL_FRAMEBUFFER, m_adaptFBO[next]);
    glViewport(0, 0, 1, 1);
    m_adapt.use();
    m_adapt.set("uMaxLevel", static_cast<float>(m_lumLevels - 1));
    m_adapt.set("uDeltaTime", dt);
    m_adapt.set("uSpeedUp", 2.5f);
    m_adapt.set("uSpeedDown", 1.2f);
    m_adapt.set("uReset", m_resetAdaptation ? 1 : 0);
    glBindTextureUnit(0, m_lumTex);
    glBindTextureUnit(1, m_adaptTex[m_adaptIndex]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    m_adaptIndex = next;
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

void Renderer::toneMap() {
    glBindFramebuffer(GL_FRAMEBUFFER, m_ldrFBO);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(m_emptyVAO);
    m_tonemap.use();
    m_tonemap.set("uBloomStrength", settings.bloom && !m_bloomTex.empty() ? settings.bloomStrength : 0.0f);
    m_tonemap.set("uExposureEV", settings.exposureEV);
    m_tonemap.set("uAutoExposure", settings.autoExposure ? 1 : 0);
    m_tonemap.set("uManualExposure", settings.manualExposure);
    m_tonemap.set("uLumRange", glm::vec2(settings.adaptMin, settings.adaptMax));
    m_tonemap.set("uOperator", static_cast<int>(settings.toneMapper));
    m_tonemap.set("uRawDebug", settings.debugView != DebugView::None ? 1 : 0);
    m_tonemap.set("uVignette", settings.vignette);
    glBindTextureUnit(0, m_hdrColor);
    glBindTextureUnit(1, m_bloomTex.empty() ? m_hdrColor : m_bloomTex[0]);
    glBindTextureUnit(2, m_adaptTex[m_adaptIndex]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void Renderer::render(Scene& scene, const Camera& camera, float dt, float time) {
    m_stats.drawCalls = 0;
    m_stats.triangles = 0;
    m_stats.culled = 0;
    m_gpu.beginFrame();

    const glm::vec3 eye = camera.position();
    buildDrawList(scene, eye);
    uploadLights(scene, time);

    { GpuScope s(m_gpu, "Shadow map"); renderShadow(scene); }
    uploadLights(scene, time);   // shadow matrix is refitted inside renderShadow

    if (scene.probesDirty) {
        GpuScope s(m_gpu, "Probe capture");
        captureProbes(scene, time);
        scene.probesDirty = false;
    }

    const float aspect = static_cast<float>(m_width) / m_height;
    const glm::mat4 view = camera.view();
    const glm::mat4 proj = camera.projection(aspect);
    const glm::mat4 viewProj = proj * view;
    uploadFrame(scene, view, proj, eye, m_width, m_height, time, false, 1);

    if (settings.ssao) {
        GpuScope s(m_gpu, "Prepass + SSAO");
        renderPrepassAndSSAO(scene, viewProj, camera);
    }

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
        m_pbr.use();
        bindLightingTextures();
        drawItems(m_pbr, scene, viewProj, false, false);
        renderSky();
        // transparent: glass (premultiplied reflection, attenuated background) + flames (additive)
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        m_pbr.use();
        drawItems(m_pbr, scene, viewProj, true, false);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        if (settings.msaa)
            glBlitNamedFramebuffer(m_msaaFBO, m_hdrFBO, 0, 0, m_width, m_height, 0, 0, m_width, m_height,
                                   GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    { GpuScope s(m_gpu, "Exposure"); computeExposure(dt); }
    if (settings.bloom) { GpuScope s(m_gpu, "Bloom"); computeBloom(); }
    { GpuScope s(m_gpu, "Tone map"); toneMap(); }
    m_lastViewProj = viewProj;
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
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBlitNamedFramebuffer(m_ldrFBO, 0, 0, 0, m_width, m_height, 0, 0, m_width, m_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    m_gpu.endFrame();
}

float Renderer::adaptedLuminance() {
    float v = 0.0f;
    glGetTextureImage(m_adaptTex[m_adaptIndex], 0, GL_RED, GL_FLOAT, sizeof(float), &v);
    return v;
}

float Renderer::currentExposure() {
    if (!settings.autoExposure) return settings.manualExposure;
    float avg = std::clamp(adaptedLuminance(), settings.adaptMin, settings.adaptMax);
    return 0.18f / avg;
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
    bool ok = stbi_write_png(path.c_str(), m_width, m_height, 4, flipped.data(), static_cast<int>(row)) != 0;
    if (ok) LOG_INFO("screenshot saved: %s", path.c_str());
    else LOG_ERROR("screenshot failed: %s", path.c_str());
    return ok;
}

} // namespace sv
