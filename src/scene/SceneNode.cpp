#include "scene/SceneNode.h"

#include <glm/gtc/matrix_transform.hpp>

namespace sv {

glm::mat4 Transform::matrix() const {
    glm::mat4 T = glm::translate(glm::mat4(1.0f), position);
    glm::mat4 R = glm::mat4_cast(rotation);
    glm::mat4 S = glm::scale(glm::mat4(1.0f), scale);
    return T * R * S;
}

void Transform::setEulerDegrees(const glm::vec3& e) {
    rotation = glm::quat(glm::radians(e));
}

SceneNode* SceneNode::addChild(const std::string& name) {
    return addChild(std::make_unique<SceneNode>(name));
}

SceneNode* SceneNode::addChild(std::unique_ptr<SceneNode> child) {
    child->m_parent = this;
    m_children.push_back(std::move(child));
    return m_children.back().get();
}

void SceneNode::updateWorld(const glm::mat4& parentWorld) {
    if (frozen && renderCache >= 0) return;   // static subtree, already cached by the renderer
    m_world = parentWorld * transform.matrix();
    for (auto& c : m_children) c->updateWorld(m_world);
}

AABB SceneNode::worldBounds() const {
    AABB b;
    if (!visible) return b;
    for (const MeshDraw& d : m_draws) b.expand(d.mesh->bounds().transformed(m_world));
    for (auto& c : m_children) b.expand(c->worldBounds());
    return b;
}

std::unique_ptr<SceneNode> SceneNode::clone() const {
    auto n = std::make_unique<SceneNode>(m_name);
    n->transform = transform;
    n->visible = visible;
    n->lodMin = lodMin;
    n->lodMax = lodMax;
    n->m_draws = m_draws;
    for (auto& c : m_children) n->addChild(c->clone());
    return n;
}

SceneNode* SceneNode::find(const std::string& name) {
    if (m_name == name) return this;
    for (auto& c : m_children)
        if (SceneNode* f = c->find(name)) return f;
    return nullptr;
}

} // namespace sv
