#pragma once
// Directional (sun) shadow map.
//
// The scene is rendered from the sun with an ORTHOGRAPHIC projection (parallel rays)
// into a depth texture. When shading, each point is transformed into this "light
// space"; if its depth is greater than the stored depth, something closer to the sun
// blocks it -> in shadow. The box is fitted around the region of interest (room +
// terrace + garden tree) so every texel covers only a few millimetres.
#include "render/GL.h"
#include "render/Mesh.h"

#include <glm/glm.hpp>

namespace sv {

class ShadowMap {
public:
    ~ShadowMap();
    bool init(int size);
    void fit(const glm::vec3& sunDirection, const AABB& bounds);

    GLuint fbo() const { return m_fbo; }
    GLuint depthTexture() const { return m_depth; }
    GLuint compareSampler() const { return m_compareSampler; }
    GLuint rawSampler() const { return m_rawSampler; }
    int    size() const { return m_size; }
    const glm::mat4& viewProj() const { return m_viewProj; }
    float  texelWorldSize() const { return m_texelWorld; }   // metres per texel
    float  depthRange() const { return m_depthRange; }       // metres covered by depth 0..1

private:
    GLuint m_fbo = 0, m_depth = 0, m_compareSampler = 0, m_rawSampler = 0;
    int m_size = 0;
    glm::mat4 m_viewProj{1.0f};
    float m_texelWorld = 0.01f, m_depthRange = 1.0f;
};

} // namespace sv
