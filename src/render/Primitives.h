#pragma once
// Procedural geometry. The villa architecture (walls, floors, ceilings, frames,
// slats, pavers ...) is generated here from OpenGL triangles - no external models.
//
// MeshBuilder accumulates many primitives into ONE vertex/index buffer so that,
// for example, all 66 walnut slats become a single draw call.
//
// UV convention for boxes: texture coordinates are world-space metres on the face
// plane (u to the right when looking at the face, v up). A material's uvScale then
// says how many texture repeats per metre, so textures keep real-world size and
// continue seamlessly across adjacent wall pieces.
#include "render/Mesh.h"

#include <memory>

namespace sv {

class MeshBuilder {
public:
    enum Face : unsigned { PosX = 1, NegX = 2, PosY = 4, NegY = 8, PosZ = 16, NegZ = 32, All = 63 };

    // Quad p0..p3 counter-clockwise seen from the front; uv per corner.
    void addQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                 const glm::vec2& t0, const glm::vec2& t1, const glm::vec2& t2, const glm::vec2& t3);

    // Axis-aligned box [mn, mx] with world-metre UVs. 'faces' masks which sides are generated.
    void addBox(const glm::vec3& mn, const glm::vec3& mx, unsigned faces = All);

    // Same, but with an extra transform applied (used for rotated pieces).
    void addBoxTransformed(const glm::mat4& m, const glm::vec3& mn, const glm::vec3& mx, unsigned faces = All);

    // Vertical cylinder with its base centre at 'base'. UV: u around (metres of arc), v = height.
    void addCylinder(const glm::vec3& base, float radius, float height, int segments, bool caps = true);

    // UV sphere.
    void addSphere(const glm::vec3& center, float radius, int slices, int stacks);

    // Horizontal disc facing down (-Y) - recessed downlight lens.
    void addDiscDown(const glm::vec3& center, float radius, int segments);

    // Pleated curtain hanging in the XY plane from x0..x0+width, folds along Z.
    void addPleatedCurtain(float x0, float width, float yBottom, float yTop, float z,
                           float foldDepth, float foldWidth, int segmentsPerFold);

    void transformAll(const glm::mat4& m);   // applies m to everything added so far
    // Shift / rotate the UVs of the vertices added since 'firstVertex' (per-tile texture variation:
    // every stone tile shows a different part of the scan, like real cut slabs).
    void offsetUVsSince(size_t firstVertex, const glm::vec2& offset, bool rotate90 = false);
    size_t vertexCount() const { return m_vertices.size(); }
    void append(const MeshBuilder& other);
    bool empty() const { return m_indices.empty(); }

    std::shared_ptr<Mesh> build() const;

    const std::vector<Vertex>&   vertices() const { return m_vertices; }
    const std::vector<uint32_t>& indices() const { return m_indices; }

private:
    std::vector<Vertex>   m_vertices;
    std::vector<uint32_t> m_indices;
};

// Unit cube [-1,1]^3 positions only (skybox / cubemap capture).
std::shared_ptr<Mesh> makeUnitCube();

} // namespace sv
