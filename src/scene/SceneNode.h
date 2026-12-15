#pragma once
// Hierarchical transformations (scene graph).
//
// Every node stores a LOCAL transform made of translation T, rotation R and scale S:
//        local = T * R * S          (applied to a point right-to-left: scale, rotate, translate)
// and its WORLD matrix is the product of all ancestors:
//        world = parent.world * local
//
// Example - the hinged door:  doorHinge (T = hinge position, R = rotation about Y)
//                               +-- doorLeaf (T = +half width along X)  -> mesh
// Rotating the hinge node swings the leaf around the hinge line instead of its centre.
#include "render/Material.h"
#include "render/Mesh.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <vector>

namespace sv {

struct Transform {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    glm::mat4 matrix() const;   // T * R * S
    void setEulerDegrees(const glm::vec3& pitchYawRoll);
};

struct MeshDraw {
    std::shared_ptr<Mesh> mesh;
    MaterialPtr material;
};

class SceneNode {
public:
    explicit SceneNode(std::string name) : m_name(std::move(name)) {}

    SceneNode* addChild(const std::string& name);
    SceneNode* addChild(std::unique_ptr<SceneNode> child);
    void addMesh(std::shared_ptr<Mesh> mesh, MaterialPtr material) { m_draws.push_back({std::move(mesh), std::move(material)}); }

    void updateWorld(const glm::mat4& parentWorld);   // recursive
    AABB worldBounds() const;                          // recursive, after updateWorld

    Transform transform;
    bool visible = true;
    // moves every frame (the driven car): its shadow is drawn over a cached copy of the
    // static casters' shadow map instead of invalidating the whole cache (inherited)
    bool dynamic = false;
    // Level of detail: this node and its children are drawn only while the camera is
    // between lodMin and lodMax metres from the node's origin (distance bands of LOD0/1/2).
    float lodMin = 0.0f, lodMax = 1e9f;
    bool hasLod() const { return lodMin > 0.0f || lodMax < 1e8f; }
    // Static subtree (the mountain forest: ~12k plants): after it is built nothing below it moves
    // or changes, so world matrices are computed once and the renderer caches its draw items,
    // re-evaluating only the LOD band of each level per frame. Set after building; never cleared.
    bool frozen = false;
    unsigned lastRenderedFrame = 0;
    glm::mat4 lastRenderedWorld{1.0f};   // updated only on draw-list traversal, independent of physics steps
    int renderCache = -1;   // renderer's slot for the frozen subtree's cached draw items

    const std::string& name() const { return m_name; }
    const glm::mat4& world() const { return m_world; }
    const std::vector<MeshDraw>& draws() const { return m_draws; }
    std::vector<MeshDraw>& draws() { return m_draws; }
    const std::vector<std::unique_ptr<SceneNode>>& children() const { return m_children; }
    SceneNode* parent() const { return m_parent; }
    SceneNode* find(const std::string& name);
    // Deep copy of the hierarchy; meshes and materials are shared (cheap instancing).
    std::unique_ptr<SceneNode> clone() const;

private:
    std::string m_name;
    glm::mat4 m_world{1.0f};
    SceneNode* m_parent = nullptr;
    std::vector<MeshDraw> m_draws;
    std::vector<std::unique_ptr<SceneNode>> m_children;
};

} // namespace sv
