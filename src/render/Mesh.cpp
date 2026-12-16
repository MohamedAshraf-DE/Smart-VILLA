#include "render/Mesh.h"

#include <cstddef>

namespace sv {

AABB AABB::transformed(const glm::mat4& m) const {
    AABB out;
    if (!valid()) return out;
    for (int i = 0; i < 8; ++i) {
        glm::vec3 c((i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z);
        out.expand(glm::vec3(m * glm::vec4(c, 1.0f)));
    }
    return out;
}

Mesh::~Mesh() {
    if (m_ebo) glDeleteBuffers(1, &m_ebo);
    if (m_windVbo) glDeleteBuffers(1, &m_windVbo);
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
}

void Mesh::upload(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
                  const std::vector<WindVertex>& wind) {
    m_bounds = AABB();
    for (const Vertex& v : vertices) m_bounds.expand(v.position);

    if (!m_vao) {
        glGenVertexArrays(1, &m_vao);
        glGenBuffers(1, &m_vbo);
        glGenBuffers(1, &m_ebo);
    }
    glBindVertexArray(m_vao);

    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_ebo);   // EBO binding is stored in the VAO
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(uint32_t), indices.data(), GL_STATIC_DRAW);

    // Attribute layout shared by every shader: 0 position, 1 normal, 2 uv, 3 tangent
    const GLsizei stride = sizeof(Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, uv));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(Vertex, tangent));
    // 4 branch pivot + id, 5 twig hinge + occlusion (meshes without it read the constant values
    // set in Renderer::init)
    if (!wind.empty() && wind.size() == vertices.size()) {
        if (!m_windVbo) glGenBuffers(1, &m_windVbo);
        glBindBuffer(GL_ARRAY_BUFFER, m_windVbo);
        glBufferData(GL_ARRAY_BUFFER, wind.size() * sizeof(WindVertex), wind.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(WindVertex), (void*)offsetof(WindVertex, branch));
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, sizeof(WindVertex), (void*)offsetof(WindVertex, twig));
    }

    glBindVertexArray(0);
    m_indexCount = static_cast<GLsizei>(indices.size());
    m_bytes = vertices.size() * sizeof(Vertex) + indices.size() * sizeof(uint32_t) + wind.size() * sizeof(WindVertex);
}

void Mesh::draw() const {
    glBindVertexArray(m_vao);
    glDrawElements(GL_TRIANGLES, m_indexCount, GL_UNSIGNED_INT, nullptr);
}

void Mesh::drawInstanced(int instances) const {
    glBindVertexArray(m_vao);
    glDrawElementsInstanced(GL_TRIANGLES, m_indexCount, GL_UNSIGNED_INT, nullptr, instances);
}

} // namespace sv
