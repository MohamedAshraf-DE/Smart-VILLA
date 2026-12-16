#pragma once
// GPU mesh: one VAO with an interleaved VBO and a 32-bit EBO (indexed rendering).
#include "render/GL.h"

#include <glm/glm.hpp>
#include <vector>

namespace sv {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;   // xyz = tangent (direction of +u), w = handedness of the bitangent (+v)
};

// Phase 9: hierarchical wind data (after Pivot Painter 2, see world/scripts/p9/wind_data.py), in a
// second vertex stream that only vegetation meshes have.
struct WindVertex {
    glm::vec4 branch;   // xyz = pivot of the branch (object space), w = stable branch id 0..1 (< 0: trunk)
    glm::vec2 twig;     // x = metres from the twig's attachment, y = baked crown occlusion
};

struct AABB {
    glm::vec3 min{ 1e30f};
    glm::vec3 max{-1e30f};
    void expand(const glm::vec3& p) { min = glm::min(min, p); max = glm::max(max, p); }
    void expand(const AABB& b) { if (b.valid()) { expand(b.min); expand(b.max); } }
    bool valid() const { return min.x <= max.x; }
    glm::vec3 center() const { return 0.5f * (min + max); }
    glm::vec3 size() const { return max - min; }
    AABB transformed(const glm::mat4& m) const;   // AABB of the 8 transformed corners
};

class Mesh {
public:
    Mesh() = default;
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    void upload(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
                const std::vector<WindVertex>& wind = {});
    void draw() const;
    void drawInstanced(int instances) const;   // one call, N copies (transforms from the instance buffer)

    // Optional local support points shared by instances of roadside obstacles.
    std::vector<glm::vec3> collisionPoints;
    const AABB& bounds() const { return m_bounds; }
    GLsizei indexCount() const { return m_indexCount; }
    size_t  gpuBytes() const { return m_bytes; }

private:
    GLuint  m_vao = 0, m_vbo = 0, m_ebo = 0, m_windVbo = 0;
    GLsizei m_indexCount = 0;
    size_t  m_bytes = 0;
    AABB    m_bounds;
};

} // namespace sv
