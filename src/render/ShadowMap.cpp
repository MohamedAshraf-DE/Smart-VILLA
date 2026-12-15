#include "render/ShadowMap.h"

#include "core/Log.h"

#include <glm/gtc/matrix_transform.hpp>

namespace sv {

GLuint makeShadowSampler(bool compare) {
    // compare: returns the fraction of the 2x2 bilinear footprint that is lit (hardware PCF)
    // raw    : returns depth values, needed for the PCSS blocker search
    const float border[4] = {1, 1, 1, 1};
    GLuint s;
    glCreateSamplers(1, &s);
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, compare ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, compare ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, border);
    if (compare) {
        glSamplerParameteri(s, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glSamplerParameteri(s, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    }
    return s;
}

ShadowMap::~ShadowMap() {
    for (GLuint& f : m_fbo) if (f) glDeleteFramebuffers(1, &f);
    for (GLuint& f : m_staticFbo) if (f) glDeleteFramebuffers(1, &f);
    if (m_depth) glDeleteTextures(1, &m_depth);
    if (m_static) glDeleteTextures(1, &m_static);
    if (m_compareSampler) glDeleteSamplers(1, &m_compareSampler);
    if (m_rawSampler) glDeleteSamplers(1, &m_rawSampler);
}

bool ShadowMap::init(int size) {
    m_size = size;
    glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &m_depth);
    glTextureStorage3D(m_depth, 1, GL_DEPTH_COMPONENT32F, size, size, kCascades);
    glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &m_static);
    glTextureStorage3D(m_static, 1, GL_DEPTH_COMPONENT32F, size, size, kCascades);
    for (int c = 0; c < kCascades; ++c) {
        for (auto [fbo, tex] : {std::pair{&m_fbo[c], m_depth}, std::pair{&m_staticFbo[c], m_static}}) {
            glCreateFramebuffers(1, fbo);
            glNamedFramebufferTextureLayer(*fbo, GL_DEPTH_ATTACHMENT, tex, 0, c);
            glNamedFramebufferDrawBuffer(*fbo, GL_NONE);
            glNamedFramebufferReadBuffer(*fbo, GL_NONE);
            if (glCheckNamedFramebufferStatus(*fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                LOG_ERROR("shadow framebuffer incomplete");
                return false;
            }
        }
    }
    m_compareSampler = makeShadowSampler(true);
    m_rawSampler = makeShadowSampler(false);
    return true;
}

void ShadowMap::restoreStatic(int cascade) const {
    glCopyImageSubData(m_static, GL_TEXTURE_2D_ARRAY, 0, 0, 0, cascade, m_depth, GL_TEXTURE_2D_ARRAY, 0, 0, 0, cascade, m_size, m_size, 1);
}

void ShadowMap::fit(int cascade, const glm::vec3& sunDir, const AABB& bounds) {
    // Light space has a FIXED origin (the world origin, looking down the sun direction): the
    // texel snap below then holds the shadow raster still in the world. With the origin at the
    // box centre, a box that follows the camera (the mountain road) re-rasterised every caster
    // on a shifted grid at each step, and all foliage shadows jumped at once.
    glm::vec3 up = std::abs(sunDir.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    glm::mat4 view = glm::lookAt(sunDir, glm::vec3(0.0f), up);

    // Tight orthographic box: project the 8 corners of the bounds into light space.
    AABB ls = bounds.transformed(view);
    float nearZ = -ls.max.z - 0.5f, farZ = -ls.min.z + 0.5f;
    // Snap the box to whole texels so the shadow does not shimmer if bounds move slightly.
    float w = ls.max.x - ls.min.x, h = ls.max.y - ls.min.y;
    float extent = std::max(w, h);
    float texel = extent / m_size;
    glm::vec2 mn(std::floor(ls.min.x / texel) * texel, std::floor(ls.min.y / texel) * texel);
    glm::mat4 proj = glm::ortho(mn.x, mn.x + extent, mn.y, mn.y + extent, nearZ, farZ);
    m_viewProj[cascade] = proj * view;
    m_texelWorld[cascade] = texel;
    m_depthRange[cascade] = farZ - nearZ;
}

} // namespace sv
