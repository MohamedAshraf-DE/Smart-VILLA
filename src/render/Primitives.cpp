#include "render/Primitives.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_inverse.hpp>

namespace sv {

// Tangent of a triangle from its UV gradients:
//   E1 = dUV1.x*T + dUV1.y*B,  E2 = dUV2.x*T + dUV2.y*B   ->  solve the 2x2 system for T and B.
static glm::vec4 triangleTangent(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2,
                                 const glm::vec2& t0, const glm::vec2& t1, const glm::vec2& t2,
                                 const glm::vec3& n) {
    glm::vec3 e1 = p1 - p0, e2 = p2 - p0;
    glm::vec2 d1 = t1 - t0, d2 = t2 - t0;
    float det = d1.x * d2.y - d2.x * d1.y;
    if (std::abs(det) < 1e-12f) {
        glm::vec3 t = std::abs(n.y) < 0.99f ? glm::cross(glm::vec3(0, 1, 0), n) : glm::vec3(1, 0, 0);
        return glm::vec4(glm::normalize(t), 1.0f);
    }
    float r = 1.0f / det;
    glm::vec3 T = (e1 * d2.y - e2 * d1.y) * r;
    glm::vec3 B = (e2 * d1.x - e1 * d2.x) * r;
    T = glm::normalize(T - n * glm::dot(n, T));            // Gram-Schmidt against the normal
    float w = glm::dot(glm::cross(n, T), B) < 0.0f ? -1.0f : 1.0f;
    return glm::vec4(T, w);
}

void MeshBuilder::addQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                          const glm::vec2& t0, const glm::vec2& t1, const glm::vec2& t2, const glm::vec2& t3) {
    glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p3 - p0));
    glm::vec4 tan = triangleTangent(p0, p1, p2, t0, t1, t2, n);
    uint32_t base = static_cast<uint32_t>(m_vertices.size());
    m_vertices.push_back({p0, n, t0, tan});
    m_vertices.push_back({p1, n, t1, tan});
    m_vertices.push_back({p2, n, t2, tan});
    m_vertices.push_back({p3, n, t3, tan});
    m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void MeshBuilder::addBox(const glm::vec3& a, const glm::vec3& b, unsigned faces) {
    using glm::vec2; using glm::vec3;
    if (faces & PosX) addQuad(vec3(b.x, a.y, b.z), vec3(b.x, a.y, a.z), vec3(b.x, b.y, a.z), vec3(b.x, b.y, b.z),
                              vec2(-b.z, a.y), vec2(-a.z, a.y), vec2(-a.z, b.y), vec2(-b.z, b.y));
    if (faces & NegX) addQuad(vec3(a.x, a.y, a.z), vec3(a.x, a.y, b.z), vec3(a.x, b.y, b.z), vec3(a.x, b.y, a.z),
                              vec2(a.z, a.y), vec2(b.z, a.y), vec2(b.z, b.y), vec2(a.z, b.y));
    if (faces & PosZ) addQuad(vec3(a.x, a.y, b.z), vec3(b.x, a.y, b.z), vec3(b.x, b.y, b.z), vec3(a.x, b.y, b.z),
                              vec2(a.x, a.y), vec2(b.x, a.y), vec2(b.x, b.y), vec2(a.x, b.y));
    if (faces & NegZ) addQuad(vec3(b.x, a.y, a.z), vec3(a.x, a.y, a.z), vec3(a.x, b.y, a.z), vec3(b.x, b.y, a.z),
                              vec2(-b.x, a.y), vec2(-a.x, a.y), vec2(-a.x, b.y), vec2(-b.x, b.y));
    if (faces & PosY) addQuad(vec3(a.x, b.y, b.z), vec3(b.x, b.y, b.z), vec3(b.x, b.y, a.z), vec3(a.x, b.y, a.z),
                              vec2(a.x, -b.z), vec2(b.x, -b.z), vec2(b.x, -a.z), vec2(a.x, -a.z));
    if (faces & NegY) addQuad(vec3(a.x, a.y, a.z), vec3(b.x, a.y, a.z), vec3(b.x, a.y, b.z), vec3(a.x, a.y, b.z),
                              vec2(a.x, a.z), vec2(b.x, a.z), vec2(b.x, b.z), vec2(a.x, b.z));
}

void MeshBuilder::offsetUVsSince(size_t firstVertex, const glm::vec2& offset, bool rotate90) {
    for (size_t i = firstVertex; i < m_vertices.size(); ++i) {
        Vertex& v = m_vertices[i];
        if (rotate90) {   // uv' = (v, -u); the tangent frame rotates with it
            v.uv = glm::vec2(v.uv.y, -v.uv.x);
            glm::vec3 t = glm::vec3(v.tangent);
            glm::vec3 b = glm::cross(v.normal, t) * v.tangent.w;
            v.tangent = glm::vec4(-b, v.tangent.w);
        }
        v.uv += offset;
    }
}

void MeshBuilder::addBoxTransformed(const glm::mat4& m, const glm::vec3& mn, const glm::vec3& mx, unsigned faces) {
    MeshBuilder tmp;
    tmp.addBox(mn, mx, faces);
    tmp.transformAll(m);
    append(tmp);
}

void MeshBuilder::addCylinder(const glm::vec3& base, float radius, float height, int segments, bool caps) {
    const float twoPi = glm::two_pi<float>();
    uint32_t start = static_cast<uint32_t>(m_vertices.size());
    for (int i = 0; i <= segments; ++i) {
        float a = twoPi * i / segments;
        glm::vec3 n(std::cos(a), 0.0f, -std::sin(a));        // counter-clockwise seen from above
        glm::vec3 t(-std::sin(a), 0.0f, -std::cos(a));       // d(position)/d(angle)
        float u = radius * a;
        m_vertices.push_back({base + n * radius, n, {u, 0.0f}, {t, 1.0f}});
        m_vertices.push_back({base + n * radius + glm::vec3(0, height, 0), n, {u, height}, {t, 1.0f}});
    }
    for (int i = 0; i < segments; ++i) {
        uint32_t a = start + 2 * i;
        m_indices.insert(m_indices.end(), {a, a + 2, a + 3, a, a + 3, a + 1});
    }
    if (!caps) return;
    for (int cap = 0; cap < 2; ++cap) {
        float y = cap ? height : 0.0f;
        glm::vec3 n(0.0f, cap ? 1.0f : -1.0f, 0.0f);
        uint32_t c = static_cast<uint32_t>(m_vertices.size());
        m_vertices.push_back({base + glm::vec3(0, y, 0), n, {base.x, cap ? -base.z : base.z}, {1, 0, 0, 1}});
        for (int i = 0; i <= segments; ++i) {
            float a = twoPi * i / segments;
            glm::vec3 p = base + glm::vec3(std::cos(a) * radius, y, -std::sin(a) * radius);
            m_vertices.push_back({p, n, {p.x, cap ? -p.z : p.z}, {1, 0, 0, 1}});
        }
        for (int i = 0; i < segments; ++i) {
            if (cap) m_indices.insert(m_indices.end(), {c, c + 1 + i, c + 2 + i});
            else     m_indices.insert(m_indices.end(), {c, c + 2 + i, c + 1 + i});
        }
    }
}

void MeshBuilder::addSphere(const glm::vec3& center, float radius, int slices, int stacks) {
    uint32_t start = static_cast<uint32_t>(m_vertices.size());
    for (int j = 0; j <= stacks; ++j) {
        float v = static_cast<float>(j) / stacks;
        float phi = glm::pi<float>() * v - glm::half_pi<float>();
        for (int i = 0; i <= slices; ++i) {
            float u = static_cast<float>(i) / slices;
            float th = glm::two_pi<float>() * u;
            glm::vec3 n(std::cos(phi) * std::cos(th), std::sin(phi), -std::cos(phi) * std::sin(th));
            glm::vec3 t(-std::sin(th), 0.0f, -std::cos(th));
            m_vertices.push_back({center + n * radius, n, {u, v}, {t, 1.0f}});
        }
    }
    for (int j = 0; j < stacks; ++j)
        for (int i = 0; i < slices; ++i) {
            uint32_t a = start + j * (slices + 1) + i, b = a + slices + 1;
            m_indices.insert(m_indices.end(), {a, a + 1, b + 1, a, b + 1, b});
        }
}

void MeshBuilder::addDiscDown(const glm::vec3& center, float radius, int segments) {
    uint32_t c = static_cast<uint32_t>(m_vertices.size());
    glm::vec3 n(0, -1, 0);
    m_vertices.push_back({center, n, {0.5f, 0.5f}, {1, 0, 0, 1}});
    for (int i = 0; i <= segments; ++i) {
        float a = glm::two_pi<float>() * i / segments;
        glm::vec3 p = center + glm::vec3(std::cos(a) * radius, 0, -std::sin(a) * radius);
        m_vertices.push_back({p, n, {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)}, {1, 0, 0, 1}});
    }
    for (int i = 0; i < segments; ++i) m_indices.insert(m_indices.end(), {c, c + 2 + i, c + 1 + i});
}

void MeshBuilder::addPleatedCurtain(float x0, float width, float yBottom, float yTop, float z,
                                    float foldDepth, float foldWidth, int segmentsPerFold) {
    // Fold profile z(x) = z + 0.5*depth*sin(2*pi*(x-x0)/foldWidth); generated twice (both sides).
    int folds = std::max(1, static_cast<int>(width / foldWidth + 0.5f));
    int n = folds * segmentsPerFold;
    const float k = glm::two_pi<float>() / foldWidth;
    for (int side = 0; side < 2; ++side) {
        float s = side == 0 ? 1.0f : -1.0f;           // side 0 faces +Z, side 1 faces -Z
        float off = side == 0 ? 0.002f : -0.002f;
        uint32_t start = static_cast<uint32_t>(m_vertices.size());
        for (int i = 0; i <= n; ++i) {
            float x = x0 + width * i / n;
            float zz = z + off + 0.5f * foldDepth * std::sin(k * (x - x0));
            float dzdx = 0.5f * foldDepth * k * std::cos(k * (x - x0));
            glm::vec3 nrm = glm::normalize(glm::vec3(-dzdx, 0.0f, 1.0f)) * s;
            glm::vec3 tan = glm::normalize(glm::vec3(1.0f, 0.0f, dzdx)) * s;
            float u = (x - x0) * s;                    // metres along the track
            m_vertices.push_back({{x, yBottom, zz}, nrm, {u, yBottom}, {tan, 1.0f}});
            m_vertices.push_back({{x, yTop, zz}, nrm, {u, yTop}, {tan, 1.0f}});
        }
        for (int i = 0; i < n; ++i) {
            uint32_t a = start + 2 * i;
            if (side == 0) m_indices.insert(m_indices.end(), {a, a + 2, a + 3, a, a + 3, a + 1});
            else           m_indices.insert(m_indices.end(), {a, a + 3, a + 2, a, a + 1, a + 3});
        }
    }
}

void MeshBuilder::transformAll(const glm::mat4& m) {
    glm::mat3 nm = glm::inverseTranspose(glm::mat3(m));
    glm::mat3 tm(m);
    for (Vertex& v : m_vertices) {
        v.position = glm::vec3(m * glm::vec4(v.position, 1.0f));
        v.normal = glm::normalize(nm * v.normal);
        v.tangent = glm::vec4(glm::normalize(tm * glm::vec3(v.tangent)), v.tangent.w);
    }
}

void MeshBuilder::append(const MeshBuilder& o) {
    uint32_t base = static_cast<uint32_t>(m_vertices.size());
    m_vertices.insert(m_vertices.end(), o.m_vertices.begin(), o.m_vertices.end());
    for (uint32_t i : o.m_indices) m_indices.push_back(base + i);
}

std::shared_ptr<Mesh> MeshBuilder::build() const {
    auto mesh = std::make_shared<Mesh>();
    mesh->upload(m_vertices, m_indices);
    return mesh;
}

std::shared_ptr<Mesh> makeUnitCube() {
    MeshBuilder b;
    b.addBox(glm::vec3(-1.0f), glm::vec3(1.0f));
    return b.build();
}

} // namespace sv
