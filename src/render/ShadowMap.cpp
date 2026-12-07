#include "render/ShadowMap.h"

#include "core/Log.h"

#include <glm/gtc/matrix_transform.hpp>

namespace sv {

ShadowMap::~ShadowMap() {
    if (m_fbo) glDeleteFramebuffers(1, &m_fbo);
    if (m_depth) glDeleteTextures(1, &m_depth);
    if (m_compareSampler) glDeleteSamplers(1, &m_compareSampler);
    if (m_rawSampler) glDeleteSamplers(1, &m_rawSampler);
}

bool ShadowMap::init(int size) {
    m_size = size;
    glCreateTextures(GL_TEXTURE_2D, 1, &m_depth);
    glTextureStorage2D(m_depth, 1, GL_DEPTH_COMPONENT32F, size, size);
    glCreateFramebuffers(1, &m_fbo);
    glNamedFramebufferTexture(m_fbo, GL_DEPTH_ATTACHMENT, m_depth, 0);
    glNamedFramebufferDrawBuffer(m_fbo, GL_NONE);
    glNamedFramebufferReadBuffer(m_fbo, GL_NONE);
    if (glCheckNamedFramebufferStatus(m_fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        LOG_ERROR("shadow framebuffer incomplete");
        return false;
    }
    // Two sampler objects over the same depth texture:
    //  compare: returns the fraction of the 2x2 bilinear footprint that is lit (hardware PCF)
    //  raw    : returns depth values, needed for the PCSS blocker search
    const float border[4] = {1, 1, 1, 1};
    glCreateSamplers(1, &m_compareSampler);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    glSamplerParameterfv(m_compareSampler, GL_TEXTURE_BORDER_COLOR, border);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glSamplerParameteri(m_compareSampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glCreateSamplers(1, &m_rawSampler);
    glSamplerParameteri(m_rawSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(m_rawSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(m_rawSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glSamplerParameteri(m_rawSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    glSamplerParameterfv(m_rawSampler, GL_TEXTURE_BORDER_COLOR, border);
    return true;
}

void ShadowMap::fit(const glm::vec3& sunDir, const AABB& bounds) {
    glm::vec3 c = bounds.center();
    float radius = glm::length(bounds.size()) * 0.5f;
    glm::vec3 up = std::abs(sunDir.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    glm::mat4 view = glm::lookAt(c + sunDir * radius * 2.0f, c, up);

    // Tight orthographic box: project the 8 corners of the bounds into light space.
    AABB ls = bounds.transformed(view);
    float nearZ = -ls.max.z - 0.5f, farZ = -ls.min.z + 0.5f;
    // Snap the box to whole texels so the shadow does not shimmer if bounds move slightly.
    float w = ls.max.x - ls.min.x, h = ls.max.y - ls.min.y;
    float extent = std::max(w, h);
    m_texelWorld = extent / m_size;
    glm::vec2 mn(std::floor(ls.min.x / m_texelWorld) * m_texelWorld, std::floor(ls.min.y / m_texelWorld) * m_texelWorld);
    glm::mat4 proj = glm::ortho(mn.x, mn.x + extent, mn.y, mn.y + extent, nearZ, farZ);
    m_viewProj = proj * view;
    m_depthRange = farZ - nearZ;
}

} // namespace sv
