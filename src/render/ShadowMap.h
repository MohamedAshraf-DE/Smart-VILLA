#pragma once
// Directional (sun) shadow maps: two main cascades and a road overlap layer.
//
// The scene is rendered from the sun with an ORTHOGRAPHIC projection (parallel rays)
// into a depth texture. When shading, each point is transformed into this "light
// space"; if its depth is greater than the stored depth, something closer to the sun
// blocks it -> in shadow.
//   cascade 0: tight box around the house and terraces (~7 mm per texel)
//   cascade 1: the whole site (garden, trees, boundary walls)
//   cascade 2: fixed north approach through the first mountain bend
// Out on the mountain the main pair follows the camera on a snapped grid.
// Renderer::renderSunShadows maintains static and moving caster layers.
#include "render/GL.h"
#include "render/Mesh.h"

#include <glm/glm.hpp>

namespace sv {

class ShadowMap {
public:
    static constexpr int kCascades = 3;
    ~ShadowMap();
    bool init(int size);
    void fit(int cascade, const glm::vec3& sunDirection, const AABB& bounds);

    GLuint fbo(int cascade) const { return m_fbo[cascade]; }
    // static casters only (cached); each frame with a moving caster the layer is copied
    // into the live map and the dynamic casters are drawn on top
    GLuint staticFbo(int cascade) const { return m_staticFbo[cascade]; }
    void restoreStatic(int cascade) const;
    GLuint depthTexture() const { return m_depth; }
    GLuint compareSampler() const { return m_compareSampler; }
    GLuint rawSampler() const { return m_rawSampler; }
    int    size() const { return m_size; }
    const glm::mat4& viewProj(int c) const { return m_viewProj[c]; }
    float  texelWorldSize(int c) const { return m_texelWorld[c]; }   // metres per texel
    float  depthRange(int c) const { return m_depthRange[c]; }       // metres covered by depth 0..1
    size_t gpuBytes() const { return static_cast<size_t>(m_size) * m_size * 4 * kCascades * 2; }

private:
    GLuint m_fbo[kCascades] = {}, m_depth = 0, m_compareSampler = 0, m_rawSampler = 0;
    GLuint m_staticFbo[kCascades] = {}, m_static = 0;
    int m_size = 0;
    glm::mat4 m_viewProj[kCascades] = {glm::mat4(1.0f), glm::mat4(1.0f), glm::mat4(1.0f)};
    float m_texelWorld[kCascades] = {0.01f, 0.01f, 0.01f}, m_depthRange[kCascades] = {1.0f, 1.0f, 1.0f};
};

// Shared helper: comparison + raw samplers for a depth texture.
GLuint makeShadowSampler(bool compare);

} // namespace sv
